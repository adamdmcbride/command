/**************************************************************************/
/*  restir.h                                                              */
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

#pragma once

#include "core/math/projection.h"
#include "core/math/transform_3d.h"
#include "core/templates/hash_map.h"
#include "servers/rendering/renderer_rd/effects/rt_shadow_denoiser.h"
#include "servers/rendering/renderer_rd/shaders/effects/restir_di.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/restir_gi.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Command Engine RT-RESTIR: reservoir resampling (ReSTIR) for Forward+ with ray queries, against the sun
// shadow's TLAS. See shaders/effects/restir_di.glsl and restir_gi.glsl.
//  - DI: the local (omni and spot) lights' shadows as one visibility ratio, one shadow ray per half-size pixel
//    to a light drawn by spatiotemporal reservoir resampling from the pixel's Forward+ cluster; then AMD's
//    shadow denoiser (a second instance, its own history); then the full-size ratio the scene shader uses.
//  - GI: one-bounce diffuse light, one ray per half-size pixel, its hit lit from the last picture, reused
//    over frames and neighbours; the scene shader adds it times albedo (as the radiance cascades do).
class ReSTIR {
public:
	struct DISettings {
		int candidates = 8;
		float temporal_cap = 20.0;
		int spatial_neighbours = 4;
		float spatial_radius = 8.0;
		float soft_share = 0.05; // Light radius as a share of its range, where the light has no size.
		bool denoise = true;
		float depth_tolerance = 0.1;
		float normal_cos = 0.9;
	};
	struct DIInputs {
		RID tlas;
		RID depth; // Full size.
		RID omni_lights;
		RID spot_lights;
		uint32_t omni_count = 0;
		uint32_t spot_count = 0;
		RID cluster_buffer;
		uint32_t cluster_shift = 5;
		uint32_t cluster_width = 1;
		uint32_t cluster_div32 = 16;
		uint32_t cluster_type_size = 0;
		float z_far = 1.0;
		RID remap;
		uint32_t remap_count = 0;
		RID output; // Full-size R8 ratio.
	};
	struct GISettings {
		float intensity = 1.0;
		float ray_length = 512.0;
		float temporal_cap = 20.0;
		int spatial_neighbours = 4;
		float spatial_radius = 10.0;
		float depth_tolerance = 0.1;
		float normal_cos = 0.9;
		float blend = 0.2;
	};

	static bool is_supported();
	ReSTIR();
	~ReSTIR();
	bool is_di_ready() const { return di_ready; }
	bool is_gi_ready() const { return gi_ready; }

	void di_process(Ref<RenderSceneBuffersRD> p_render_buffers, const DIInputs &p_in, const Projection &p_projection, const Transform3D &p_camera, uint64_t p_frame, const DISettings &p_settings);

	// End of frame: the finished picture at half size (the light a bounce ray sees next frame).
	void gi_capture(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_color, const Projection &p_projection, const Transform3D &p_camera);
	// After the depth prepass: writes the half-size irradiance (E / pi, RGBA16F) and returns it, or RID().
	RID gi_process(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_tlas, RID p_depth, RID p_normal_roughness, const Projection &p_projection, const Transform3D &p_camera, uint64_t p_frame, const GISettings &p_settings);

private:
	enum DIMode {
		DI_TEMPORAL,
		DI_SPATIAL,
		DI_UPSAMPLE,
		DI_MAX
	};
	enum GIMode {
		GI_CAPTURE,
		GI_TEMPORAL,
		GI_SPATIAL,
		GI_RESOLVE,
		GI_MAX
	};

	struct DIFrame {
		float prev_world_to_clip[16];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float proj[4];
		float depth_ab[4];
		float size[4];
		uint32_t cluster[4];
		uint32_t counts[4];
		float settings[4];
		float settings2[4];
	};
	static_assert(sizeof(DIFrame) == 224);

	struct GIFrame {
		float prev_world_to_clip[16];
		float last_picture_world_to_clip[16];
		float world_to_clip[16];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float proj[4];
		float depth_ab[4];
		float size[4];
		float settings[4];
		float settings2[4];
		float settings3[4];
	};
	static_assert(sizeof(GIFrame) == 336);

	struct History {
		Projection world_to_clip; // The last frame this history was written in.
		Size2i size;
		uint64_t last_frame = 0;
		bool valid = false;
		uint32_t parity = 0;
		RID ubo;
		// GI only: the captured picture's.
		Projection picture_world_to_clip;
		bool picture_valid = false;
	};

	RestirDiShaderRD di_shader;
	RID di_version;
	RID di_pipelines[DI_MAX];
	bool di_ready = false;
	RestirGiShaderRD gi_shader;
	RID gi_version;
	RID gi_pipelines[GI_MAX];
	bool gi_ready = false;
	RTShadowDenoiser *denoiser = nullptr;
	HashMap<ObjectID, History> di_histories;
	HashMap<ObjectID, History> gi_histories;

	void _prune(HashMap<ObjectID, History> &p_histories, uint64_t p_frame);
};

} // namespace RendererRD
