/**************************************************************************/
/*  ddgi.cpp                                                              */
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

#include "ddgi.h"

#include "core/math/random_pcg.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server_globals.h"
#include "servers/rendering/storage/utilities.h"

using namespace RendererRD;

#define DDGI_IRR 10 // 8x8 and a border.
#define DDGI_DIST 18 // 16x16 and a border.

bool DDGI::is_supported() {
	RenderingDevice *rd = RD::get_singleton();
	return rd != nullptr && rd->has_feature(RD::SUPPORTS_RAY_QUERY);
}

DDGI::DDGI() {
	if (!is_supported()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	Vector<String> modes;
	modes.push_back("\n#define MODE_CAPTURE\n");
	modes.push_back("\n#define MODE_PLACE\n");
	modes.push_back("\n#define MODE_TRACE\n");
	modes.push_back("\n#define MODE_UPDATE\n");
	modes.push_back("\n#define MODE_APPLY\n");
	shader.initialize(modes);
	version = shader.version_create();
	ready = true;
	for (int i = 0; i < MODE_MAX; i++) {
		RID s = shader.version_get_shader(version, i);
		if (s.is_null()) {
			ready = false;
			ERR_PRINT(vformat("DDGI: mode %d did not compile.", i));
			continue;
		}
		pipelines[i] = rd->compute_pipeline_create(s);
	}
	ubo = rd->uniform_buffer_create(sizeof(FrameUBO));
}

void DDGI::_free_probes() {
	RenderingDevice *rd = RD::get_singleton();
	for (RID *r : { &probes, &rays, &irradiance, &distance }) {
		if (r->is_valid()) {
			rd->free_rid(*r);
			*r = RID();
		}
	}
}

DDGI::~DDGI() {
	RenderingDevice *rd = RD::get_singleton();
	_free_probes();
	if (ubo.is_valid()) {
		rd->free_rid(ubo);
	}
	if (version.is_valid()) {
		shader.version_free(version);
	}
}

void DDGI::_ensure(int p_columns, int p_layers, int p_rays) {
	if (p_columns == columns && p_layers == layers && p_rays == ray_count && probes.is_valid()) {
		return;
	}
	_free_probes();
	columns = p_columns;
	layers = p_layers;
	ray_count = p_rays;
	RenderingDevice *rd = RD::get_singleton();
	const uint32_t count = uint32_t(columns * columns * layers);
	Vector<uint8_t> zero;
	zero.resize_initialized(count * 32);
	probes = rd->storage_buffer_create(count * 32, zero);
	rays = rd->storage_buffer_create(count * ray_count * 16);
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
	RD::TextureFormat tf;
	tf.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
	tf.width = columns * layers * DDGI_IRR;
	tf.height = columns * DDGI_IRR;
	tf.usage_bits = usage;
	irradiance = rd->texture_create(tf, RD::TextureView());
	rd->texture_clear(irradiance, Color(0, 0, 0, 1), 0, 1, 0, 1);
	tf.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT; // (rg used: rgba16f is read-write on every Metal GPU, rg16f is not)
	tf.width = columns * layers * DDGI_DIST;
	tf.height = columns * DDGI_DIST;
	distance = rd->texture_create(tf, RD::TextureView());
	rd->texture_clear(distance, Color(0, 0, 0, 0), 0, 1, 0, 1);
}

static void _ddgi_store(const Projection &p_m, float *r_out) {
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			r_out[c * 4 + r] = p_m.columns[c][r];
		}
	}
}

// p_buffers: 0 none, 1 probes, 2 probes and rays.
void DDGI::_dispatch(Mode p_mode, RID p_set0, int p_buffers, const PushConstant &p_push, int p_x, int p_y) {
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	RID s = shader.version_get_shader(version, p_mode);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, pipelines[p_mode]);
	rd->compute_list_bind_uniform_set(cl, p_set0, 0);
	rd->compute_list_bind_uniform_set(cl, cache->get_cache(s, 1, RD::Uniform(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, ubo)), 1);
	if (p_buffers == 1) {
		rd->compute_list_bind_uniform_set(cl, cache->get_cache(s, 2, RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0, probes)), 2);
	} else if (p_buffers == 2) {
		rd->compute_list_bind_uniform_set(cl, cache->get_cache(s, 2, RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0, probes), RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 1, rays)), 2);
	}
	rd->compute_list_set_push_constant(cl, &p_push, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, MAX(p_x, 1), MAX(p_y, 1), 1);
	rd->compute_list_end();
}

