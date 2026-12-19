// SPDX-License-Identifier: MIT
#include "command_ray.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" bool lvp_nir_lower_ray_queries(nir_shader *shader);

static bool tracing_enabled()
{
   static const bool enabled = [] {
      const char *v = std::getenv("COMMAND_MESA_RT_LOG");
      return v && std::strcmp(v, "1") == 0;
   }();
   return enabled;
}

static bool has_queries(nir_shader *shader)
{
   nir_foreach_variable_in_list(var, &shader->variables)
      if (var->data.ray_query) return true;
   nir_foreach_function_impl(impl, shader) {
      nir_foreach_variable_in_list(var, &impl->locals)
         if (var->data.ray_query) return true;
   }
   return false;
}

// Prototype binding convention for the GPU compilers. Each single TLAS
// descriptor is backed by an SSBO containing a little-endian device address.
// Use the driver's own SSBO address format and let its normal descriptor
// lowering resolve the buffer. No application SPIR-V changes are required.
static bool lower_root(nir_builder *b, nir_intrinsic_instr *load, void *context)
{
   if (load->intrinsic != nir_intrinsic_load_vulkan_descriptor ||
       nir_intrinsic_desc_type(load) != nir_descriptor_type_acceleration_structure)
      return false;
   auto *index = nir_src_as_intrinsic(load->src[0]);
   if (!index || index->intrinsic != nir_intrinsic_vulkan_resource_index)
      return false;
   b->cursor = nir_before_instr(&load->instr);
   auto format = *static_cast<const nir_address_format *>(context);
   unsigned components = nir_address_format_num_components(format);
   unsigned bits = nir_address_format_bit_size(format);
   auto *slot = nir_vulkan_resource_index(b, components, bits, index->src[0].ssa,
      .desc_set = nir_intrinsic_desc_set(index),
      .binding = nir_intrinsic_binding(index),
      .desc_type = nir_descriptor_type_storage_buffer,
      .resource_type = nir_resource_type_read_only_storage_buffer);
   auto *ssbo = nir_load_vulkan_descriptor(b, components, bits, slot,
      .desc_type = nir_descriptor_type_storage_buffer);
   auto *ptr = nir_build_deref_cast(b, ssbo, nir_var_mem_ssbo, glsl_uvec2_type(), 8);
   auto *address = nir_pack_64_2x32(b, nir_load_deref(b, ptr));
   nir_def_replace(&load->def, address);
   return true;
}

bool command_lower_queries(nir_shader *shader, const char *backend, nir_address_format format)
{
   if (!has_queries(shader))
      return false;
   nir_shader_intrinsics_pass(shader, lower_root, nir_metadata_control_flow, &format);
   NIR_PASS(_, shader, nir_opt_dce);
   nir_shader_gather_info(shader, nir_shader_get_entrypoint(shader));
   NIR_PASS(_, shader, nir_opt_ray_queries);
   bool lowered = false;
   NIR_PASS(lowered, shader, lvp_nir_lower_ray_queries);
   if (lowered && tracing_enabled())
      std::fprintf(stderr, "COMMAND_MESA_RT backend=%s event=lower_ray_query\n", backend);
   return lowered;
}

// Issue loads inside the matching node-type branch. A triangle is 48 bytes
// and a procedural leaf is 32, both smaller than the 56-byte internal node.
void command_load_node(nir_builder *b, nir_def *address, nir_def **words, unsigned bytes)
{
   for (unsigned i = 0; i < bytes / sizeof(uint32_t); ++i)
      words[i] = nir_load_global(b, 1, 32, nir_iadd_imm(b, address, 4 * i));
}

// Emit straight-line SSA for both children. A miss has infinite entry
// distance so a single valid child always ends up in the first slot.
// Preserve Lavapipe's ordered comparisons (including inactive NaN boxes)
// and prefer child zero on ties, including equal signed zeros.
void command_keep_child(nir_builder *b, command_children *children,
                        unsigned slot, nir_def *child, nir_def *active,
                        nir_def *near_t, nir_def *far_t, nir_def *limit)
{
   nir_def *overlap = nir_fge(b, far_t, nir_fmax(b, nir_imm_float(b, 0), near_t));
   nir_def *hit = nir_iand(b, active, nir_iand(b, overlap, nir_flt(b, near_t, limit)));
   children->index[slot] = nir_bcsel(b, hit, child, nir_imm_int(b, -1));
   children->entry[slot] = nir_bcsel(b, hit, near_t, nir_imm_float(b, INFINITY));
}

nir_def *command_order_children(nir_builder *b, const command_children *children)
{
   nir_def *reverse = nir_flt(b, children->entry[1], children->entry[0]);
   nir_def *left = children->index[0];
   nir_def *right = children->index[1];
   return nir_vec2(b, nir_bcsel(b, reverse, right, left),
                   nir_bcsel(b, reverse, left, right));
}

// A diagnostic of driver work, not an estimate of rays per pixel.
// Sample at powers of two to keep output bounded in long game sessions.
void command_rt_record(command_rt_event event, unsigned x, unsigned y, unsigned z)
{
   if (!tracing_enabled())
      return;
   static std::atomic<unsigned long long> counts[COMMAND_EVENT_COUNT]{};
   static constexpr const char *names[] = {"blas", "tlas", "query_groups", "trace_rays"};
   const auto n = counts[event].fetch_add(1, std::memory_order_relaxed) + 1;
   if ((n & (n - 1)) == 0)
      std::fprintf(stderr, "COMMAND_MESA_RT backend=lavapipe event=%s n=%llu size=%ux%ux%u\n",
                   names[event], n, x, y, z);
}
