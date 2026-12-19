// CPU regression. DEPTH.md extracts the actual fork statements into these includes.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "depth:%d: %s\n", __LINE__, #x); std::exit(1); } } while (false)
#define RENDER_TIMESTAMP(name) ((void)0)

using RID = unsigned;
struct Size2i { int x, y; };
struct Rect2i { Rect2i(int, int, int, int) {} };
enum { RB_SCOPE_BUFFERS, RB_TEX_BACK_DEPTH, PASS_MODE_DEPTH };
namespace RSE {
enum { COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH, VIEWPORT_MSAA_MAX = 4 };
}
namespace RSG {
struct Camera {
    bool camera_attributes_uses_dof(bool dof) const { return dof; }
} camera, *camera_attributes = &camera;
}

struct RD {
    enum {
        TEXTURE_USAGE_SAMPLING_BIT = 1, TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT = 2,
        TEXTURE_USAGE_CAN_COPY_FROM_BIT = 4, TEXTURE_USAGE_CAN_COPY_TO_BIT = 8,
        TEXTURE_USAGE_STORAGE_BIT = 16, TEXTURE_USAGE_DEPTH_RESOLVE_ATTACHMENT_BIT = 32,
        TEXTURE_USAGE_COLOR_ATTACHMENT_BIT = 64, SUPPORTS_FRAMEBUFFER_DEPTH_RESOLVE
    };
    bool has_feature(int) const { return false; }
    static RD *get_singleton() { static RD device; return &device; }
    unsigned colors = 0;
    void texture_resolve_multisample(RID, RID) { ++colors; }
    RID get_cache(RID id) { return id + 100; }
};
using FramebufferCacheRD = RD;
using RenderingDevice = RD;

// These symbolic bits check requested usages only. A target must support the
// format and preserve the MS source across the actual render pass boundary.
static unsigned depth_usage(bool p_resolve, bool p_msaa, bool p_storage) {
#include "source.inc"
}
static void check_usage() {
#include "back.inc"
    CHECK(usage_bits == (RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT |
            RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_STORAGE_BIT));
    CHECK(depth_usage(false, true, false) == (RD::TEXTURE_USAGE_SAMPLING_BIT |
            RD::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT));
    CHECK(!(depth_usage(true, false, false) & RD::TEXTURE_USAGE_STORAGE_BIT));
    CHECK(depth_usage(true, false, true) & RD::TEXTURE_USAGE_STORAGE_BIT);
}

struct Frame {
    int msaa = 0;
    bool one_lean = false, use_msaa = false, depth_copy = false, is_reflection_probe = false;
    bool using_taa = false, using_upscaling = false, using_sdfgi = false, using_voxelgi = false;
    bool using_separate_specular = false, ce_needs_normal_roughness = false, is_multiview = false;
    bool ce_pre_transparent_resolved_color = false, ce_pre_transparent_resolved_depth = false;
    bool ce_pre_opaque_resolved_depth = false, ce_post_opaque_resolved_depth = false, compositor_depth = false;
    bool camera_attributes = false, valid = true;
    int depth_pass_mode = PASS_MODE_DEPTH;
    struct { bool used_depth_texture, used_normal_texture, used_screen_texture; } scene_state{};
    struct { bool depth_texture_used; } global_surface_data{};
    unsigned view_count = 1, compute = 0, raster = 0, copy = 0, ensure = 0;
    static constexpr int texture_multisamples[] = { 1, 2, 4, 8 };

