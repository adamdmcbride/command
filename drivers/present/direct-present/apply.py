"""Emit a patch only for the 6935 fork with one-canvas already applied."""
import difflib
from hashlib import sha256
from pathlib import Path
import sys

patch = []

def edit(path, expected, changes):
    p = Path(sys.argv[1]) / path
    if expected is None:
        if p.exists():
            raise SystemExit("Unexpected existing file " + path)
        before = ""
    else:
        raw = p.read_bytes()
        if sha256(raw).hexdigest() != expected:
            raise SystemExit("Unexpected source " + path)
        before = raw.decode()
    lines = before.splitlines(True)
    for start, end, replacement in reversed(changes):
        lines[start:end] = replacement.splitlines(True)
    patch.extend(difflib.unified_diff(
        before.splitlines(True), lines, "a/" + path if expected else "/dev/null", "b/" + path))

edit("servers/rendering/one_direct.h",
     None, [
    (0, 0, r'''#pragma once
#include <functional>
#include "servers/rendering/rendering_server.h"
#include "core/config/project_settings.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_device.h"

// Render-thread state for a single explicitly display-only main viewport.
// Never acquire a second time if a resize disqualifies the acquired surface.
struct OneDirect {
	static inline RID target, composed;
	static inline std::function<void()> pending;
	static inline bool replay = false, sdf = false;
	static void drain(bool last) {
		if (!pending) return;
		last_canvas = last;
		replay = true;
		pending();
		pending = nullptr;
		replay = false;
		last_canvas = false;
	}
	static inline bool last_canvas = false, final_batch = false, attempted = false, acquired = false, drawn = false;
	static inline const char *reason = "disabled";
	static bool enabled() {
		static const bool allowed = OS::get_singleton()->get_environment("COMMAND_DIRECT_PRESENT") == "1";
		return allowed && bool(ProjectSettings::get_singleton()->get_setting("rendering/one_mode/display_only", false));
	}
	static void reset() {
		target = composed = RID();
		sdf = false;
		last_canvas = final_batch = attempted = acquired = drawn = false;
		reason = "incompatible_view";
	}
	static bool begin(RID p_target, Size2i size) {
		if (p_target != target || attempted) return false;
		if (!last_canvas || !final_batch) {
			reason = "later_canvas_or_reader";
			return false;
		}
		RD *rd = RD::get_singleton();
		attempted = true;
		if (rd->screen_prepare_for_drawing() != OK) {
			reason = "acquire_failed";
			return false;
		}
		acquired = true;
		if (size != Size2i(rd->screen_get_width(), rd->screen_get_height()) || rd->screen_get_pre_rotation_degrees() ||
				rd->screen_get_color_space() != RD::COLOR_SPACE_REC709_NONLINEAR_SRGB) {
			reason = "extent_rotation_or_hdr";
			return false;
		}
		RD::AttachmentFormat att;
		att.samples = RD::TEXTURE_SAMPLES_1;
		att.usage_flags = RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT;
		Vector<RD::AttachmentFormat> formats;
		att.format = RD::DATA_FORMAT_B8G8R8A8_UNORM;
		formats.push_back(att);
		if (rd->screen_get_framebuffer_format() != rd->framebuffer_format_create(formats)) {
			formats.write[0].format = RD::DATA_FORMAT_R8G8B8A8_UNORM;
			if (rd->screen_get_framebuffer_format() != rd->framebuffer_format_create(formats)) {
				reason = "screen_format";
				return false;
			}
		}
		reason = "final_fused_batch";
		drawn = true;
		return true;
	}
};
'''),
])

edit("servers/rendering/renderer_rd/effects/copy_effects.cpp",
     '51487188138271d5ed6772ddc4486733a115ee1891b3bb6ab5a1bc725838b004', [
    (30, 30, r'''#include "servers/rendering/one_direct.h"
'''),
    (712, 713, r'''	const auto format = p_list != RD::INVALID_ID && OneDirect::drawn ? RD::get_singleton()->screen_get_framebuffer_format() : RD::get_singleton()->framebuffer_get_format(p_dest_framebuffer);
	RD::get_singleton()->draw_list_bind_render_pipeline(draw_list, copy_to_fb.pipelines[mode].get_render_pipeline(RD::INVALID_ID, format));
'''),
])

edit("servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp",
     '993fc640fdfc91a5f7d8e5be033d4447c7bb6d7094416e00d49cd80f894d2488', [
    (31, 31, r'''#include "servers/rendering/one_direct.h"
'''),
    (2992, 2992, r'''				}
				if (one_post && !one_post_blit && OneDirect::target == rb->get_render_target()) {
					OneDirect::composed = one_post_target;
'''),
])

