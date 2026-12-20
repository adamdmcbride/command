/**************************************************************************/
/*  restir.cpp                                                            */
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

#include "restir.h"

#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

#define RB_SCOPE_RESTIR_DI SNAME("restir_di")
#define RB_SCOPE_RESTIR_GI SNAME("restir_gi")

bool ReSTIR::is_supported() {
	RenderingDevice *rd = RD::get_singleton();
	return rd != nullptr && rd->has_feature(RD::SUPPORTS_RAY_QUERY);
}

ReSTIR::ReSTIR() {
	if (!is_supported()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	{
		Vector<String> modes;
		modes.push_back("\n#define MODE_TEMPORAL\n");
		modes.push_back("\n#define MODE_SPATIAL\n");
		modes.push_back("\n#define MODE_UPSAMPLE\n");
		di_shader.initialize(modes);
		di_version = di_shader.version_create();
		di_ready = true;
		for (int i = 0; i < DI_MAX; i++) {
			RID s = di_shader.version_get_shader(di_version, i);
			ERR_CONTINUE_MSG(s.is_null(), vformat("ReSTIR DI: mode %d did not compile.", i));
			di_pipelines[i] = rd->compute_pipeline_create(s);
			di_ready = di_ready && di_pipelines[i].is_valid();
		}
	}
	{
		Vector<String> modes;
		modes.push_back("\n#define MODE_CAPTURE\n");
		modes.push_back("\n#define MODE_TEMPORAL\n");
		modes.push_back("\n#define MODE_SPATIAL\n");
		modes.push_back("\n#define MODE_RESOLVE\n");
		gi_shader.initialize(modes);
		gi_version = gi_shader.version_create();
		gi_ready = true;
		for (int i = 0; i < GI_MAX; i++) {
			RID s = gi_shader.version_get_shader(gi_version, i);
			ERR_CONTINUE_MSG(s.is_null(), vformat("ReSTIR GI: mode %d did not compile.", i));
			gi_pipelines[i] = rd->compute_pipeline_create(s);
			gi_ready = gi_ready && gi_pipelines[i].is_valid();
		}
	}
	if (di_ready) {
		denoiser = memnew(RTShadowDenoiser(SNAME("restir_di_denoise")));
	}
}

ReSTIR::~ReSTIR() {
	RenderingDevice *rd = RD::get_singleton();
	for (HashMap<ObjectID, History> *h : { &di_histories, &gi_histories }) {
		for (KeyValue<ObjectID, History> &e : *h) {
			if (e.value.ubo.is_valid()) {
				rd->free_rid(e.value.ubo);
			}
		}
	}
	if (denoiser != nullptr) {
		memdelete(denoiser);
	}
	if (di_version.is_valid()) {
		di_shader.version_free(di_version);
	}
	if (gi_version.is_valid()) {
		gi_shader.version_free(gi_version);
	}
}

void ReSTIR::_prune(HashMap<ObjectID, History> &p_histories, uint64_t p_frame) {
	LocalVector<ObjectID> stale;
	for (const KeyValue<ObjectID, History> &e : p_histories) {
		if (p_frame - e.value.last_frame > 300) {
			stale.push_back(e.key);
		}
	}
	for (const ObjectID &id : stale) {
		if (p_histories[id].ubo.is_valid()) {
			RD::get_singleton()->free_rid(p_histories[id].ubo);
		}
		p_histories.erase(id);
	}
}

static void _row(float *r_row, const Transform3D &p_xform, int p_r) {
	r_row[0] = p_xform.basis.rows[p_r][0];
	r_row[1] = p_xform.basis.rows[p_r][1];
	r_row[2] = p_xform.basis.rows[p_r][2];
	r_row[3] = p_xform.origin[p_r];
}

static void _mat(float *r_m, const Projection &p_p) {
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			r_m[c * 4 + r] = p_p.columns[c][r];
		}
	}
}

