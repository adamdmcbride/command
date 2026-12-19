/**************************************************************************/
/*  rt_sky_occlusion.cpp                                                  */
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

#include "rt_sky_occlusion.h"

#include "core/config/project_settings.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server.h"

using namespace RendererRD;

RTSkyOcclusion::RTSkyOcclusion() {
	RenderingDevice *rd = RD::get_singleton();
	if (rd == nullptr || !rd->has_feature(RD::SUPPORTS_RAY_QUERY)) {
		return;
	}
	Vector<String> modes;
	modes.push_back("\n#define MODE_TRACE\n");
	modes.push_back("\n#define MODE_ACCUMULATE\n");
	modes.push_back("\n#define MODE_FILTER\n");
	modes.push_back("\n#define MODE_TRACE\n#define RT_QUERY_LOOP\n");
	shader.initialize(modes);
	version = shader.version_create();
	ready = true;
	for (int i = 0; i < MODE_MAX; i++) {
		RID s = shader.version_get_shader(version, i);
		if (s.is_valid()) {
			pipelines[i] = rd->compute_pipeline_create(s);
		}
		ready = ready && (pipelines[i].is_valid() || i == MODE_TRACE_QUERY);
	}
}

RTSkyOcclusion::~RTSkyOcclusion() {
	if (version.is_valid()) {
		shader.version_free(version);
	}
}

void RTSkyOcclusion::process(RID p_tlas, RID p_depth, RID p_traced, const RID p_history[2], RID p_output, const Camera &p_camera, const Camera &p_last, bool p_history_valid, const Settings &p_settings, uint32_t p_frame) {
	ERR_FAIL_COND(!ready || p_tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	RID nearest = MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RD::TextureFormat full = rd->texture_get_format(p_output);
	const RD::TextureFormat half = rd->texture_get_format(p_traced);

	Projection correction;
	correction.set_depth_correction(true);
	PushConstant pc = {};
	const Projection *projections[2] = { &p_camera.projection, &p_last.projection };
	float *targets[2] = { pc.proj, pc.prev_proj };
	for (int i = 0; i < 2; i++) {
		const Projection proj = correction * *projections[i];
		targets[i][0] = 1.0f / proj.columns[0][0];
		targets[i][1] = 1.0f / proj.columns[1][1];
		targets[i][2] = proj.columns[2][0];
		targets[i][3] = proj.columns[2][1];
	}
	const Projection inv = (correction * p_camera.projection).inverse();
	const float c2w = inv.columns[2][3];
	pc.shape[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	pc.shape[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	pc.size_rays[0] = full.width;
	pc.size_rays[1] = full.height;
	pc.size_rays[2] = p_settings.rays;
	pc.size_rays[3] = int(CLAMP(p_settings.ground_light, 0.0f, 1.0f) * 255.0f + 0.5f);

	auto set_rows = [&pc](const Transform3D &p_t) {
		for (int r = 0; r < 3; r++) {
			for (int c = 0; c < 3; c++) {
				pc.rows[r][c] = p_t.basis.rows[r][c];
			}
			pc.rows[r][3] = p_t.origin[r];
		}
	};
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
	auto run = [&](int p_mode, RID p_set, const RD::TextureFormat &p_size) {
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, pipelines[p_mode]);
		rd->compute_list_bind_uniform_set(cl, p_set, 0);
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch_threads(cl, p_size.width, p_size.height, 1);
		rd->compute_list_end();
	};

	const int trace = !GLOBAL_GET_CACHED(bool, "rendering/raytracing/opaque_intersector") && pipelines[MODE_TRACE_QUERY].is_valid() ? MODE_TRACE_QUERY : MODE_TRACE;
	set_rows(p_camera.transform);
	pc.shape[2] = MAX(p_settings.distance, 0.01f);
	pc.shape[3] = float(p_frame % 1024);
	run(trace, cache->get_cache(shader.version_get_shader(version, trace), 0, RD::Uniform(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, p_tlas), u_depth, RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 2, p_traced)), half);

	set_rows(p_last.transform.affine_inverse() * p_camera.transform);
	pc.shape[2] = float(MAX(p_settings.frames, 1));
	pc.shape[3] = p_history_valid && p_settings.frames > 1 ? 1.0f : 0.0f;
	run(MODE_ACCUMULATE, cache->get_cache(shader.version_get_shader(version, MODE_ACCUMULATE), 0, RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_traced })), u_depth, RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_history[0] })), RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 3, p_history[1])), half);

	pc.shape[2] = CLAMP(p_settings.floor_light, 0.0f, 1.0f);
	pc.shape[3] = 0.0f;
	run(MODE_FILTER, cache->get_cache(shader.version_get_shader(version, MODE_FILTER), 0, RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_history[1] })), u_depth, RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 2, p_output)), full);
}
