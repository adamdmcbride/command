// SPDX-License-Identifier: MIT
// Build-time adapter for the pinned game shaders. Generated variants
// retain the upstream game's license and stay in the private build tree.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;

static std::string load(fs::path p) {
    std::ifstream f(p);
    if (!f)
        throw std::runtime_error(p.string());
    return {std::istreambuf_iterator<char>(f), {}};
}
static void emit(const char *file, const std::string &s) {
    std::ofstream f(file);
    if (!(f << s))
        throw std::runtime_error(file);
}
static void replace(std::string &s, const std::string &a, const std::string &b) {
    const auto pos = s.find(a);
    if (pos == s.npos)
        throw std::runtime_error("unrecognized shader: " + a);
    s.replace(pos, a.size(), b);
}
static void section(std::string &s, const std::string &from, const std::string &to,
                    const std::string &body) {
    const auto p = s.find(from), q = s.find(to, p);
    if (q == s.npos)
        throw std::runtime_error("unrecognized shader section: " + from);
    s.replace(p, q - p, body);
}
int main(int argc, char **argv) {
    if (argc < 4)
        return 2;
    const fs::path dir(argv[2]);
    for (int i = 3; i < argc; i++) {
        const std::string name(argv[i]);
        auto code = load(dir / (name + ".comp"));
        if (name == "asvgf_taau") {
            replace(code, "#define GROUP_SIZE 16", "#define GROUP_SIZE 8");
            // The nearest sample is rounded. Truncating the tile's first
            // sample can place its +/-1 neighborhood outside shared memory.
            replace(code, "ivec2(hires_to_lores(group_base_hires))",
                    "ivec2(round(hires_to_lores(group_base_hires)))");
            replace(code, "ivec2(hires_to_lores(group_bottomright_hires))",
                    "ivec2(round(hires_to_lores(group_bottomright_hires)))");
        } else if (name == "asvgf_temporal") {
            // The reduction is over 3x3 blocks. Each new group owns one.
            replace(code, "#define GROUP_SIZE 15", "#define GROUP_SIZE 3");
            replace(code, "ivec2 ipos = groupBase + ivec2(xx, yy);",
                    "ivec2 ipos = clamp(groupBase + ivec2(xx, yy), ivec2(0), "
                    "ivec2(global_ubo.width,global_ubo.height)-1);");
        } else {
            replace(code, "local_size_x = 16, local_size_y = 16", "local_size_x = 8, local_size_y = 8");
            if (name == "tone_mapping_histogram") {
                replace(code, "const uint linear_idx = gl_LocalInvocationIndex;", "");
                for (int j = 0; j < 2; j++)
                    replace(code, "if(validThread && linear_idx < HISTOGRAM_BINS)",
                            "for(uint linear_idx=gl_LocalInvocationIndex; linear_idx<HISTOGRAM_BINS; "
                            "linear_idx+=64u)");
            }
        }
        emit((name + ".comp").c_str(), code);
    }
    const fs::path shaders(argv[1]);
    std::string lm = load(shaders / "update_lightmap.comp");
    replace(lm, "#include \"update_lightmap.inc\"", load(shaders / "update_lightmap.inc"));
    replace(lm, "#extension GL_EXT_ray_query : enable", "#extension GL_EXT_ray_tracing : require");
    replace(lm, "shared uint light_mask", "uint light_mask");
    replace(lm, "shared uint was_lit", "uint was_lit");
    // An opaque hit skips closest-hit. Only the miss shader clears visibility.
    section(lm, "bool IsOccluded", "#endif", R"(
layout(location=0) rayPayloadEXT float visibility;
#ifdef PROOF
layout(set=1, binding=1, std430) buffer Results { uint rays; uint blocked; };
#endif
bool IsOccluded(vec3 origin, vec3 direction, float dist) {
    visibility = 1.0;
    traceRayEXT(tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT |
                gl_RayFlagsSkipClosestHitShaderEXT, 255, 0, 0, 0, origin, 0., direction, dist, 0);
#ifdef PROOF
    atomicAdd(rays, 1u);
    if (visibility != 0.0) atomicAdd(blocked, 1u);
#endif
    return visibility != 0.0;
}
)");
    // Raygen has no workgroup storage. Reconstruct the same light masks
    // locally using the original bounds predicate and both sets of transforms.
    section(lm, "layout (local_size_x", "const ivec2 coords", R"(
void main() {
    const uvec2 tile = gl_LaunchIDEXT.xy / 8u;
    uint group = tile.x + push_constants.x_workgroup_offset +
       (push_constants.lightmap_width / 8u) * (tile.y + push_constants.y_workgroup_offset);
    for (uint j=0u; j<LIGHT_MASK_SIZE; ++j) light_mask[j] = 0u;
    bool dlights = false;
    for (uint j=0u; j<push_constants.num_dlights; ++j) {
        if (LightIntersects(lights[j],group,push_constants.submodel_transforms_offset)) {
            light_mask[j / 32u] |= 1u << (j % 32u);
            dlights = true;
        }
    }
    if (push_constants.dlights_only && !dlights) {
        was_lit = 0u;
        for (uint j=0u; j<push_constants.num_cached_dlights; ++j)
            if (LightIntersects(cached_lights[j],group,push_constants.prev_submodel_transforms_offset))
                was_lit = 1u;
        if (was_lit == 0u) return;
    }
    )");
    replace(lm, "gl_GlobalInvocationID.x", "gl_LaunchIDEXT.x");
    replace(lm, "gl_GlobalInvocationID.y", "gl_LaunchIDEXT.y");
    emit("light.rgen", lm);

    emit("visibility.rmiss", R"(#version 460
#extension GL_EXT_ray_tracing : require
layout(location=0) rayPayloadInEXT float value;
void main() { value = 0.0; }
)");
    emit("distance.rchit", R"(#version 460
#extension GL_EXT_ray_tracing : require
layout(location=0) rayPayloadInEXT float value;
void main() { value = gl_HitTEXT; }
)");
}