void DDGI::capture(RID p_color, RID p_dest, const Size2i &p_half) {
	ERR_FAIL_COND(!ready);
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID s = shader.version_get_shader(version, MODE_CAPTURE);
	RD::Uniform u_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_color }));
	RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 1, p_dest);
	PushConstant pc = { { p_half.x, p_half.y }, 0, 0 };
	_dispatch(MODE_CAPTURE, UniformSetCacheRD::get_singleton()->get_cache(s, 0, u_color, u_dest), 0, pc, p_half.x, p_half.y);
}

void DDGI::compute(RID p_tlas, RID p_depth, RID p_normal_roughness, RID p_last_picture, bool p_last_valid, RID p_output, const Size2i &p_half,
		const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_last_clip, uint32_t p_frame,
		const Vector3 &p_to_sun, const Color &p_sun, const Settings &p_settings) {
	ERR_FAIL_COND(!ready);
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *ms = MaterialStorage::get_singleton();
	RID nearest = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = ms->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	const int cols = CLAMP(p_settings.columns, 4, 128);
	const int lays = CLAMP(p_settings.layers, 1, 16);
	const int nrays = CLAMP(p_settings.rays, 8, 256);
	_ensure(cols, lays, nrays);
	const uint32_t count = uint32_t(cols * cols * lays);

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];

	// The grid: centred where the view's middle meets the ground (taken as y = 0 here; the probes then
	// stand on the real ground), wide enough for the view, its spacing a power of two (so zooming
	// restarts the probes only at each doubling).
	const Vector3 eye = p_camera.origin;
	const Vector3 forward = -p_camera.basis.get_column(2).normalized();
	float dist = 600.0f;
	if (forward.y < -0.05f && eye.y > 0.0f) {
		dist = -eye.y / forward.y;
	}
	dist = CLAMP(dist, 50.0f, 20000.0f);
	const Vector3 centre = eye + forward * dist;
	const float tan_half_y = 1.0f / MAX(Math::abs(proj.columns[1][1]), 1e-4f);
	const float aspect = Math::abs(proj.columns[1][1]) / MAX(Math::abs(proj.columns[0][0]), 1e-4f);
	float spacing = p_settings.spacing;
	if (spacing <= 0.0f) {
		const float width = 2.0f * dist * tan_half_y * MAX(aspect, 1.0f);
		spacing = CLAMP(float(Math::next_power_of_2(uint32_t(MAX(width * 1.3f / float(cols), 1.0f)))), 8.0f, 512.0f);
	}
	const float layer_spacing = MAX(spacing * p_settings.layer_scale, 1.0f);

	FrameUBO u = {};
	_ddgi_store(p_world_to_last_clip, u.world_to_last_clip);
	_ddgi_store(proj * Projection(p_camera.affine_inverse()), u.world_to_clip);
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
	u.grid[0] = Math::floor(centre.x / spacing) - float(cols / 2);
	u.grid[1] = Math::floor(centre.z / spacing) - float(cols / 2);
	u.grid[2] = spacing;
	u.grid[3] = layer_spacing;
	u.counts[0] = cols;
	u.counts[1] = lays;
	u.counts[2] = nrays;
	u.counts[3] = int32_t(p_frame % 65536);
	u.sun_dir[0] = p_to_sun.x;
	u.sun_dir[1] = p_to_sun.y;
	u.sun_dir[2] = p_to_sun.z;
	u.sun_dir[3] = p_to_sun.length_squared() > 0.5f ? 1.0f : 0.0f;
	u.sun_color[0] = p_sun.r;
	u.sun_color[1] = p_sun.g;
	u.sun_color[2] = p_sun.b;
	u.sun_color[3] = p_settings.hit_albedo;
	u.misc[0] = p_settings.intensity;
	u.misc[1] = CLAMP(p_settings.hysteresis, 0.0f, 0.999f);
	u.misc[2] = spacing * MAX(p_settings.ray_length_scale, 0.5f);
	u.misc[3] = layer_spacing * p_settings.normal_bias;
	u.misc2[0] = p_settings.visibility ? 1.0f : 0.0f;
	u.misc2[1] = eye.y + 64.0f;
	u.misc2[2] = p_last_valid ? 1.0f : 0.0f;
	u.misc2[3] = MAX(spacing, layer_spacing) * 1.5f;
	// A random rotation of the ray set each frame (Shoemake's uniform random quaternion).
	RandomPCG rng(uint64_t(p_frame) * 2654435761u + 1u);
	const float u1 = rng.randf(), u2 = rng.randf() * Math::TAU, u3 = rng.randf() * Math::TAU;
	Quaternion q(Math::sqrt(1.0f - u1) * Math::sin(u2), Math::sqrt(1.0f - u1) * Math::cos(u2), Math::sqrt(u1) * Math::sin(u3), Math::sqrt(u1) * Math::cos(u3));
	Basis rot(q.normalized());
	float *rr[3] = { u.rot0, u.rot1, u.rot2 };
	for (int r = 0; r < 3; r++) {
		rr[r][0] = rot.rows[r][0];
		rr[r][1] = rot.rows[r][1];
		rr[r][2] = rot.rows[r][2];
	}
	u.misc3[0] = CLAMP(p_settings.sky_occlusion, 0.0f, 1.0f);
	u.misc3[1] = MAX(p_settings.effects_gain, 1.0f);
	u.misc3[2] = MAX(p_settings.effects_threshold, 0.0f);
	rd->buffer_update(ubo, 0, sizeof(FrameUBO), &u);

	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, p_tlas);
	// Place.
	{
		RID s = shader.version_get_shader(version, MODE_PLACE);
		PushConstant pc = { { 0, 0 }, count, 0 };
		_dispatch(MODE_PLACE, cache->get_cache(s, 0, u_tlas), 1, pc, cols * cols, 1);
	}
	// Trace.
	RENDER_TIMESTAMP("DDGI: Trace");
	{
		RID s = shader.version_get_shader(version, MODE_TRACE);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_last(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ linear, p_last_picture }));
		RD::Uniform u_irr(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 8, Vector<RID>({ linear, irradiance }));
		PushConstant pc = { { 0, 0 }, count, 0 };
		_dispatch(MODE_TRACE, cache->get_cache(s, 0, u_tlas, u_depth, u_last, u_irr), 2, pc, int(count) * nrays, 1);
	}
	// Update.
	RENDER_TIMESTAMP("DDGI: Update");
	{
		RID s = shader.version_get_shader(version, MODE_UPDATE);
		RD::Uniform u_irr(RD::UNIFORM_TYPE_IMAGE, 0, irradiance);
		RD::Uniform u_dist(RD::UNIFORM_TYPE_IMAGE, 1, distance);
		const int w = cols * lays * DDGI_DIST;
		const int h = cols * DDGI_DIST;
		PushConstant pc = { { w, h }, count, 0 };
		_dispatch(MODE_UPDATE, cache->get_cache(s, 0, u_irr, u_dist), 2, pc, w, h);
	}
	// Apply.
	RENDER_TIMESTAMP("DDGI: Apply");
	{
		RID s = shader.version_get_shader(version, MODE_APPLY);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_depth }));
		RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_normal_roughness }));
		RD::Uniform u_dest(RD::UNIFORM_TYPE_IMAGE, 2, p_output);
		RD::Uniform u_irr(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 8, Vector<RID>({ linear, irradiance }));
		RD::Uniform u_dist(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 9, Vector<RID>({ linear, distance }));
		PushConstant pc = { { p_half.x, p_half.y }, count, 0 };
		_dispatch(MODE_APPLY, cache->get_cache(s, 0, u_depth, u_normal, u_dest, u_irr, u_dist), 1, pc, p_half.x, p_half.y);
	}
}
