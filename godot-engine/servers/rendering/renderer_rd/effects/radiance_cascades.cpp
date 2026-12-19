/**************************************************************************/
/*  radiance_cascades.cpp                                                 */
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

#include "radiance_cascades.h"

#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

RadianceCascades::RadianceCascades() {
	RenderingDevice *rd = RD::get_singleton();
	Vector<String> modes;
	modes.push_back("\n#define MODE_CAPTURE_OPAQUE\n");
	modes.push_back("\n#define MODE_CAPTURE_OPAQUE_MSAA\n");
	modes.push_back("\n#define MODE_CAPTURE_FINAL\n");
	modes.push_back("\n#define MODE_FIELD\n");
	modes.push_back("\n#define MODE_MIP\n");
	modes.push_back("\n#define MODE_CASCADE\n");
	modes.push_back("\n#define MODE_GATHER\n");
	shader.initialize(modes);
	version = shader.version_create();
	ready = true;
	for (int i = 0; i < MODE_MAX; i++) {
		RID s = shader.version_get_shader(version, i);
		if (s.is_null()) {
			ready = false;
			ERR_PRINT(vformat("Radiance cascades: mode %d did not compile.", i));
			continue;
		}
		pipelines[i] = rd->compute_pipeline_create(s);
	}
	frame_ubo = rd->uniform_buffer_create(sizeof(FrameUBO));
	capture_ubo = rd->uniform_buffer_create(sizeof(FrameUBO));
}

RadianceCascades::~RadianceCascades() {
	RenderingDevice *rd = RD::get_singleton();
	if (frame_ubo.is_valid()) {
		rd->free_rid(frame_ubo);
	}
	if (capture_ubo.is_valid()) {
		rd->free_rid(capture_ubo);
	}
	if (version.is_valid()) {
		shader.version_free(version);
	}
}

Size2i RadianceCascades::cascade_size(const Size2i &p_half, const Settings &p_settings) {
	Size2i out;
	for (int i = 0; i < p_settings.cascades; i++) {
		int spacing = p_settings.spacing << i;
		int side = 2 << i;
		out.x = MAX(out.x, (p_half.x + spacing - 1) / spacing * side);
		out.y = MAX(out.y, (p_half.y + spacing - 1) / spacing * side);
	}
	return out;
}

void RadianceCascades::_fill(FrameUBO &r_ubo, const Size2i &p_half, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_prev_clip, const Settings &p_settings) {
	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			r_ubo.world_to_prev_clip[c * 4 + r] = p_world_to_prev_clip.columns[c][r];
		}
	}
	const Basis &b = p_camera.basis;
	const Vector3 &o = p_camera.origin;
	float *rows[3] = { r_ubo.cam_row0, r_ubo.cam_row1, r_ubo.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = b.rows[r][0];
		rows[r][1] = b.rows[r][1];
		rows[r][2] = b.rows[r][2];
		rows[r][3] = o[r];
	}
	r_ubo.proj[0] = 1.0f / proj.columns[0][0];
	r_ubo.proj[1] = 1.0f / proj.columns[1][1];
	r_ubo.proj[2] = proj.columns[2][0];
	r_ubo.proj[3] = proj.columns[2][1];
	r_ubo.depth_ab[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	r_ubo.depth_ab[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	r_ubo.depth_ab[2] = p_half.x;
	r_ubo.depth_ab[3] = p_half.y;
	// World up in view space (the camera's basis is orthonormal: its transpose takes world to view).
	Vector3 up = b.xform_inv(Vector3(0, 1, 0)).normalized();
	r_ubo.view_up[0] = up.x;
	r_ubo.view_up[1] = up.y;
	r_ubo.view_up[2] = up.z;
	r_ubo.view_up[3] = p_settings.elevation;
	r_ubo.fx[0] = p_settings.knee_low;
	r_ubo.fx[1] = MAX(p_settings.knee_high, p_settings.knee_low + 1e-4f);
	r_ubo.fx[2] = p_settings.effects_gain;
	r_ubo.fx[3] = p_settings.bounce;
	r_ubo.march[0] = p_settings.emission_per_elmo;
	r_ubo.march[1] = MAX(p_settings.falloff, 1.0f);
	r_ubo.march[2] = p_settings.lift;
	r_ubo.march[3] = MAX(p_settings.soft, 0.01f);
	r_ubo.misc[0] = p_settings.rise;
	r_ubo.misc[1] = p_settings.intensity;
	r_ubo.misc[2] = p_settings.spacing;
	r_ubo.misc[3] = p_settings.cascades;
	r_ubo.temporal[0] = CLAMP(p_settings.temporal, 0.02f, 1.0f);
	r_ubo.temporal[1] = p_settings.rise_only ? 1.0f : 0.0f;
}

void RadianceCascades::_dispatch(Mode p_mode, RID p_set0, RID p_ubo, const PushConstant &p_push, int p_x, int p_y) {
	RenderingDevice *rd = RD::get_singleton();
	RID s = shader.version_get_shader(version, p_mode);
	RD::Uniform u_ubo(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, p_ubo);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipelines[p_mode]);
	rd->compute_list_bind_uniform_set(cl, p_set0, 0);
	rd->compute_list_bind_uniform_set(cl, UniformSetCacheRD::get_singleton()->get_cache(s, 1, u_ubo), 1);
	rd->compute_list_set_push_constant(cl, &p_push, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, MAX(p_x, 1), MAX(p_y, 1), 1);
	rd->compute_list_end();
}