    // Source MS depth, single-sample depth and back depth occupy disjoint ID ranges.
    Frame *rb = this, *scene_data = this, *p_render_data = this, *resolve_effects = this, *copy_effects = this;
    Frame &rb_data = *this;
    Frame *operator->() { return this; }
    bool is_valid() const { return valid; }
    bool _compositor_effects_has_flag(Frame *, int) const { return compositor_depth; }
    bool _render_buffers_can_be_storage() const { return !one_lean; }
    void _render_buffers_ensure_depth_texture(Frame *) { ++ensure; }
    unsigned get_view_count() const { return view_count; }
    int get_msaa_3d() const { return msaa; }
    Size2i get_internal_size() const { return { 1280, 720 }; }
    RID get_depth_msaa(unsigned v) const { return 10 + v; }
    RID get_depth_texture(unsigned v) const { return 20 + v; }
    RID get_texture_slice(int, int, unsigned v, int) const { return 30 + v; }
    RID get_color_msaa(unsigned v) const { return 40 + v; }
    RID get_internal_texture(unsigned v) const { return 50 + v; }
    RID get_specular_msaa(unsigned v) const { return 60 + v; }
    RID get_specular(unsigned v) const { return 70 + v; }
    void resolve_depth(RID src, RID dst, Size2i, int count) {
        CHECK(src == 10 + compute && dst == 20 + compute && count == (1 << msaa));
        ++compute;
    }
    void resolve_depth_raster(RID src, RID fb, int count) {
        CHECK(src == 10 + raster && fb == 130 + raster && count == (1 << msaa));
        ++raster;
    }
    void copy_depth_to_rect(RID src, RID dst, Rect2i) {
        CHECK(!one_lean && src == 20 + copy && dst == 30 + copy);
        ++copy;
    }
    void copy_to_fb_rect(RID src, RID fb, Rect2i) {
        CHECK(one_lean && src == 20 + copy && fb == 130 + copy);
        ++copy;
    }
    void _render_buffers_copy_depth_texture(Frame *, bool p_use_msaa = false) {
#include "copy.inc"
    }
    void run() {
        RD::get_singleton()->colors = 0;
#include "route.inc"
    }
};

static void check_route(unsigned flags, int samples, int extra) {
    Frame f;
    f.one_lean = flags & 1;
    const bool depth = f.scene_state.used_depth_texture = flags & 2;
    const bool screen = f.scene_state.used_screen_texture = flags & 4;
    f.global_surface_data.depth_texture_used = flags & 8;
    f.ce_pre_transparent_resolved_color = flags & 16;
    f.msaa = samples;
    f.use_msaa = samples != 0;
    switch (extra) {
        case 0: break;
        case 1: f.scene_state.used_normal_texture = true; break;
        case 2: f.using_separate_specular = true; break;
        case 3: f.ce_needs_normal_roughness = true; break;
        case 4: f.ce_pre_transparent_resolved_depth = true; break;
        case 5: f.ce_pre_opaque_resolved_depth = true; break;
        case 6: f.ce_post_opaque_resolved_depth = true; break;
        case 7: f.compositor_depth = true; break; // post-sky or post-transparent
        case 8: f.depth_pass_mode = PASS_MODE_DEPTH + 1; break;
        case 9: f.using_sdfgi = true; break;
        case 10: f.using_voxelgi = true; break;
        case 11: f.using_taa = true; break;
        case 12: f.using_upscaling = true; break;
        case 13: f.camera_attributes = true; break;
        case 14: f.is_reflection_probe = true; break;
        case 15: f.is_multiview = true; f.view_count = 2; break;
        case 16: f.valid = false; break;
        default: CHECK(false);
    }
    f.run();
    const bool direct = f.one_lean && samples && depth && extra == 0;
    const bool old_resolve = samples && (depth || (extra >= 1 && extra <= 4));
    CHECK(f.raster == (direct ? 1u : 0u));
    CHECK(f.compute == (old_resolve && !direct ? f.view_count : 0));
    CHECK(f.copy == (depth && !direct ? f.view_count : 0));
    CHECK(f.ensure == unsigned(depth || f.global_surface_data.depth_texture_used));
    CHECK(f.depth_copy == depth);
    const unsigned colors = extra == 2 ? 2 : unsigned(screen || f.ce_pre_transparent_resolved_color);
    CHECK(RD::get_singleton()->colors == (samples ? f.view_count * colors : 0));
}

// Compile both unmodified GLSL accumulation loops as C++ using a synthetic depth edge.
struct Texel { float r; };
static Texel texelFetch(unsigned mask, int, int i) { return { (mask & (1u << i)) ? 0.75f : 0.0f }; }
static void check_pixels(int n, unsigned source_depth) {
    struct { int sample_count; } params{ n };
    const int pos = 0;
    float expected = 0;
    for (unsigned m = source_depth; m; m &= m - 1) expected += 0.75f / n;
    {
#include "compute.inc"
        CHECK(depth_avg == expected);
    }
    {
#include "raster.inc"
        CHECK(depth_avg == expected);
    }
}

int main() {
    check_usage();
    for (unsigned flags = 0; flags < 32; ++flags)
        for (int msaa = 0; msaa < 4; ++msaa)
            for (int extra = 0; extra <= 16; ++extra)
                check_route(flags, msaa, extra);
    for (int n = 2; n <= 8; n *= 2)
        for (unsigned mask = 0; mask < (1u << n); ++mask)
            check_pixels(n, mask);
    std::puts("depth passed, 2176 routes and 276 sample masks");
}
