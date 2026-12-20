// SPDX-License-Identifier: MIT
// Append to yuv_target.cpp in the test build only. Exercise Mesa's own YUV
// hooks with four indexed UV blocks, counting simulated RG8 transfers.
#include <cstdio>
#include <cstdlib>
extern "C" void v3d_external_epoch_bump(uint64_t *);
namespace chroma_probe {
enum Case {
    first, unchanged, notify_luma, notify_alias, unrelated, local_write,
    sync_point, discard, discard_notify, pending_discard, during_resolve,
    depth, stencil, full_clear, partial_clear, depth_pending, total
};
static pipe_resource shadow;
static pipe_resource *plane;
static unsigned texel[4], expanded[4], loads, stores, invalidates;
static bool interrupt;
#define require(ok) do { if (!(ok)) { std::fprintf(stderr, "chroma failed line %d\n", __LINE__); std::abort(); } } while (0)

static pipe_resource *allocate(pipe_screen *s, const pipe_resource *tmpl) {
    require(tmpl->format == PIPE_FORMAT_R8G8_UNORM && tmpl->width0 == 4 &&
            tmpl->height0 == 4);
    shadow.screen = s;
    shadow.format = tmpl->format;
    shadow.width0 = shadow.height0 = 4;
    pipe_reference_init(&shadow.reference, 2); // fixture + driver
    return &shadow;
}
static void invalidate(pipe_context *, pipe_resource *p) {
    require(p == &shadow);
    ++invalidates;
}
static void transfer(pipe_context *p, const pipe_blit_info *b) {
    require(b->src.format == PIPE_FORMAT_R8G8_UNORM && b->dst.format == b->src.format);
    if (b->src.resource == plane) {
        require(b->dst.resource == &shadow && b->filter == PIPE_TEX_FILTER_NEAREST &&
                b->src.box.width == 2 && b->src.box.height == 2 &&
                b->dst.box.width == 4 && b->dst.box.height == 4);
        std::copy_n(texel, 4, expanded);
        ++loads;
    } else {
        require(b->src.resource == &shadow && b->dst.resource == plane &&
                b->filter == PIPE_TEX_FILTER_LINEAR && b->src.box.width == 4 &&
                b->src.box.height == 4 && b->dst.box.width == 2 && b->dst.box.height == 2);
        std::copy_n(expanded, 4, texel);
        ++stores;
        v3d_yuv_plane_info info;
        require(v3d_yuv_plane(plane, &info));
        ++*info.writes;
        if (interrupt) {
            interrupt = false;
            texel[3] += 17;
            p->screen->resource_changed(p->screen, plane);
        }
    }
}

extern "C" void chroma_cases(pipe_context *p, pipe_resource *luma, pipe_resource *alias,
                             pipe_resource *other, unsigned shared) {
    pipe_screen *s = p->screen;
    require(s->resource_changed != nullptr);
    s->resource_create = allocate;
    p->blit = transfer;
    p->invalidate_resource = invalidate;
    plane = luma->next;
    v3d_yuv_plane_info info;
    require(v3d_yuv_plane(plane, &info));
    unsigned wrong = 0, missed = 0, extra = 0, extra_store = 0;
    unsigned total_loads = 0, total_stores = 0, failures = 0;
    for (unsigned mode = 0; mode < total; ++mode) {
        for (unsigned n = 0; n < 32; ++n) {
            pipe_framebuffer_state fb = {};
            fb.nr_cbufs = 1;
            fb.cbufs[0].texture = luma;
            v3d_yuv_context y = {};
            require(v3d_yuv_set_framebuffer(p, &y, &fb) && fb.nr_cbufs == 2);
            const unsigned mask=n&15;
            require(v3d_yuv_rt_colormask(&y,0,mask,mask) == mask);
            require(v3d_yuv_rt_colormask(&y,1,mask,0) == (12 | ((mask>>1)&3)));
            pipe_color_union color = {}, converted = {};
            color.f[0]=0.25f; color.f[1]=0.5f; color.f[2]=0.75f;
            require(v3d_yuv_clear_color(&y,0,&color,&converted) == &color);
            require(v3d_yuv_clear_color(&y,1,&color,&converted) == &converted);
            require(converted.f[0]==0.5f && converted.f[1]==0.75f &&
                    converted.f[2]==0 && converted.f[3]==1);
            for (unsigned i=0; i<4; ++i) texel[i] = 64*i + n;
            std::fill_n(expanded,4,999u);
            loads = stores = invalidates = 0;
            const bool no_color = mode == depth || mode == stencil;
            const bool initial = mode == first || no_color || mode == full_clear ||
                                 mode == partial_clear;
            const bool pending = mode == pending_discard || mode == depth_pending;
            if (!initial) {
                v3d_yuv_before_draw(p,&y,false);
                require(loads == 1 && stores == 0 && y.pending == plane);
                interrupt = mode == during_resolve;
                if (!pending && (n & 1)) {
                    pipe_framebuffer_state normal = {};
                    require(!v3d_yuv_set_framebuffer(p,&y,&normal));
                    if (n & 2)
                        require(v3d_yuv_before_clear(p,&y,false,PIPE_CLEAR_COLOR0,
                                                     15,false) == PIPE_CLEAR_COLOR0);
                    else
                        v3d_yuv_before_draw(p,&y,false);
                    require(!y.pending && v3d_yuv_set_framebuffer(p,&y,&fb));
                } else if (!pending) {
                    v3d_yuv_flush(p,&y);
                }
                require(!interrupt && stores == unsigned(!pending));
            }
            loads = stores = 0;
            if (mode == discard || mode == discard_notify || mode == pending_discard) {
                v3d_yuv_invalidate(p,&y,luma);
                require(!y.pending && invalidates == 1);
            }
            if (mode == notify_alias || mode == notify_luma || mode == discard_notify ||
                mode == pending_discard || mode == local_write) {
                texel[3] += 17;
                if (mode == local_write) ++*info.writes;
                else s->resource_changed(s,mode == notify_alias ? alias : luma);
            }
            if (mode == unrelated) s->resource_changed(s,other);
            if (mode == sync_point) v3d_external_epoch_bump(v3d_yuv_screen_epoch(p));
            const unsigned expected = texel[3];
            if (no_color || mode == depth_pending) {
                const unsigned bit = mode == stencil ? PIPE_CLEAR_STENCIL : PIPE_CLEAR_DEPTH;
                require(v3d_yuv_before_clear(p,&y,false,bit,0,false) == bit);
            } else if (mode == full_clear || mode == partial_clear) {
                unsigned bits = v3d_yuv_before_clear(p,&y,false,PIPE_CLEAR_COLOR0,
                                                     15,mode == partial_clear);
                require(bits == (PIPE_CLEAR_COLOR0|PIPE_CLEAR_COLOR1));
                if (mode == full_clear) std::fill_n(expanded,4,9u);
            } else {
                v3d_yuv_before_draw(p,&y,false);
            }
            if (!no_color) expanded[0] = 42;
            v3d_yuv_flush(p,&y);
            require(!y.pending);
            if (!no_color) require(stores == 1 && texel[0] == 42);
            const bool need = (mode == first || mode == partial_clear ||
                mode == notify_luma || mode == notify_alias || mode == local_write ||
                mode == sync_point || mode == discard_notify || mode == pending_discard ||
                mode == during_resolve);
            require(loads <= 1 && stores <= 1);
            bool bad = mode != discard && texel[3] != (mode == full_clear ? 9u : expected);
            wrong += bad;
            missed += need && !loads;
            extra += !need && loads;
            extra_store += no_color && stores;
            total_loads += loads;
            total_stores += stores;
            if (bad || need != bool(loads) || (no_color && stores)) failures |= 1u << mode;
            pipe_resource_reference(&fb.cbufs[1].texture,nullptr);
            v3d_yuv_context_destroy(&y);
            v3d_yuv_chroma_free(info.chroma);
            require(shadow.reference.count == 1 && plane->reference.count == 1);
        }
    }
    std::printf("CHROMA shared=%u rows=%u stale=%u missed=%u extra_load=%u extra_store=%u loads=%u stores=%u fail_mask=%04x\n",
                shared,total*32u,wrong,missed,extra,extra_store,total_loads,total_stores,failures);
}
}
