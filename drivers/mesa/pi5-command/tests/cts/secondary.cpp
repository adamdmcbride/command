// SPDX-License-Identifier: MIT
// Offline recording only. All command-list memory is local to this program.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "v3dv_device.h"
#include "v3dv_cmd_buffer.h"
#include "v3dv_image.h"
#include "v3dv_bo.h"
#include "vk_alloc.h"
// Internal driver headers are C headers. Match the external names in the Mesa objects.
#define V3DV_C_SYMBOL(fn) extern decltype(fn) fn asm(#fn)
V3DV_C_SYMBOL(v3dv_bo_init);
V3DV_C_SYMBOL(v3dv_setup_dynamic_render_pass);
V3DV_C_SYMBOL(v3dv_setup_dynamic_render_pass_inheritance);
V3DV_C_SYMBOL(v3dv_cmd_buffer_emit_pipeline_barrier);
V3DV_C_SYMBOL(v3dv_cmd_buffer_subpass_resume);
V3DV_C_SYMBOL(v3dv_job_destroy);
V3DV_C_SYMBOL(v3dv_cmd_buffer_start_job);
V3DV_C_SYMBOL(v3dv_cmd_buffer_finish_job);
V3DV_C_SYMBOL(v3dv_job_start_frame);
static int active, rcl;
static unsigned handle_number;
// Count the backend call at the tile store boundary. No device mappings or queue submit.
extern "C" void __wrap_v3d71_cmd_buffer_emit_render_pass_rcl(v3dv_cmd_buffer *c) {
  if (!c->state.job->tile_alloc || !c->state.job->tile_state)
    std::abort();
  ++rcl;
}
extern "C" v3dv_bo *__wrap_v3dv_bo_alloc(v3dv_device *, uint32_t n, const char *name, bool priv,
                                         VkObjectType t, uint64_t id) {
  if (n == 0 || n > (8 << 20) || active > 10)
    std::abort();
  auto b = static_cast<v3dv_bo *>(std::calloc(1, sizeof(v3dv_bo)));
  if (!b)
    std::abort();
  unsigned h = ++handle_number;
  v3dv_bo_init(b, h, n, h * 0x800000, name, h, t, id, priv);
  ++active;
  return b;
}
extern "C" bool __wrap_v3dv_bo_map(v3dv_device *, v3dv_bo *b, uint32_t n) {
  if (b->map || n != b->size)
    std::abort();
  b->map = std::calloc(n, 1);
  b->map_size = n;
  return b->map != nullptr;
}
extern "C" bool __wrap_v3dv_bo_free(v3dv_device *, v3dv_bo *b, uint64_t) {
  if (!b)
    return false;
  std::free(b->map);
  std::free(b);
  --active;
  return true;
}
#define REQUIRE(x)                                                                             \
  do {                                                                                         \
    if (!(x)) {                                                                                \
      std::fprintf(stderr, "check %d\n", __LINE__);                                            \
      std::exit(3);                                                                            \
    }                                                                                          \
  } while (false)
