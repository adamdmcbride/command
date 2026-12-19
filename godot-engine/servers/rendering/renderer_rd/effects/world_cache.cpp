/**************************************************************************/
/*  world_cache.cpp                                                       */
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

#include "world_cache.h"

#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

bool WorldCache::is_supported() {
	RenderingDevice *rd = RD::get_singleton();
	return rd != nullptr && rd->has_feature(RD::SUPPORTS_RAY_QUERY);
}

WorldCache::WorldCache() {
	if (!is_supported()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	Vector<String> modes;
	modes.push_back("\n#define MODE_CAPTURE\n");
	modes.push_back("\n#define MODE_UPDATE\n");
	modes.push_back("\n#define MODE_QUERY\n");
	modes.push_back("\n#define MODE_RESOLVE\n");
	shader.initialize(modes);
	version = shader.version_create();
	ready = true;
	for (int i = 0; i < MODE_MAX; i++) {
		RID s = shader.version_get_shader(version, i);
		if (s.is_null()) {
			ready = false;
			ERR_PRINT(vformat("World cache: mode %d did not compile.", i));
			continue;
		}
		pipelines[i] = rd->compute_pipeline_create(s);
	}
	ubo = rd->uniform_buffer_create(sizeof(FrameUBO));
	Vector<uint8_t> zero_u32;
	zero_u32.resize_initialized(capacity * 4);
	Vector<uint8_t> zero_v4;
	zero_v4.resize_initialized(capacity * 16);
	keys = rd->storage_buffer_create(capacity * 4, zero_u32);
	life = rd->storage_buffer_create(capacity * 4, zero_u32);
	radiance = rd->storage_buffer_create(capacity * 16, zero_v4);
	cells = rd->storage_buffer_create(capacity * 16, zero_v4);
}

WorldCache::~WorldCache() {
	RenderingDevice *rd = RD::get_singleton();
	for (RID r : { ubo, keys, life, radiance, cells }) {
		if (r.is_valid()) {
			rd->free_rid(r);
		}
	}
	if (version.is_valid()) {
		shader.version_free(version);
	}
}

static void _wc_store(const Projection &p_m, float *r_out) {
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			r_out[c * 4 + r] = p_m.columns[c][r];
		}
	}
}

void WorldCache::_dispatch(Mode p_mode, RID p_set0, bool p_buffers, const PushConstant &p_push, int p_x, int p_y) {
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	RID s = shader.version_get_shader(version, p_mode);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipelines[p_mode]);
	rd->compute_list_bind_uniform_set(cl, p_set0, 0);
	rd->compute_list_bind_uniform_set(cl, cache->get_cache(s, 1, RD::Uniform(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, ubo)), 1);
	if (p_buffers) {
		rd->compute_list_bind_uniform_set(cl, cache->get_cache(s, 2, RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0, keys), RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 1, radiance), RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 2, cells), RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, life)), 2);
	}
	rd->compute_list_set_push_constant(cl, &p_push, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, MAX(p_x, 1), MAX(p_y, 1), 1);
	rd->compute_list_end();
}

void WorldCache::capture(RID p_color, RID p_dest, const Size2i &p_half) {
	ERR_FAIL_COND(!ready);
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID s = shader.version_get_shader(version, MODE_CAPTURE);
	RD::Uniform u_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_color }));
	RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 1, p_dest);
	PushConstant pc = { { p_half.x, p_half.y }, capacity, 0 };
	_dispatch(MODE_CAPTURE, UniformSetCacheRD::get_singleton()->get_cache(s, 0, u_color, u_dest), false, pc, p_half.x, p_half.y);
}

void WorldCache::compute(RID p_tlas, RID p_depth, RID p_normal_roughness, RID p_last_picture, bool p_last_valid, RID p_query, RID p_output, const Size2i &p_half,
		const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_last_clip, uint32_t p_frame, const Settings &p_settings) {
	ERR_FAIL_COND(!ready);
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	FrameUBO u = {};
	_wc_store(p_world_to_last_clip, u.world_to_last_clip);
	_wc_store(proj * Projection(p_camera.affine_inverse()), u.world_to_clip);
	const Basis &b = p_camera.basis;
	float *rows[3] = { u.cam_row0, u.cam_row1, u.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = b.rows[r][0];
		rows[r][1] = b.rows[r][1];
		rows[r][2] = b.rows[r][2];
		rows[r][3] = p_camera.origin[r];
	}
	u.proj[0] = 1.0f / proj.columns[0][0];
	u.proj[1] = 1.0f / proj.columns[1][1];
	u.proj[2] = proj.columns[2][0];
	u.proj[3] = proj.columns[2][1];
	u.depth_ab[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	u.depth_ab[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	u.depth_ab[2] = p_half.x;
	u.depth_ab[3] = p_half.y;
	u.cell[0] = MAX(p_settings.smallest_cell, 0.01f);
	u.cell[1] = MAX(p_settings.cell_pixels, 1.0f);
	u.cell[2] = MAX(p_settings.ray_length, 1.0f);
	u.cell[3] = CLAMP(p_settings.rays, 1, 64);
	u.misc[0] = float(p_frame % 65536);
	u.misc[1] = p_settings.intensity;
	u.misc[2] = MAX(p_settings.max_samples, 1.0f);
	u.misc[3] = MAX(p_settings.life_frames, 1);
	rd->buffer_update(ubo, 0, sizeof(FrameUBO), &u);

	// The cells: rays from each live one.
	{
		RID s = shader.version_get_shader(version, MODE_UPDATE);
		RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, p_tlas);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_last(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ linear, p_last_picture }));
		PushConstant pc = { { p_half.x, p_half.y }, capacity, p_last_valid ? 1u : 0u };
		_dispatch(MODE_UPDATE, cache->get_cache(s, 0, u_tlas, u_depth, u_last), true, pc, capacity, 1);
	}
	// Each pixel's cells.
	{
		RID s = shader.version_get_shader(version, MODE_QUERY);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_normal_roughness }));
		RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 2, p_query);
		PushConstant pc = { { p_half.x, p_half.y }, capacity, 0 };
		_dispatch(MODE_QUERY, cache->get_cache(s, 0, u_depth, u_normal, u_dest), true, pc, p_half.x, p_half.y);
	}
	// The blur.
	{
		RID s = shader.version_get_shader(version, MODE_RESOLVE);
		RD::Uniform u_source(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_query }));
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 2, p_output);
		PushConstant pc = { { p_half.x, p_half.y }, capacity, 0 };
		_dispatch(MODE_RESOLVE, cache->get_cache(s, 0, u_source, u_depth, u_dest), false, pc, p_half.x, p_half.y);
	}
}