edit("servers/rendering/renderer_rd/renderer_canvas_render_rd.cpp",
     '82e6d66783edd5c50bbfcc4e4739f3cfc69847c7d5f2df40bd565d48aee526aa', [
    (31, 31, r'''#include "servers/rendering/one_direct.h"
'''),
    (515, 515, r'''	// Keep only the last nonempty light-free list until culling finishes.
	// Each list belongs to a distinct canvas, alive until viewport end.
	if (OneDirect::target == p_to_render_target && !OneDirect::replay && p_item_list) {
		OneDirect::drain(false);
		if (!p_light_list && !p_directional_light_list) {
			OneDirect::pending = [=]() {
				bool sdf = false;
				canvas_render_items(p_to_render_target, p_item_list, p_modulate, nullptr, nullptr, p_canvas_transform, p_default_filter, p_default_repeat, p_snap_2d_vertices_to_pixel, sdf, r_render_info);
				OneDirect::sdf |= sdf;
			};
			return;
		}
		OneDirect::reason = "canvas_lights";
	}
'''),
    (908, 908, r'''			OneDirect::final_batch = !ci->next;
'''),
    (909, 909, r'''			OneDirect::final_batch = false;
'''),
    (2302, 2303, r'''	const bool composed = !scaled && !clear && !p_to_backbuffer && OneDirect::target == p_to_render_target.render_target &&
			OneDirect::composed.is_valid() && RD::get_singleton()->texture_get_format(OneDirect::composed).format == RD::DATA_FORMAT_R8G8B8A8_UNORM;
	const bool direct = (scaled || composed) && OneDirect::begin(p_to_render_target.render_target, texture_storage->render_target_get_size(p_to_render_target.render_target));
	if (direct) fb_format = RD::get_singleton()->screen_get_framebuffer_format();
	RD::DrawListID draw_list = direct ? RD::get_singleton()->draw_list_begin_for_screen() : RD::get_singleton()->draw_list_begin(framebuffer, scaled ? RD::DRAW_IGNORE_COLOR_0 : clear ? RD::DRAW_CLEAR_COLOR_0 : RD::DRAW_DEFAULT_ALL, clear_color, 1.0f, 0, Rect2(), RDD::BreadcrumbMarker::UI_PASS);
'''),
    (2305, 2305, r'''		if (!direct && OneDirect::target == p_to_render_target.render_target) {
			OneDirect::composed = texture_storage->render_target_get_rd_texture(p_to_render_target.render_target);
		}
	} else if (direct) {
		OneDirect::reason = "final_composed_batch";
		const Size2i size = texture_storage->render_target_get_size(p_to_render_target.render_target);
		RendererRD::CopyEffects::get_singleton()->copy_to_fb_rect_in_list(draw_list, OneDirect::composed, framebuffer, Rect2i(Point2i(),size), false, false, false, false, RID(), false, false, false, false, Rect2(), 1.0f, false);
'''),
])

edit("servers/rendering/renderer_rd/renderer_compositor_rd.cpp",
     '8e63afe01d3b0234d9ee2024552e7a8d471866270ad66d46905c933d5c60a3d4', [
    (39, 39, r'''#include "servers/rendering/one_direct.h"
'''),
    (67, 68, r'''	bool ready = false;
	if (p_screen == DisplayServerEnums::MAIN_WINDOW_ID) {
		static String previous;
		const String route = OneDirect::enabled() ? OneDirect::reason : "disabled";
		if (previous != route) {
			print_line(vformat("DIRECT route=%s swap=%d",route,int(OneDirect::drawn)));
			previous = route;
		}
		if (OneDirect::drawn || (OneDirect::attempted && !OneDirect::acquired)) return;
		ready = OneDirect::acquired;
	}
	Error err = ready ? OK : RD::get_singleton()->screen_prepare_for_drawing(p_screen);
'''),
])

edit("servers/rendering/renderer_viewport.cpp",
     'd4bba61fdee7109f07225e0e4d65a1e88b0d86bcb5418c1886b43ffcf8c53a6a', [
    (35, 35, r'''#include "servers/rendering/one_direct.h"
'''),
    (797, 797, r'''
'''),
    (834, 834, r'''	if (OneDirect::target == p_viewport->render_target) {
		OneDirect::drain(true);
		if (OneDirect::sdf) p_viewport->sdf_active = true;
	}
'''),
    (869, 869, r'''#ifdef RD_ENABLED
	OneDirect::reset();
#endif
'''),
    (1030, 1030, r'''#ifdef RD_ENABLED
			if (vp->viewport_to_screen == DisplayServerEnums::MAIN_WINDOW_ID && OneDirect::enabled() &&
					p_swap_buffers && !PresentLayers::is_active() && !vp->transparent_bg && !vp->use_hdr_2d &&
					vp->view_count == 1 && vp->msaa_2d == RSE::VIEWPORT_MSAA_DISABLED && vp->msaa_3d == RSE::VIEWPORT_MSAA_DISABLED &&
					vp->size.x <= 4096 && vp->size.y <= 4096 && !vp->layer_scene_rt.is_valid() &&
					(vp->viewport_to_screen_rect == Rect2() || vp->viewport_to_screen_rect == Rect2(Vector2(), vp->size)) &&
					RenderingServer::get_singleton()->get_current_rendering_driver_name() == "vulkan") {
				int windows = 0;
				for (auto *other : sorted_active_viewports) {
					if (other->viewport_to_screen != DisplayServerEnums::INVALID_WINDOW_ID) windows++;
				}
				if (windows == 1) {
					OneDirect::target = vp->render_target;
					OneDirect::reason = "not_fused";
				}
			}
#endif
'''),
])

sys.stdout.writelines(patch)
