/**************************************************************************/
/*  rt_shadow_denoiser.cpp                                                */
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

#include "rt_shadow_denoiser.h"

#include "core/config/project_settings.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

#define RB_SCOPE_RT_SHADOW_DENOISE SNAME("rt_shadow_denoise")

bool RTShadowDenoiser::is_supported() {
	return RD::get_singleton() != nullptr;
}

RTShadowDenoiser::RTShadowDenoiser(const StringName &p_scope) {
	scope_name = p_scope == StringName() ? RB_SCOPE_RT_SHADOW_DENOISE : p_scope;
	Vector<String> modes;
	modes.push_back("\n#define MODE_PREPARE\n");
	modes.push_back("\n#define MODE_CLASSIFY\n");
	modes.push_back("\n#define MODE_FILTER\n");
	modes.push_back("\n#define MODE_FILTER_FINAL\n");
	modes.push_back("\n#define MODE_CLASSIFY_MOTION\n");
	shader.initialize(modes);
	shader_version = shader.version_create();
	initialized = true;
	for (int i = 0; i < MODE_MAX; i++) {
		RID s = shader.version_get_shader(shader_version, i);
		ERR_CONTINUE_MSG(s.is_null(), vformat("Ray-traced shadow denoiser: mode %d did not compile.", i));
		pipelines[i] = RD::get_singleton()->compute_pipeline_create(s);
		if (i != MODE_CLASSIFY_MOTION) { // (Optional: without it, moving casters restart their history.)
			initialized = initialized && pipelines[i].is_valid();
		}
	}
}

RTShadowDenoiser::~RTShadowDenoiser() {
	RenderingDevice *rd = RD::get_singleton();
	for (KeyValue<ObjectID, History> &e : histories) {
		if (e.value.ubo.is_valid()) {
			rd->free_rid(e.value.ubo);
		}
	}
	if (shader_version.is_valid()) {
		shader.version_free(shader_version);
	}
}

void RTShadowDenoiser::_prune(uint64_t p_frame) {
	LocalVector<ObjectID> stale;
	for (const KeyValue<ObjectID, History> &e : histories) {
		if (p_frame - e.value.last_frame > 300) {
			stale.push_back(e.key);
		}
	}
	for (const ObjectID &id : stale) {
		if (histories[id].ubo.is_valid()) {
			RD::get_singleton()->free_rid(histories[id].ubo);
		}
		histories.erase(id);
	}
}

static void _row(float *r_row, const Transform3D &p_xform, int p_r) {
	r_row[0] = p_xform.basis.rows[p_r][0];
	r_row[1] = p_xform.basis.rows[p_r][1];
	r_row[2] = p_xform.basis.rows[p_r][2];
	r_row[3] = p_xform.origin[p_r];
}