// The corrected projection's terms the shaders rebuild view positions and linear depth from.
static Projection _corrected(const Projection &p_projection, float *r_proj, float *r_depth_ab) {
	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	r_proj[0] = 1.0f / proj.columns[0][0];
	r_proj[1] = 1.0f / proj.columns[1][1];
	r_proj[2] = proj.columns[2][0];
	r_proj[3] = proj.columns[2][1];
	r_depth_ab[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	r_depth_ab[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	return proj;
}

void ReSTIR::di_process(Ref<RenderSceneBuffersRD> p_render_buffers, const DIInputs &p_in, const Projection &p_projection, const Transform3D &p_camera, uint64_t p_frame, const DISettings &p_settings) {
	ERR_FAIL_COND(!di_ready);
	ERR_FAIL_COND(p_render_buffers.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;

	RD::TextureFormat out_format = rd->texture_get_format(p_in.output);
	const Size2i size(out_format.width, out_format.height);
	const Size2i half((size.x + 1) / 2, (size.y + 1) / 2);

	_prune(di_histories, p_frame);
	History &h = di_histories[rb->get_instance_id()];
	if (h.ubo.is_null()) {
		h.ubo = rd->uniform_buffer_create(sizeof(DIFrame));
	}
	const StringName scope = RB_SCOPE_RESTIR_DI;
	if (rb->has_texture(scope, SNAME("history"))) {
		RD::TextureFormat tf = rd->texture_get_format(rb->get_texture(scope, SNAME("history")));
		if (int(tf.width) != half.x || int(tf.height) != half.y) {
			rb->clear_context(scope);
		}
	}
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	if (!rb->has_texture(scope, SNAME("history"))) {
		rb->create_texture(scope, SNAME("history"), RD::DATA_FORMAT_R32G32B32A32_UINT, usage, RD::TEXTURE_SAMPLES_1, half);
		rb->create_texture(scope, SNAME("temporal"), RD::DATA_FORMAT_R32G32B32A32_UINT, usage, RD::TEXTURE_SAMPLES_1, half);
		rb->create_texture(scope, SNAME("traced"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half);
		rb->create_texture(scope, SNAME("half_depth"), RD::DATA_FORMAT_R32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half);
		rb->create_texture(scope, SNAME("denoised"), RD::DATA_FORMAT_R8_UNORM, usage, RD::TEXTURE_SAMPLES_1, half);
		h.valid = false;
	}
	RID history = rb->get_texture(scope, SNAME("history"));
	RID temporal = rb->get_texture(scope, SNAME("temporal"));
	RID traced = rb->get_texture(scope, SNAME("traced"));
	RID half_depth = rb->get_texture(scope, SNAME("half_depth"));
	RID denoised = rb->get_texture(scope, SNAME("denoised"));

	DIFrame f = {};
	float depth_ab[2];
	Projection proj = _corrected(p_projection, f.proj, depth_ab);
	f.depth_ab[0] = depth_ab[0];
	f.depth_ab[1] = depth_ab[1];
	f.depth_ab[2] = p_in.z_far;
	f.depth_ab[3] = float(p_frame % 65536);
	const Projection world_to_clip = proj * Projection(p_camera.affine_inverse());
	_mat(f.prev_world_to_clip, h.valid ? h.world_to_clip : world_to_clip);
	_row(f.cam_row0, p_camera, 0);
	_row(f.cam_row1, p_camera, 1);
	_row(f.cam_row2, p_camera, 2);
	f.size[0] = size.x;
	f.size[1] = size.y;
	f.size[2] = half.x;
	f.size[3] = half.y;
	f.cluster[0] = p_in.cluster_shift;
	f.cluster[1] = p_in.cluster_width;
	f.cluster[2] = p_in.cluster_div32;
	f.cluster[3] = p_in.cluster_type_size;
	f.counts[0] = p_in.omni_count;
	f.counts[1] = p_in.spot_count;
	f.counts[2] = p_in.remap_count;
	f.counts[3] = (h.valid && p_frame == h.last_frame + 1) ? 1 : 0;
	f.settings[0] = CLAMP(p_settings.candidates, 1, 64);
	f.settings[1] = MAX(p_settings.temporal_cap, 0.0f);
	f.settings[2] = CLAMP(p_settings.spatial_neighbours, 0, 16);
	f.settings[3] = p_settings.spatial_radius;
	f.settings2[0] = p_settings.soft_share;
	f.settings2[1] = p_settings.depth_tolerance;
	f.settings2[2] = p_settings.normal_cos;
	const bool denoise = p_settings.denoise && denoiser != nullptr;
	f.settings2[3] = denoise ? 1.0f : 0.0f;
	rd->buffer_update(h.ubo, 0, sizeof(DIFrame), &f);
	h.world_to_clip = world_to_clip;
	h.size = half;
	h.valid = true;
	h.last_frame = p_frame;

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_frame(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, h.ubo);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_in.depth }));
	RD::Uniform u_omni(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, p_in.omni_lights);
	RD::Uniform u_spot(RD::UNIFORM_TYPE_STORAGE_BUFFER, 4, p_in.spot_lights);

	{
		RID s = di_shader.version_get_shader(di_version, DI_TEMPORAL);
		RD::Uniform u_cluster(RD::UNIFORM_TYPE_STORAGE_BUFFER, 5, p_in.cluster_buffer);
		RD::Uniform u_remap(RD::UNIFORM_TYPE_STORAGE_BUFFER, 6, p_in.remap);
		RD::Uniform u_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 7, Vector<RID>({ nearest, history }));
		RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 8, temporal);
		RD::Uniform u_hd(RD::UNIFORM_TYPE_IMAGE, 9, half_depth);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, di_pipelines[DI_TEMPORAL]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u_frame, u_depth, u_omni, u_spot, u_cluster, u_remap, u_in, u_out, u_hd), 0);
		rd->compute_list_dispatch_threads(cl, half.x, half.y, 1);
		rd->compute_list_end();
	}
	{
		RID s = di_shader.version_get_shader(di_version, DI_SPATIAL);
		RD::Uniform u_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 7, Vector<RID>({ nearest, temporal }));
		RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 8, history);
		RD::Uniform u_traced(RD::UNIFORM_TYPE_IMAGE, 9, traced);
		RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 10, p_in.tlas);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, di_pipelines[DI_SPATIAL]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u_frame, u_depth, u_omni, u_spot, u_in, u_out, u_traced, u_tlas), 0);
		rd->compute_list_dispatch_threads(cl, half.x, half.y, 1);
		rd->compute_list_end();
	}
	RID visibility = traced;
	if (denoise) {
		// AMD's denoiser at half size, on the half-size depth (its own history: restir_di_denoise). The light's
		// penumbra is not the sun's, so no ray is trusted as it is.
		denoiser->denoise(rb, half_depth, traced, denoised, p_projection, p_camera, 0.0f, p_frame, 1, RID(), RID(), 0.0f);
		visibility = denoised;
	}
	{
		RID s = di_shader.version_get_shader(di_version, DI_UPSAMPLE);
		RD::Uniform u_vis(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 11, Vector<RID>({ nearest, visibility }));
		RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 12, p_in.output);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, di_pipelines[DI_UPSAMPLE]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u_frame, u_depth, u_vis, u_out), 0);
		rd->compute_list_dispatch_threads(cl, size.x, size.y, 1);
		rd->compute_list_end();
	}
}