// Modes 0 and 1 own their rendering. Only mode 2 inherits the primary frame.
static int run(bool previous, int mode, unsigned flags, VkFormat fmt) {
  v3dv_device d{};
  d.devinfo.ver = 71;
  d.devinfo.rev = 10;
  d.devinfo.page_size = 4096;
  d.devinfo.max_framebuffer_size = 7680;
  d.devinfo.max_render_targets = 8;
  d.vk.alloc = *vk_default_allocator();
  v3dv_cmd_buffer c{};
  c.device = &d;
  list_inithead(&c.jobs);
  c.vk.level = mode ? VK_COMMAND_BUFFER_LEVEL_SECONDARY : VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  c.usage_flags = flags | (mode == 2 ? VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT : 0);
  v3dv_framebuffer fb{};
  fb.layers = 1;
  v3dv_image im{};
  im.vk.samples = VK_SAMPLE_COUNT_1_BIT;
  v3dv_image_view view{};
  view.vk.format = fmt;
  view.vk.image = &im.vk;
  VkRenderingAttachmentInfo a{};
  a.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  a.imageView = reinterpret_cast<VkImageView>(&view);
  a.imageLayout = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{};
  info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  info.renderArea.extent = {32, 32};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  if (mode != 2)
    v3dv_setup_dynamic_render_pass(&c, &info);
  else {
    VkCommandBufferInheritanceRenderingInfo inh{};
    inh.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO;
    inh.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    inh.colorAttachmentCount = 1;
    inh.pColorAttachmentFormats = &fmt;
    v3dv_setup_dynamic_render_pass_inheritance(&c, &inh);
  }
  c.state.pass = &c.state.dynamic_pass;
  c.state.framebuffer = mode == 2 ? nullptr : &fb;
  c.state.render_area = info.renderArea;
  REQUIRE(c.state.pass->subpasses == &c.state.dynamic_subpass);
  REQUIRE(c.state.dynamic_subpass.color_count == 1);
  if (mode != 2)
    REQUIRE(c.state.dynamic_subpass.has_tlb_color_input_self_dependency);
  REQUIRE(!c.state.dynamic_subpass.is_tlb_color_memory_barrier_safe);
  handle_number = 0;
  rcl = 0;
  auto prior = v3dv_cmd_buffer_start_job(
      &c, 0, mode == 2 ? V3DV_JOB_TYPE_GPU_CL_INCOMPLETE : V3DV_JOB_TYPE_GPU_CL);
  REQUIRE(prior && prior == c.state.job);
  auto &sp = c.state.dynamic_subpass;
  if (mode != 2)
    v3dv_job_start_frame(prior, 32, 32, 1, true, sp.render_target_count, sp.max_internal_bpp,
                         sp.total_color_bpp, false, &sp.tile_size[0]);
  VkMemoryBarrier2 memory{};
  memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
  memory.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  memory.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  memory.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
  memory.dstAccessMask = VK_ACCESS_2_INPUT_ATTACHMENT_READ_BIT;
  VkDependencyInfo dep{};
  dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dep.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
  dep.memoryBarrierCount = 1;
  dep.pMemoryBarriers = &memory;
  v3dv_cmd_buffer_emit_pipeline_barrier(&c, &dep);
  REQUIRE(!c.state.job && !c.state.oom);
  REQUIRE(rcl == (mode != 2));
  REQUIRE(c.jobs.next == &prior->list_link);
  v3dv_job_destroy(prior);
  REQUIRE(active == 0);
  REQUIRE(c.state.barrier.dst_mask & V3DV_BARRIER_GRAPHICS_BIT);
  auto j = v3dv_cmd_buffer_subpass_resume(&c, 0);
  REQUIRE(j && j == c.state.job && j->is_subpass_continue && !j->resuming);
  REQUIRE(j->serialize & V3DV_BARRIER_GRAPHICS_BIT);
  REQUIRE(!(c.state.barrier.dst_mask & V3DV_BARRIER_GRAPHICS_BIT));
  const bool frame = j->type == V3DV_JOB_TYPE_GPU_CL;
  REQUIRE(frame || j->type == V3DV_JOB_TYPE_GPU_CL_INCOMPLETE);
  REQUIRE(frame == (mode == 0 || (mode == 1 && !previous)));
  unsigned bytes = j->bcl.bo ? v3dv_cl_offset(&j->bcl) : 0;
  if (frame)
    REQUIRE(j->frame_tiling.width == 32 && j->frame_tiling.height == 32 &&
            j->frame_tiling.layers == 1 && bytes == 13 && active == 1);
  else
    REQUIRE(bytes == 0 && active == 0);
  std::printf("mode=%d flags=%u fmt=%u frame=%d bytes=%u\n", mode, flags, unsigned(fmt),
              int(frame), bytes);
  v3dv_cmd_buffer_finish_job(&c);
  REQUIRE(!c.state.job && !c.state.oom);
  REQUIRE(rcl == int(mode != 2) + int(frame));
  REQUIRE(c.jobs.next == &j->list_link);
  unsigned end = v3dv_cl_offset(&j->bcl);
  REQUIRE(end == bytes + 1);
  std::printf("final rcl=%d bcl_bytes=%u\n", rcl, end);
  v3dv_job_destroy(j);
  REQUIRE(active == 0);
  return frame != (mode != 2);
}
int main(int argc, char **argv) {
  REQUIRE(argc == 2);
  bool previous = std::strcmp(argv[1], "original") == 0;
  REQUIRE(previous || !std::strcmp(argv[1], "fixed"));
  int failures = 0;
  for (auto fmt : {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM})
    for (auto flags : {0u, unsigned(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT),
                       unsigned(VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT)})
      for (int mode = 0; mode < 3; ++mode)
        failures += run(previous, mode, flags, fmt);
  REQUIRE(failures == (previous ? 6 : 0));
  std::printf("INVALID_JOBS=%d/18\n", failures);
}