void RTShadowDenoiser::denoise(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_depth_texture, RID p_traced, RID p_output, const Projection &p_projection, const Transform3D &p_camera, float p_sun_angle, uint64_t p_frame, int p_rays_per_pixel_divisor, RID p_tlas, RID p_instance_motion, float p_trust_penumbra_px) {
	ERR_FAIL_COND(!initialized);
	ERR_FAIL_COND(p_render_buffers.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;

	RD::TextureFormat out_format = rd->texture_get_format(p_output);
	const Size2i size(out_format.width, out_format.height);
	const Size2i mask_size((size.x + 7) / 8, (size.y + 3) / 4);
	const Size2i group_size((size.x + 7) / 8, (size.y + 7) / 8);

	_prune(p_frame);
	History &h = histories[rb->get_instance_id()];
	if (h.ubo.is_null()) {
		h.ubo = rd->uniform_buffer_create(sizeof(Data));
	}

	// The textures, made again when the size changes (and the history with them).
	const StringName scope = scope_name;
	if (rb->has_texture(scope, SNAME("normal"))) {
		RD::TextureFormat tf = rd->texture_get_format(rb->get_texture(scope, SNAME("normal")));
		if (int(tf.width) != size.x || int(tf.height) != size.y) {
			rb->clear_context(scope);
			h.valid = false;
		}
	}
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	if (!rb->has_texture(scope, SNAME("normal"))) {
		rb->create_texture(scope, SNAME("normal"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("linear_depth0"), RD::DATA_FORMAT_R32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("linear_depth1"), RD::DATA_FORMAT_R32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("moments0"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("moments1"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("history0"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("history1"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("reprojection"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("mask"), RD::DATA_FORMAT_R32_UINT, usage, RD::TEXTURE_SAMPLES_1, mask_size);
		rb->create_texture(scope, SNAME("tile_meta"), RD::DATA_FORMAT_R32_UINT, usage, RD::TEXTURE_SAMPLES_1, group_size);
		rb->create_texture(scope, SNAME("filled"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		rb->create_texture(scope, SNAME("penumbra"), RD::DATA_FORMAT_R16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, size);
		h.valid = false;
	}
	const uint32_t cur = h.parity;
	const uint32_t prev = 1 - h.parity;
	RID normal = rb->get_texture(scope, SNAME("normal"));
	RID depth_cur = rb->get_texture(scope, cur ? SNAME("linear_depth1") : SNAME("linear_depth0"));
	RID depth_prev = rb->get_texture(scope, prev ? SNAME("linear_depth1") : SNAME("linear_depth0"));
	RID moments_cur = rb->get_texture(scope, cur ? SNAME("moments1") : SNAME("moments0"));
	RID moments_prev = rb->get_texture(scope, prev ? SNAME("moments1") : SNAME("moments0"));
	RID history_cur = rb->get_texture(scope, cur ? SNAME("history1") : SNAME("history0"));
	RID history_prev = rb->get_texture(scope, prev ? SNAME("history1") : SNAME("history0"));
	RID reprojection = rb->get_texture(scope, SNAME("reprojection"));
	RID mask = rb->get_texture(scope, SNAME("mask"));
	RID tile_meta = rb->get_texture(scope, SNAME("tile_meta"));
	RID filled = rb->get_texture(scope, SNAME("filled"));
	RID penumbra = rb->get_texture(scope, SNAME("penumbra"));

	// Cameras: this frame's and the last frame's, as the trace pass reads them.
	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	Data data = {};
	data.proj[0] = 1.0f / proj.columns[0][0];
	data.proj[1] = 1.0f / proj.columns[1][1];
	data.proj[2] = proj.columns[2][0];
	data.proj[3] = proj.columns[2][1];
	const bool first = !h.valid;
	const Transform3D prev_camera = first ? p_camera : h.camera;
	for (int i = 0; i < 4; i++) {
		data.prev_proj[i] = first ? data.proj[i] : h.proj[i];
	}
	const Transform3D reproject = prev_camera.affine_inverse() * p_camera;
	_row(data.reproj_row0, reproject, 0);
	_row(data.reproj_row1, reproject, 1);
	_row(data.reproj_row2, reproject, 2);
	data.depth[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	data.depth[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	data.depth[2] = first ? 1.0f : 0.0f;
	data.depth[3] = GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_depth_sigma");
	data.size[0] = size.x;
	data.size[1] = size.y;
	data.size[2] = 1.0f / size.x;
	data.size[3] = 1.0f / size.y;
	data.sun[0] = Math::tan(p_sun_angle * 0.5f);
	data.sun[1] = p_trust_penumbra_px >= 0.0f ? p_trust_penumbra_px : GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_trust_penumbra_px");
	// RT-REVISIT-B's sun tuning; a caller's own trust (ReSTIR) keeps the denoiser as it was before it.
	const bool sun_tuning = p_trust_penumbra_px < 0.0f;
	data.sun[2] = (!sun_tuning || GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_variance_remap")) ? 1.0f : 0.0f;
	data.sun[3] = (sun_tuning && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_clamp_own_ray")) ? 1.0f : 0.0f;
	data.pad[0] = (sun_tuning && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_trust_both")) ? 1.0f : 0.0f;
	data.sparse[0] = (p_rays_per_pixel_divisor == 2 || p_rays_per_pixel_divisor == 4) ? float(p_rays_per_pixel_divisor) : 1.0f;
	data.sparse[1] = float(p_frame % 64); // As RTSunShadow::trace()'s turn.
	const bool motion = p_tlas.is_valid() && p_instance_motion.is_valid() && pipelines[MODE_CLASSIFY_MOTION].is_valid() && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_object_motion");
	data.sparse[2] = motion ? 1.0f : 0.0f;
	data.sparse[3] = (sun_tuning && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_penumbra_filter")) ? 1.0f : 0.0f;
	_row(data.cam_row0, p_camera, 0);
	_row(data.cam_row1, p_camera, 1);
	_row(data.cam_row2, p_camera, 2);
	const Transform3D prev_view = prev_camera.affine_inverse();
	_row(data.prev_view_row0, prev_view, 0);
	_row(data.prev_view_row1, prev_view, 1);
	_row(data.prev_view_row2, prev_view, 2);
	rd->buffer_update(h.ubo, 0, sizeof(Data), &data);

	h.camera = p_camera;
	for (int i = 0; i < 4; i++) {
		h.proj[i] = data.proj[i];
	}
	h.size = size;
	h.valid = true;
	h.parity = prev;
	h.last_frame = p_frame;

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, h.ubo);
	PushConstant pc = {};

	// Prepare: masks, linear depth, normals.
	{
		RID s = shader.version_get_shader(shader_version, MODE_PREPARE);
		RD::Uniform u0(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_traced }));
		RD::Uniform u1(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
		RD::Uniform u2(RD::UNIFORM_TYPE_IMAGE, 2, depth_cur);
		RD::Uniform u3(RD::UNIFORM_TYPE_IMAGE, 3, normal);
		RD::Uniform u4(RD::UNIFORM_TYPE_IMAGE, 4, mask);
		RD::Uniform u5 = u_data;
		u5.binding = 5;
		RD::Uniform u6(RD::UNIFORM_TYPE_IMAGE, 6, filled);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, pipelines[MODE_PREPARE]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u0, u1, u2, u3, u4, u5, u6), 0);
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch(cl, group_size.x, group_size.y, 1);
		rd->compute_list_end();
	}

	// Tile classification and temporal reprojection.
	{
		const Mode mode = motion ? MODE_CLASSIFY_MOTION : MODE_CLASSIFY;
		RID s = shader.version_get_shader(shader_version, mode);
		RD::Uniform u0(RD::UNIFORM_TYPE_IMAGE, 0, mask);
		RD::Uniform u1(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, depth_cur }));
		RD::Uniform u2(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, normal }));
		RD::Uniform u3(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, depth_prev }));
		RD::Uniform u4(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 4, Vector<RID>({ linear, history_prev }));
		RD::Uniform u5(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 5, Vector<RID>({ nearest, moments_prev }));
		RD::Uniform u6(RD::UNIFORM_TYPE_IMAGE, 6, reprojection);
		RD::Uniform u7(RD::UNIFORM_TYPE_IMAGE, 7, moments_cur);
		RD::Uniform u8(RD::UNIFORM_TYPE_IMAGE, 8, tile_meta);
		RD::Uniform u9 = u_data;
		u9.binding = 9;
		RD::Uniform u10(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 10, Vector<RID>({ nearest, filled }));
		RD::Uniform u11(RD::UNIFORM_TYPE_IMAGE, 11, penumbra);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, pipelines[mode]);
		if (motion) {
			RD::Uniform u12(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 12, p_tlas);
			RD::Uniform u13(RD::UNIFORM_TYPE_STORAGE_BUFFER, 13, p_instance_motion);
			rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u0, u1, u2, u3, u4, u5, u6, u7, u8, u9, u10, u11, u12, u13), 0);
		} else {
			rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u0, u1, u2, u3, u4, u5, u6, u7, u8, u9, u10, u11), 0);
		}
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch(cl, group_size.x, group_size.y, 1);
		rd->compute_list_end();
	}

	// Three a-trous passes: reprojection -> history (the next frame's) -> reprojection -> output.
	const RID inputs[3] = { reprojection, history_cur, reprojection };
	const RID outputs[3] = { history_cur, reprojection, p_output };
	for (int pass = 0; pass < 3; pass++) {
		const Mode mode = pass == 2 ? MODE_FILTER_FINAL : MODE_FILTER;
		RID s = shader.version_get_shader(shader_version, mode);
		RD::Uniform u0(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, inputs[pass] }));
		RD::Uniform u1(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, depth_cur }));
		RD::Uniform u2(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, normal }));
		RD::Uniform u3(RD::UNIFORM_TYPE_IMAGE, 3, tile_meta);
		RD::Uniform u4(RD::UNIFORM_TYPE_IMAGE, 4, outputs[pass]);
		RD::Uniform u5 = u_data;
		u5.binding = 5;
		RD::Uniform u6(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 6, Vector<RID>({ nearest, penumbra }));
		pc.pass_index = pass;
		pc.step_size = 1 << pass;
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, pipelines[mode]);
		if (mode == MODE_FILTER_FINAL) {
			// The trace's own output at binding 7: a lit ray's second channel is the clouds' light (R-0434), a
			// shadowing ray's the hit distance. Binding 6 is CLASSIFY's penumbra (RT-REVISIT-B).
			RD::Uniform u7(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 7, Vector<RID>({ nearest, p_traced }));
			rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u0, u1, u2, u3, u4, u5, u6, u7), 0);
		} else {
			rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u0, u1, u2, u3, u4, u5, u6), 0);
		}
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch(cl, group_size.x, group_size.y, 1);
		rd->compute_list_end();
	}
}
