/**************************************************************************/
/*  render_forward_clustered_rc.cpp                                       */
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

// Forward+ screen-space radiance cascades (Command Engine RT-GI prototype): the emission is captured at
// the end of each frame (the opaque picture, then what the transparent pass added) and, next frame,
// after the depth prepass, gathered into a half-size irradiance the scene shader adds as ambient light.

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "servers/rendering/rendering_server_globals.h"

using namespace RendererSceneRenderImplementation;

#define RC_SETTING(m_name) "rendering/global_illumination/radiance_cascades/" m_name

bool RenderForwardClustered::_rc_wanted(const RenderDataRD *p_render_data) {
	if (!GLOBAL_GET_CACHED(bool, RC_SETTING("enabled"))) {
		return false;
	}
	if (p_render_data->render_buffers.is_null() || p_render_data->render_buffers->get_view_count() != 1) {
		return false;
	}
	if (radiance_cascades == nullptr) { // (Made the first time it is on: no shaders compiled while off.)
		radiance_cascades = memnew(RendererRD::RadianceCascades);
	}
	// Strength 0 (a project fading the light out, as Command does by daylight): no pass at all and no cost, but
	// the shaders are made while on, so the light can come back without a compile.
	if (GLOBAL_GET_CACHED(float, RC_SETTING("intensity")) <= 0.0f) {
		return false;
	}
	return radiance_cascades->is_ready();
}

RendererRD::RadianceCascades::Settings RenderForwardClustered::_rc_settings() const {
	RendererRD::RadianceCascades::Settings s;
	s.cascades = CLAMP(int(GLOBAL_GET_CACHED(int, RC_SETTING("cascades"))), 1, 7);
	s.spacing = CLAMP(int(GLOBAL_GET_CACHED(int, RC_SETTING("probe_spacing"))), 1, 8);
	s.intensity = GLOBAL_GET_CACHED(float, RC_SETTING("intensity"));
	s.effects_gain = GLOBAL_GET_CACHED(float, RC_SETTING("effects_gain"));
	s.bounce = GLOBAL_GET_CACHED(float, RC_SETTING("bounce"));
	s.emission_per_elmo = GLOBAL_GET_CACHED(float, RC_SETTING("emission_per_unit"));
	s.falloff = GLOBAL_GET_CACHED(float, RC_SETTING("falloff_distance"));
	s.lift = GLOBAL_GET_CACHED(float, RC_SETTING("ray_lift"));
	s.knee_low = GLOBAL_GET_CACHED(float, RC_SETTING("effects_threshold"));
	s.knee_high = s.knee_low * 10.0f;
	s.temporal = GLOBAL_GET_CACHED(float, RC_SETTING("temporal_blend"));
	s.rise_only = GLOBAL_GET_CACHED(bool, RC_SETTING("history_rise_only"));
	return s;
}

static Size2i _rc_half(const Ref<RenderSceneBuffersRD> &p_rb) {
	Size2i size = p_rb->get_internal_size();
	return Size2i(MAX(1, (size.x + 1) / 2), MAX(1, (size.y + 1) / 2));
}

// The half-size textures; all made again when the picture's size or the cascades change.
static bool _rc_ensure(const Ref<RenderSceneBuffersRD> &p_rb, const Size2i &p_half, const RendererRD::RadianceCascades::Settings &p_settings) {
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	const Size2i probes = RendererRD::RadianceCascades::cascade_size(p_half, p_settings);
	if (p_rb->has_texture(RB_SCOPE_RC, RB_RC_FIELD)) {
		RD::TextureFormat f = RD::get_singleton()->texture_get_format(p_rb->get_texture(RB_SCOPE_RC, RB_RC_FIELD));
		RD::TextureFormat c = RD::get_singleton()->texture_get_format(p_rb->get_texture(RB_SCOPE_RC, RB_RC_CASCADE_A));
		if (int(f.width) != p_half.x || int(f.height) != p_half.y || int(f.mipmaps) != p_settings.cascades || int(c.width) != probes.x || int(c.height) != probes.y) {
			p_rb->clear_context(RB_SCOPE_RC);
		}
	}
	if (!p_rb->has_texture(RB_SCOPE_RC, RB_RC_FIELD)) {
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_OPAQUE, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_EMISSION, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_FIELD, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half, 1, p_settings.cascades);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_CASCADE_A, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, probes);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_CASCADE_B, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, probes);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_IRRADIANCE, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT, RD::TEXTURE_SAMPLES_1, p_half);
		p_rb->create_texture(RB_SCOPE_RC, RB_RC_HISTORY, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT, RD::TEXTURE_SAMPLES_1, p_half);
		return true;
	}
	return false;
}

