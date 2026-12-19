/**************************************************************************/
/*  xegtao.cpp                                                            */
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

#include "xegtao.h"

#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

XeGTAO::XeGTAO() {
	Vector<String> modes;
	modes.push_back("\n#define MODE_PREFILTER\n");
	modes.push_back("\n#define MODE_MAIN\n");
	modes.push_back("\n#define MODE_DENOISE\n");
	shader.initialize(modes);
	shader_version = shader.version_create();
	RID prefilter = shader.version_get_shader(shader_version, 0);
	RID main = shader.version_get_shader(shader_version, 1);
	RID denoise = shader.version_get_shader(shader_version, 2);
	if (prefilter.is_null() || main.is_null() || denoise.is_null()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	prefilter_pipeline = rd->compute_pipeline_create(prefilter);
	main_pipeline = rd->compute_pipeline_create(main);
	denoise_pipeline = rd->compute_pipeline_create(denoise);
	// Point sampling on every level and between them ("linear between mips would blend unrelated
	// depths", Intel), with no bias.
	RD::SamplerState ss;
	ss.mag_filter = RD::SAMPLER_FILTER_NEAREST;
	ss.min_filter = RD::SAMPLER_FILTER_NEAREST;
	ss.mip_filter = RD::SAMPLER_FILTER_NEAREST;
	point_sampler = rd->sampler_create(ss);
	ready = prefilter_pipeline.is_valid() && main_pipeline.is_valid() && denoise_pipeline.is_valid() && point_sampler.is_valid();
}

XeGTAO::~XeGTAO() {
	if (point_sampler.is_valid()) {
		RD::get_singleton()->free_rid(point_sampler);
	}
	if (shader_version.is_valid()) {
		shader.version_free(shader_version);
	}
}

void XeGTAO::process(RID p_depth_texture, RID p_normal_roughness, const RID *p_depth_mip_slices, RID p_depth_mips, RID p_working_ao, RID p_working_edges, RID p_output, const Projection &p_projection, float p_z_far, const Settings &p_settings, uint32_t p_noise_index) {
	ERR_FAIL_COND(!ready);
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	RD::TextureFormat tf = rd->texture_get_format(p_output);

	PushConstant pc = {};
	pc.proj[0] = 1.0f / proj.columns[0][0];
	pc.proj[1] = 1.0f / proj.columns[1][1];
	pc.proj[2] = proj.columns[2][0];
	pc.proj[3] = proj.columns[2][1];
	pc.depth_ab[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	pc.depth_ab[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	pc.depth_ab[2] = float(p_noise_index);
	pc.depth_ab[3] = p_z_far;
	pc.size[0] = tf.width;
	pc.size[1] = tf.height;
	pc.pixel_size[0] = 1.0f / tf.width;
	pc.pixel_size[1] = 1.0f / tf.height;
	pc.effect_radius = MAX(p_settings.radius, 0.01f);
	pc.falloff_range = CLAMP(p_settings.falloff_range, 0.01f, 1.0f);
	pc.sample_distribution_power = p_settings.sample_distribution_power;
	pc.thin_occluder_compensation = p_settings.thin_occluder_compensation;
	pc.final_value_power = p_settings.final_value_power;
	pc.depth_mip_sampling_offset = p_settings.depth_mip_sampling_offset;
	pc.slice_count = MAX(p_settings.slices, 1);
	pc.steps_per_slice = MAX(p_settings.steps, 1);
	pc.denoise_blur_beta = 1.2f;
	pc.fade_from = p_settings.fade_from;
	pc.fade_to = p_settings.fade_to;

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	// 1. The view-space depth pyramid: each group makes a 16 x 16 tile.
	{
		RID sh = shader.version_get_shader(shader_version, 0);
		RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_depth_texture }));
		RD::Uniform u_m0(RD::UNIFORM_TYPE_IMAGE, 1, p_depth_mip_slices[0]);
		RD::Uniform u_m1(RD::UNIFORM_TYPE_IMAGE, 2, p_depth_mip_slices[1]);
		RD::Uniform u_m2(RD::UNIFORM_TYPE_IMAGE, 3, p_depth_mip_slices[2]);
		RD::Uniform u_m3(RD::UNIFORM_TYPE_IMAGE, 4, p_depth_mip_slices[3]);
		RD::Uniform u_m4(RD::UNIFORM_TYPE_IMAGE, 5, p_depth_mip_slices[4]);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, prefilter_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(sh, 0, u_depth, u_m0, u_m1, u_m2, u_m3, u_m4), 0);
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch(cl, (tf.width + 15) / 16, (tf.height + 15) / 16, 1);
		rd->compute_list_end();
	}
	// 2. Horizons.
	{
		RID sh = shader.version_get_shader(shader_version, 1);
		RD::Uniform u_mips(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ point_sampler, p_depth_mips }));
		RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_normal_roughness }));
		RD::Uniform u_ao(RD::UNIFORM_TYPE_IMAGE, 2, p_working_ao);
		RD::Uniform u_edges(RD::UNIFORM_TYPE_IMAGE, 3, p_working_edges);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, main_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(sh, 0, u_mips, u_normal, u_ao, u_edges), 0);
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
		rd->compute_list_end();
	}
	// 3. Denoise into SSAO's texture.
	{
		RID sh = shader.version_get_shader(shader_version, 2);
		RD::Uniform u_ao(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_working_ao }));
		RD::Uniform u_edges(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_working_edges }));
		RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 2, p_output);
		RD::ComputeListID cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, denoise_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(sh, 0, u_ao, u_edges, u_out), 0);
		rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
		rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
		rd->compute_list_end();
	}
}
