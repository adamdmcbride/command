/**************************************************************************/
/*  render_forward_clustered_ddgi.cpp                                     */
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


// Forward+ DDGI probes (Command Engine RT-GI2 prototype): the finished picture is kept at half size at
// the end of each frame; next frame, once the sun's TLAS is built, the probes are placed, traced and
// updated, and each half-size pixel reads its eight probes as ambient light.

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "servers/rendering/rendering_server_globals.h"

using namespace RendererSceneRenderImplementation;

#define DDGI_SETTING(m_name) "rendering/global_illumination/ddgi/" m_name

bool RenderForwardClustered::_ddgi_wanted(const RenderDataRD *p_render_data) {
	if (!GLOBAL_GET_CACHED(bool, DDGI_SETTING("enabled")) || !RendererRD::DDGI::is_supported()) {
		return false;
	}
	if (p_render_data->render_buffers.is_null() || p_render_data->render_buffers->get_view_count() != 1) {
		return false;
	}
	if (ddgi == nullptr) { // (Made the first time it is on.)
		ddgi = memnew(RendererRD::DDGI);
	}
	return ddgi->is_ready();
}

static Size2i _ddgi_half(const Ref<RenderSceneBuffersRD> &p_rb) {
	Size2i size = p_rb->get_internal_size();
	return Size2i(MAX(1, (size.x + 1) / 2), MAX(1, (size.y + 1) / 2));
}

static bool _ddgi_ensure(const Ref<RenderSceneBuffersRD> &p_rb, const Size2i &p_half) {
	if (p_rb->has_texture(RB_SCOPE_DDGI, RB_DDGI_LAST)) {
		RD::TextureFormat f = RD::get_singleton()->texture_get_format(p_rb->get_texture(RB_SCOPE_DDGI, RB_DDGI_LAST));
		if (int(f.width) == p_half.x && int(f.height) == p_half.y) {
			return false;
		}
		p_rb->clear_context(RB_SCOPE_DDGI);
	}
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	p_rb->create_texture(RB_SCOPE_DDGI, RB_DDGI_LAST, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	p_rb->create_texture(RB_SCOPE_DDGI, RB_DDGI_IRRADIANCE, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	return true;
}

void RenderForwardClustered::_ddgi_capture(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());
	RENDER_TIMESTAMP("DDGI: Capture");
	RD::get_singleton()->draw_command_begin_label("DDGI: Capture");
	const Size2i half = _ddgi_half(rb);
	_ddgi_ensure(rb, half);
	ddgi->capture(rb->get_internal_texture(0), rb->get_texture(RB_SCOPE_DDGI, RB_DDGI_LAST), half);
	Projection correction;
	correction.set_depth_correction(true);
	rb_data->ddgi_last_world_to_clip = correction * p_render_data->scene_data->cam_projection * Projection(p_render_data->scene_data->cam_transform.affine_inverse());
	rb_data->ddgi_last_valid = true;
	RENDER_TIMESTAMP("DDGI: Capture end");
	RD::get_singleton()->draw_command_end_label();
}

bool RenderForwardClustered::_ddgi_compute(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND_V(rb_data.is_null(), false);
	RENDER_TIMESTAMP("DDGI");
	RD::get_singleton()->draw_command_begin_label("DDGI");
	const Size2i half = _ddgi_half(rb);
	if (_ddgi_ensure(rb, half)) {
		rb_data->ddgi_last_valid = false;
	}
	RendererRD::DDGI::Settings s;
	s.intensity = GLOBAL_GET_CACHED(float, DDGI_SETTING("intensity"));
	s.columns = GLOBAL_GET_CACHED(int, DDGI_SETTING("columns"));
	s.layers = GLOBAL_GET_CACHED(int, DDGI_SETTING("layers"));
	s.rays = GLOBAL_GET_CACHED(int, DDGI_SETTING("rays_per_probe"));
	s.spacing = GLOBAL_GET_CACHED(float, DDGI_SETTING("probe_spacing"));
	s.hysteresis = GLOBAL_GET_CACHED(float, DDGI_SETTING("hysteresis"));
	s.hit_albedo = GLOBAL_GET_CACHED(float, DDGI_SETTING("hit_albedo"));
	s.visibility = GLOBAL_GET_CACHED(bool, DDGI_SETTING("visibility_test"));
	s.sky_occlusion = GLOBAL_GET_CACHED(float, DDGI_SETTING("sky_occlusion"));
	s.effects_gain = GLOBAL_GET_CACHED(float, DDGI_SETTING("effects_gain"));
	s.effects_threshold = GLOBAL_GET_CACHED(float, DDGI_SETTING("effects_threshold"));
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	RID base = light_storage->light_instance_get_base_light(rt_sun_light);
	Vector3 to_sun = light_storage->light_instance_get_base_transform(rt_sun_light).basis.xform(Vector3(0, 0, 1)).normalized();
	Color sun = light_storage->light_get_color(base).srgb_to_linear() * light_storage->light_get_param(base, RSE::LIGHT_PARAM_ENERGY);
	ddgi->compute(rt_sun_shadow->get_tlas(), rb->get_depth_texture(0), p_normal_roughness, rb->get_texture(RB_SCOPE_DDGI, RB_DDGI_LAST), rb_data->ddgi_last_valid,
			rb->get_texture(RB_SCOPE_DDGI, RB_DDGI_IRRADIANCE), half, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform,
			rb_data->ddgi_last_world_to_clip, uint32_t(RSG::rasterizer->get_frame_number()), to_sun, sun, s);
	RENDER_TIMESTAMP("DDGI end");
	RD::get_singleton()->draw_command_end_label();
	return true;
}