void RenderForwardClustered::_rc_capture_opaque(RenderDataRD *p_render_data, bool p_msaa) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	RENDER_TIMESTAMP("Radiance Cascades: Capture Opaque");
	RD::get_singleton()->draw_command_begin_label("Radiance Cascades: Capture Opaque");
	const Size2i half = _rc_half(rb);
	const RendererRD::RadianceCascades::Settings settings = _rc_settings();
	if (_rc_ensure(rb, half, settings)) {
		Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
		if (rb_data.is_valid()) {
			rb_data->rc_last_valid = false;
		}
	}
	RID source = p_msaa ? rb->get_color_msaa(0) : rb->get_internal_texture(0);
	radiance_cascades->capture_opaque(source, p_msaa, rb->get_texture(RB_SCOPE_RC, RB_RC_OPAQUE), half);
	RENDER_TIMESTAMP("Radiance Cascades: Capture Opaque end"); // (RT-RESTIR: the profile's area holds the pass alone)
	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_rc_capture_final(RenderDataRD *p_render_data, RID p_transparents) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());
	if (!rb->has_texture(RB_SCOPE_RC, RB_RC_OPAQUE) || !rb_data->has_normal_roughness()) {
		return;
	}
	RENDER_TIMESTAMP("Radiance Cascades: Capture Emission");
	RD::get_singleton()->draw_command_begin_label("Radiance Cascades: Capture Emission");
	const Size2i half = _rc_half(rb);
	const Transform3D &camera = p_render_data->scene_data->cam_transform;
	// (p_transparents: the transparents' own premultiplied layer, when they are not in the picture yet)
	radiance_cascades->capture_final(p_transparents.is_valid() ? p_transparents : rb->get_internal_texture(0), p_transparents.is_valid(), rb->get_texture(RB_SCOPE_RC, RB_RC_OPAQUE), rb_data->get_normal_roughness(0), rb->get_depth_texture(0),
			rb->get_texture(RB_SCOPE_RC, RB_RC_EMISSION), half, camera, _rc_settings());
	// The frame this emission belongs to, for next frame's reprojection.
	Projection correction;
	correction.set_depth_correction(true);
	rb_data->rc_last_world_to_clip = correction * _rc_projection(p_render_data) * Projection(camera.affine_inverse());
	rb_data->rc_last_valid = true;
	RENDER_TIMESTAMP("Radiance Cascades: Capture Emission end");
	RD::get_singleton()->draw_command_end_label();
}

// The projection the depth buffer and the captured picture were drawn with: with TAA's jitter when
// rendering/global_illumination/radiance_cascades/match_jitter is on (positions rebuilt from a jittered depth with an
// unjittered projection move by a sub-pixel each frame, and the field and gather with them: R-0464's night shimmer).
Projection RenderForwardClustered::_rc_projection(const RenderDataRD *p_render_data) const {
	Projection projection = p_render_data->scene_data->cam_projection;
	if (GLOBAL_GET_CACHED(bool, RC_SETTING("match_jitter"))) {
		Projection jitter;
		jitter.add_jitter_offset(p_render_data->scene_data->taa_jitter);
		projection = jitter * projection;
	}
	return projection;
}

bool RenderForwardClustered::_rc_compute(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND_V(rb_data.is_null(), false);
	RENDER_TIMESTAMP("Radiance Cascades");
	RD::get_singleton()->draw_command_begin_label("Radiance Cascades");
	const Size2i half = _rc_half(rb);
	const RendererRD::RadianceCascades::Settings settings = _rc_settings();
	if (_rc_ensure(rb, half, settings)) {
		rb_data->rc_last_valid = false;
		rb_data->rc_history_valid = false;
	}
	// (off a while, or the first frame: nothing kept is believed)
	if (rb_data->rc_history_frame + 1 != RSG::rasterizer->get_frame_number()) {
		rb_data->rc_history_valid = false;
	}
	Vector<RID> mips;
	for (int m = 0; m < settings.cascades; m++) {
		mips.push_back(rb->get_texture_slice(RB_SCOPE_RC, RB_RC_FIELD, 0, m, 1, 1));
	}
	radiance_cascades->compute(rb->get_depth_texture(0), p_normal_roughness, rb->get_texture(RB_SCOPE_RC, RB_RC_EMISSION), rb_data->rc_last_valid,
			rb->get_texture(RB_SCOPE_RC, RB_RC_FIELD), mips, rb->get_texture(RB_SCOPE_RC, RB_RC_CASCADE_A), rb->get_texture(RB_SCOPE_RC, RB_RC_CASCADE_B),
			rb->get_texture(RB_SCOPE_RC, RB_RC_IRRADIANCE), rb->get_texture(RB_SCOPE_RC, RB_RC_HISTORY), rb_data->rc_history_valid && rb_data->rc_last_valid, half, _rc_projection(p_render_data), p_render_data->scene_data->cam_transform, rb_data->rc_last_world_to_clip, settings);
	rb_data->rc_history_valid = true;
	rb_data->rc_history_frame = RSG::rasterizer->get_frame_number();
	RENDER_TIMESTAMP("Radiance Cascades end");
	RD::get_singleton()->draw_command_end_label();
	return true;
}

// Auto-exposure meters the picture without this frame's radiance-cascade light (irradiance times an albedo
// estimate), so turning the cascades on adds their glow instead of darkening the rest of the picture.
RID RenderForwardClustered::_render_buffers_get_exposure_subtract(const RenderDataRD *p_render_data, float &r_scale) {
	if (!rc_ready || !GLOBAL_GET_CACHED(bool, RC_SETTING("exclude_from_exposure"))) {
		return RID();
	}
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	if (rb.is_null() || !rb->has_texture(RB_SCOPE_RC, RB_RC_IRRADIANCE)) {
		return RID();
	}
	r_scale = GLOBAL_GET_CACHED(float, RC_SETTING("exposure_albedo"));
	return rb->get_texture(RB_SCOPE_RC, RB_RC_IRRADIANCE);
}