static Size2i _half_of(const Ref<RenderSceneBuffersRD> &p_rb) {
	Size2i size = p_rb->get_internal_size();
	return Size2i(MAX(1, (size.x + 1) / 2), MAX(1, (size.y + 1) / 2));
}

static bool _gi_ensure(const Ref<RenderSceneBuffersRD> &p_rb, const Size2i &p_half) {
	RenderingDevice *rd = RD::get_singleton();
	const StringName scope = RB_SCOPE_RESTIR_GI;
	if (p_rb->has_texture(scope, SNAME("picture"))) {
		RD::TextureFormat f = rd->texture_get_format(p_rb->get_texture(scope, SNAME("picture")));
		if (int(f.width) == p_half.x && int(f.height) == p_half.y) {
			return false;
		}
		p_rb->clear_context(scope);
	}
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	p_rb->create_texture(scope, SNAME("picture"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	for (const char *suffix : { "_h", "_t" }) {
		p_rb->create_texture(scope, StringName(String("a") + suffix), RD::DATA_FORMAT_R32G32B32A32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
		p_rb->create_texture(scope, StringName(String("b") + suffix), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
		p_rb->create_texture(scope, StringName(String("c") + suffix), RD::DATA_FORMAT_R32G32_UINT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	}
	p_rb->create_texture(scope, SNAME("irradiance_raw"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	p_rb->create_texture(scope, SNAME("resolved0"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	p_rb->create_texture(scope, SNAME("resolved1"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, p_half);
	return true;
}

void ReSTIR::gi_capture(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_color, const Projection &p_projection, const Transform3D &p_camera) {
	ERR_FAIL_COND(!gi_ready);
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	const Size2i half = _half_of(rb);
	History &h = gi_histories[rb->get_instance_id()];
	if (h.ubo.is_null()) {
		h.ubo = rd->uniform_buffer_create(sizeof(GIFrame));
	}
	if (_gi_ensure(rb, half)) {
		h.valid = false;
	}
	// The capture reads only the sizes from the frame block, which gi_process wrote this frame.
	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID s = gi_shader.version_get_shader(gi_version, GI_CAPTURE);
	RD::Uniform u_frame(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, h.ubo);
	RD::Uniform u_src(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_color }));
	RD::Uniform u_dst(RD::UNIFORM_TYPE_IMAGE, 2, rb->get_texture(RB_SCOPE_RESTIR_GI, SNAME("picture")));
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, gi_pipelines[GI_CAPTURE]);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u_frame, u_src, u_dst), 0);
	rd->compute_list_dispatch_threads(cl, half.x, half.y, 1);
	rd->compute_list_end();
	Projection correction;
	correction.set_depth_correction(true);
	h.picture_world_to_clip = correction * p_projection * Projection(p_camera.affine_inverse());
	h.picture_valid = h.ubo.is_valid() && h.last_frame != 0;
}

RID ReSTIR::gi_process(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_tlas, RID p_depth, RID p_normal_roughness, const Projection &p_projection, const Transform3D &p_camera, uint64_t p_frame, const GISettings &p_settings) {
	ERR_FAIL_COND_V(!gi_ready, RID());
	ERR_FAIL_COND_V(p_render_buffers.is_null(), RID());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	const Size2i size = rb->get_internal_size();
	const Size2i half = _half_of(rb);

	_prune(gi_histories, p_frame);
	History &h = gi_histories[rb->get_instance_id()];
	if (h.ubo.is_null()) {
		h.ubo = rd->uniform_buffer_create(sizeof(GIFrame));
	}
	if (_gi_ensure(rb, half)) {
		h.valid = false;
		h.picture_valid = false;
	}
	const StringName scope = RB_SCOPE_RESTIR_GI;
	auto tex = [&](const char *p_name) { return rb->get_texture(scope, StringName(p_name)); };

	GIFrame f = {};
	float depth_ab[2];
	Projection proj = _corrected(p_projection, f.proj, depth_ab);
	const bool consecutive = h.valid && p_frame == h.last_frame + 1;
	f.depth_ab[0] = depth_ab[0];
	f.depth_ab[1] = depth_ab[1];
	f.depth_ab[2] = p_settings.ray_length;
	f.depth_ab[3] = float(p_frame % 65536);
	const Projection world_to_clip = proj * Projection(p_camera.affine_inverse());
	_mat(f.prev_world_to_clip, h.valid ? h.world_to_clip : world_to_clip);
	_mat(f.last_picture_world_to_clip, h.picture_world_to_clip);
	_mat(f.world_to_clip, world_to_clip);
	_row(f.cam_row0, p_camera, 0);
	_row(f.cam_row1, p_camera, 1);
	_row(f.cam_row2, p_camera, 2);
	f.size[0] = size.x;
	f.size[1] = size.y;
	f.size[2] = half.x;
	f.size[3] = half.y;
	f.settings[0] = MAX(p_settings.temporal_cap, 0.0f);
	f.settings[1] = CLAMP(p_settings.spatial_neighbours, 0, 16);
	f.settings[2] = p_settings.spatial_radius;
	f.settings[3] = p_settings.intensity;
	f.settings2[0] = p_settings.depth_tolerance;
	f.settings2[1] = p_settings.normal_cos;
	f.settings2[2] = consecutive ? 1.0f : 0.0f;
	f.settings2[3] = h.picture_valid ? 1.0f : 0.0f;
	f.settings3[0] = CLAMP(p_settings.blend, 0.01f, 1.0f);
	f.settings3[1] = consecutive ? 1.0f : 0.0f;
	rd->buffer_update(h.ubo, 0, sizeof(GIFrame), &f);
	h.world_to_clip = world_to_clip;
	h.size = half;
	h.valid = true;
	h.last_frame = p_frame;
	const uint32_t parity = h.parity;
	h.parity = 1 - parity;

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_frame(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, h.ubo);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
	RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_normal_roughness }));

	auto pass = [&](GIMode p_mode, const char *p_in, const char *p_out, const LocalVector<RD::Uniform> &p_extra) {
		RID s = gi_shader.version_get_shader(gi_version, p_mode);
		LocalVector<RD::Uniform> uniforms;
		uniforms.push_back(u_frame);
		uniforms.push_back(u_depth);
		uniforms.push_back(u_normal);
		const char *names[3] = { "a", "b", "c" };
		for (int i = 0; i < 3; i++) {
			uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3 + i, Vector<RID>({ nearest, tex((String(names[i]) + p_in).utf8().get_data()) })));
		}
		for (int i = 0; i < 3; i++) {
			uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 6 + i, tex((String(names[i]) + p_out).utf8().get_data())));
		}
		for (const RD::Uniform &u : p_extra) {
			uniforms.push_back(u);
		}
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, gi_pipelines[p_mode]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache_vec(s, 0, uniforms), 0);
		rd->compute_list_dispatch_threads(cl, half.x, half.y, 1);
		rd->compute_list_end();
	};
	pass(GI_TEMPORAL, "_h", "_t", { RD::Uniform(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 9, p_tlas), RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 10, Vector<RID>({ linear, tex("picture") })) });
	pass(GI_SPATIAL, "_t", "_h", { RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 9, tex("irradiance_raw")) });

	RID resolved = tex(parity ? "resolved1" : "resolved0");
	RID resolved_prev = tex(parity ? "resolved0" : "resolved1");
	{
		RID s = gi_shader.version_get_shader(gi_version, GI_RESOLVE);
		RD::Uniform u_src(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, tex("irradiance_raw") }));
		RD::Uniform u_hist(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, resolved_prev }));
		RD::Uniform u_c(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 4, Vector<RID>({ nearest, tex("c_h") }));
		RD::Uniform u_dst(RD::UNIFORM_TYPE_IMAGE, 6, resolved);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, gi_pipelines[GI_RESOLVE]);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(s, 0, u_frame, u_depth, u_src, u_hist, u_c, u_dst), 0);
		rd->compute_list_dispatch_threads(cl, half.x, half.y, 1);
		rd->compute_list_end();
	}
	return resolved;
}
