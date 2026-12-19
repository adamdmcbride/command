/**************************************************************************/
/*  render_forward_clustered_wc.cpp                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/


// Forward+ world-space hash-grid radiance cache (Command Engine RT-GI prototype): the finished picture is
// kept at half size at the end of each frame; next frame, once the sun's TLAS is built, the cache cells
// trace their rays, each pixel reads its cells and the blurred result is added as ambient light.

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "servers/rendering/rendering_server_globals.h"

using namespace RendererSceneRenderImplementation;

#define WC_SETTING(m_name) "rendering/global_illumination/world_cache/" m_name

bool RenderForwardClustered::_wc_wanted(const RenderDataRD *p_render_data) {
	if (!GLOBAL_GET_CACHED(bool, WC_SETTING("enabled")) || !RendererRD::WorldCache::is_supported()) {
		return false;
	}
	if (p_render_data->render_buffers.is_null() || p_render_data->render_buffers->get_view_count() != 1) {
		return false;
	}
	if (world_cache == nullptr) { // (Made the first time it is on.)
		world_cache = memnew(RendererRD::WorldCache);
	}
	return world_cache->is_ready();
}

static Size2i _wc_half(const Ref<RenderSceneBuffersRD> &p_rb) {
	Size2i size = p_rb->get_internal_size();
	return Size2i(MAX(1, (size.x + 1) / 2), MAX(1, (size.y + 1) / 2));
}

static bool _wc_ensure(const Ref<RenderSceneBuffersRD> &p_rb, const Size2i &p_half) {
	if (p_rb->has_texture(RB_SCOPE_WC, RB_WC_LAST)) {
		RD::TextureFormat f = RD::get_singleton()->texture_get_format(p_rb->get_texture(RB_SCOPE_WC, RB_WC_LAST));
		if (int(f.width) == p_half.x && int(f.height) == p_half.y) {
			return false;
		}
		p_rb->clear_context(RB_SCOPE_WC);
	}
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	p_rb->create_texture(RB_SCOPE_WC, RB_WC_LAST, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	p_rb->create_texture(RB_SCOPE_WC, RB_WC_QUERY, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	p_rb->create_texture(RB_SCOPE_WC, RB_WC_IRRADIANCE, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	return true;
}

void RenderForwardClustered::_wc_capture(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());
	RENDER_TIMESTAMP("World Cache: Capture");
	RD::get_singleton()->draw_command_begin_label("World Cache: Capture");
	const Size2i half = _wc_half(rb);
	_wc_ensure(rb, half);
	world_cache->capture(rb->get_internal_texture(0), rb->get_texture(RB_SCOPE_WC, RB_WC_LAST), half);
	Projection correction;
	correction.set_depth_correction(true);
	rb_data->wc_last_world_to_clip = correction * p_render_data->scene_data->cam_projection * Projection(p_render_data->scene_data->cam_transform.affine_inverse());
	rb_data->wc_last_valid = true;
	RD::get_singleton()->draw_command_end_label();
}

bool RenderForwardClustered::_wc_compute(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND_V(rb_data.is_null(), false);
	RENDER_TIMESTAMP("World Cache");
	RD::get_singleton()->draw_command_begin_label("World Cache");
	const Size2i half = _wc_half(rb);
	if (_wc_ensure(rb, half)) {
		rb_data->wc_last_valid = false;
	}
	RendererRD::WorldCache::Settings s;
	s.intensity = GLOBAL_GET_CACHED(float, WC_SETTING("intensity"));
	s.rays = GLOBAL_GET_CACHED(int, WC_SETTING("rays_per_cell"));
	s.cell_pixels = GLOBAL_GET_CACHED(float, WC_SETTING("cell_pixels"));
	s.ray_length = GLOBAL_GET_CACHED(float, WC_SETTING("ray_length"));
	s.max_samples = GLOBAL_GET_CACHED(float, WC_SETTING("max_samples"));
	world_cache->compute(rt_sun_shadow->get_tlas(), rb->get_depth_texture(0), p_normal_roughness, rb->get_texture(RB_SCOPE_WC, RB_WC_LAST), rb_data->wc_last_valid,
			rb->get_texture(RB_SCOPE_WC, RB_WC_QUERY), rb->get_texture(RB_SCOPE_WC, RB_WC_IRRADIANCE), half, p_render_data->scene_data->cam_projection,
			p_render_data->scene_data->cam_transform, rb_data->wc_last_world_to_clip, uint32_t(RSG::rasterizer->get_frame_number()), s);
	RD::get_singleton()->draw_command_end_label();
	return true;
}
