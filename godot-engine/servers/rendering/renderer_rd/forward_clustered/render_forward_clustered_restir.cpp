/**************************************************************************/
/*  render_forward_clustered_restir.cpp                                   */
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


// Forward+ ReSTIR (Command Engine RT-RESTIR): DI for the local lights' traced shadows (called from
// _rt_local_shadow_process once the light buffers and clusters are built) and one-bounce GI (after the depth
// prepass; the picture its rays see is kept at the end of each frame). Both trace against the sun shadow's TLAS.

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "servers/rendering/renderer_rd/storage_rd/light_storage.h"
#include "servers/rendering/rendering_server_globals.h"

using namespace RendererSceneRenderImplementation;

#define DI_SETTING(m_name) "rendering/lights_and_shadows/positional_shadow/" m_name
#define GI_SETTING(m_name) "rendering/global_illumination/restir_gi/" m_name

bool RenderForwardClustered::_restir_create() {
	if (!RendererRD::ReSTIR::is_supported()) {
		return false;
	}
	if (restir == nullptr) { // (Made the first time it is on: no shaders compiled while off.)
		restir = memnew(RendererRD::ReSTIR);
	}
	return true;
}

bool RenderForwardClustered::_restir_claim_view(const RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	if (rb.is_null() || rb->get_view_count() != 1) {
		return false;
	}
	const RID target = rb->get_render_target();
	const Size2i size = rb->get_internal_size();
	const int64_t area = int64_t(size.x) * int64_t(size.y);
	const uint64_t frame = RSG::rasterizer->get_frame_number();
	const bool held = restir_view_target.is_valid() && frame <= restir_view_frame + 1;
	if (target != restir_view_target && held && area <= restir_view_area) {
		return false; // A smaller view while the claimed one still renders.
	}
	if (target != restir_view_target) {
		// Another view's numbering: no light carries its reservoir over into this one.
		RendererRD::LightStorage::get_singleton()->restart_restir_light_tracking();
	}
	restir_view_target = target;
	restir_view_area = area;
	restir_view_frame = frame;
	return true;
}

bool RenderForwardClustered::_restir_di_process(RenderDataRD *p_render_data, RID p_output) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	// Lights keep their reservoirs across frames through the light storage's index remap (kept for this view
	// alone: _restir_claim_view()).
	if (!restir_view_now || !_restir_create() || !restir->is_di_ready() || current_cluster_builder == nullptr || light_storage->get_restir_light_remap_buffer().is_null()) {
		return false;
	}
	RendererRD::ReSTIR::DIInputs in;
	in.tlas = rt_sun_shadow->get_tlas();
	in.depth = rb->get_depth_texture();
	in.omni_lights = light_storage->get_omni_light_buffer();
	in.spot_lights = light_storage->get_spot_light_buffer();
	in.omni_count = light_storage->get_omni_light_count();
	in.spot_count = light_storage->get_spot_light_count();
	in.cluster_buffer = current_cluster_builder->get_cluster_buffer();
	const Size2i size = rb->get_internal_size();
	const uint32_t cluster_size = p_render_data->cluster_size;
	in.cluster_shift = Math::get_shift_from_power_of_2(cluster_size);
	in.cluster_div32 = p_render_data->cluster_max_elements / 32;
	in.cluster_width = Math::division_round_up((uint32_t)size.width, cluster_size);
	const uint32_t cluster_height = Math::division_round_up((uint32_t)size.height, cluster_size);
	in.cluster_type_size = in.cluster_width * cluster_height * (in.cluster_div32 + 32);
	in.z_far = p_render_data->scene_data->z_far;
	in.remap = light_storage->get_restir_light_remap_buffer();
	in.remap_count = light_storage->get_restir_light_remap_count();
	in.output = p_output;

	RendererRD::ReSTIR::DISettings s;
	s.candidates = GLOBAL_GET_CACHED(int, DI_SETTING("ray_traced_local_restir_candidates"));
	s.temporal_cap = GLOBAL_GET_CACHED(float, DI_SETTING("ray_traced_local_restir_temporal_cap"));
	s.spatial_neighbours = GLOBAL_GET_CACHED(int, DI_SETTING("ray_traced_local_restir_spatial_neighbours"));
	s.spatial_radius = GLOBAL_GET_CACHED(float, DI_SETTING("ray_traced_local_restir_spatial_radius"));
	s.soft_share = GLOBAL_GET_CACHED(float, DI_SETTING("ray_traced_local_soft_size"));
	s.denoise = GLOBAL_GET_CACHED(bool, DI_SETTING("ray_traced_local_denoiser"));
	restir->di_process(rb, in, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, RSG::rasterizer->get_frame_number(), s);
	return true;
}

bool RenderForwardClustered::_restir_gi_wanted(const RenderDataRD *p_render_data) {
	if (!GLOBAL_GET_CACHED(bool, GI_SETTING("enabled"))) {
		return false;
	}
	if (p_render_data->render_buffers.is_null() || p_render_data->render_buffers->get_view_count() != 1) {
		return false;
	}
	return _restir_create() && restir->is_gi_ready();
}

bool RenderForwardClustered::_restir_gi_compute(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	RENDER_TIMESTAMP("ReSTIR GI");
	RD::get_singleton()->draw_command_begin_label("ReSTIR GI");
	RendererRD::ReSTIR::GISettings s;
	s.intensity = GLOBAL_GET_CACHED(float, GI_SETTING("intensity"));
	s.ray_length = GLOBAL_GET_CACHED(float, GI_SETTING("ray_length"));
	s.temporal_cap = GLOBAL_GET_CACHED(float, GI_SETTING("temporal_cap"));
	s.spatial_neighbours = GLOBAL_GET_CACHED(int, GI_SETTING("spatial_neighbours"));
	s.spatial_radius = GLOBAL_GET_CACHED(float, GI_SETTING("spatial_radius"));
	s.blend = GLOBAL_GET_CACHED(float, GI_SETTING("temporal_blend"));
	restir_gi_texture = restir->gi_process(rb, rt_sun_shadow->get_tlas(), rb->get_depth_texture(0), p_normal_roughness, p_render_data->scene_data->cam_projection,
			p_render_data->scene_data->cam_transform, RSG::rasterizer->get_frame_number(), s);
	RENDER_TIMESTAMP("ReSTIR GI end");
	RD::get_singleton()->draw_command_end_label();
	return restir_gi_texture.is_valid();
}

void RenderForwardClustered::_restir_gi_capture(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	if (!restir_gi_ready) {
		return; // The frame block (sizes) is written by gi_process.
	}
	RENDER_TIMESTAMP("ReSTIR GI: Capture");
	RD::get_singleton()->draw_command_begin_label("ReSTIR GI: Capture");
	restir->gi_capture(rb, rb->get_internal_texture(0), p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform);
	RENDER_TIMESTAMP("ReSTIR GI: Capture end");
	RD::get_singleton()->draw_command_end_label();
}