void RadianceCascades::capture_opaque(RID p_color, bool p_msaa, RID p_dest, const Size2i &p_half) {
	ERR_FAIL_COND(!ready);
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	Mode mode = p_msaa ? MODE_CAPTURE_OPAQUE_MSAA : MODE_CAPTURE_OPAQUE;
	RID s = shader.version_get_shader(version, mode);
	RD::Uniform u_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_color }));
	RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 1, p_dest);
	PushConstant pc = { { p_half.x, p_half.y }, 0, 0 };
	_dispatch(mode, UniformSetCacheRD::get_singleton()->get_cache(s, 0, u_color, u_dest), capture_ubo, pc, p_half.x, p_half.y);
}

void RadianceCascades::capture_final(RID p_color, bool p_layer, RID p_opaque, RID p_normal_roughness, RID p_depth, RID p_dest, const Size2i &p_half, const Transform3D &p_camera, const Settings &p_settings) {
	ERR_FAIL_COND(!ready);
	RenderingDevice *rd = RD::get_singleton();
	FrameUBO ubo = {};
	_fill(ubo, p_half, Projection(), p_camera, Projection(), p_settings);
	rd->buffer_update(capture_ubo, 0, sizeof(FrameUBO), &ubo);
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID s = shader.version_get_shader(version, MODE_CAPTURE_FINAL);
	RD::Uniform u_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_color }));
	RD::Uniform u_opaque(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_opaque }));
	RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_normal_roughness }));
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, p_depth }));
	RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 4, p_dest);
	PushConstant pc = { { p_half.x, p_half.y }, 0, p_layer ? 1 : 0 };
	_dispatch(MODE_CAPTURE_FINAL, UniformSetCacheRD::get_singleton()->get_cache(s, 0, u_color, u_opaque, u_normal, u_depth, u_dest), capture_ubo, pc, p_half.x, p_half.y);
}

void RadianceCascades::compute(RID p_depth, RID p_normal_roughness, RID p_emission, bool p_emission_valid, RID p_field, const Vector<RID> &p_field_mips, RID p_cascade_a, RID p_cascade_b, RID p_irradiance, RID p_history, bool p_history_valid, const Size2i &p_half, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_prev_clip, const Settings &p_settings) {
	ERR_FAIL_COND(!ready);
	ERR_FAIL_COND(p_field_mips.size() < p_settings.cascades);
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	FrameUBO ubo = {};
	_fill(ubo, p_half, p_projection, p_camera, p_world_to_prev_clip, p_settings);
	rd->buffer_update(frame_ubo, 0, sizeof(FrameUBO), &ubo);
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear_mips = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	// The field, mip 0.
	{
		RID s = shader.version_get_shader(version, MODE_FIELD);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_emission(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ linear, p_emission }));
		RD::Uniform u_field(RD::UNIFORM_TYPE_IMAGE, 2, p_field_mips[0]);
		PushConstant pc = { { p_half.x, p_half.y }, 0, p_emission_valid ? 1 : 0 };
		_dispatch(MODE_FIELD, cache->get_cache(s, 0, u_depth, u_emission, u_field), frame_ubo, pc, p_half.x, p_half.y);
	}
	// Its mips.
	{
		RID s = shader.version_get_shader(version, MODE_MIP);
		for (int m = 1; m < p_settings.cascades; m++) {
			Size2i size = Size2i(MAX(1, p_half.x >> m), MAX(1, p_half.y >> m));
			RD::Uniform u_source(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_field_mips[m - 1] }));
			RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 1, p_field_mips[m]);
			PushConstant pc = { { size.x, size.y }, m, 0 };
			_dispatch(MODE_MIP, cache->get_cache(s, 0, u_source, u_dest), frame_ubo, pc, size.x, size.y);
		}
	}
	// The cascades, from the top down.
	RID written;
	{
		RID s = shader.version_get_shader(version, MODE_CASCADE);
		RID targets[2] = { p_cascade_a, p_cascade_b };
		for (int i = p_settings.cascades - 1; i >= 0; i--) {
			RID dest = targets[i & 1];
			RID upper = targets[(i + 1) & 1];
			int spacing = p_settings.spacing << i;
			int side = 2 << i;
			Size2i size = Size2i((p_half.x + spacing - 1) / spacing * side, (p_half.y + spacing - 1) / spacing * side);
			RD::Uniform u_field(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ linear_mips, p_field }));
			RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
			RD::Uniform u_upper(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, upper }));
			RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 3, dest);
			PushConstant pc = { { size.x, size.y }, i, 0 };
			_dispatch(MODE_CASCADE, cache->get_cache(s, 0, u_field, u_depth, u_upper, u_dest), frame_ubo, pc, size.x, size.y);
			written = dest;
		}
	}
	// The irradiance.
	{
		RID s = shader.version_get_shader(version, MODE_GATHER);
		RD::Uniform u_cascade(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, written }));
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_normal_roughness }));
		RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 3, p_irradiance);
		RD::Uniform u_history(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 4, Vector<RID>({ linear, p_history }));
		PushConstant pc = { { p_half.x, p_half.y }, 0, p_history_valid ? 1 : 0 };
		_dispatch(MODE_GATHER, cache->get_cache(s, 0, u_cascade, u_depth, u_normal, u_dest, u_history), frame_ubo, pc, p_half.x, p_half.y);
	}
	// Kept for the next frame's gather.
	rd->texture_copy(p_irradiance, p_history, Vector3(), Vector3(), Vector3(p_half.x, p_half.y, 1), 0, 0, 0, 0);
}
