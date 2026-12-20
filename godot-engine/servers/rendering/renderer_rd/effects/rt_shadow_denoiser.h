/**************************************************************************/
/*  rt_shadow_denoiser.h                                                  */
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

#include "core/templates/hash_map.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_shadow_denoiser.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Denoiser for the ray-traced sun shadow (one ray per pixel): a port of AMD FidelityFX Shadow
// Denoiser (FidelityFX SDK v1.1.4, MIT). Packs the rays into tile masks, skips tiles that are all
// lit or all shadowed, reprojects and accumulates the visibility over frames (clamped to the
// neighbourhood's statistics), then three edge-avoiding a-trous passes. A separate pass after the
// trace: the trace itself is RTSunShadow's.
class RTShadowDenoiser {
public:
	static bool is_supported();

	// p_scope: the render buffers' scope for its history (one per traced signal: the sun, the local lights).
	explicit RTShadowDenoiser(const StringName &p_scope = StringName());
	~RTShadowDenoiser();

	// p_traced: the trace pass's RG16F (visibility, hit distance). Writes p_output (R8, the visibility the
	// scene shader reads). Keeps its history in p_render_buffers. p_sun_angle: the sun's angular diameter, radians.
	// RT-REVISIT-B: p_rays_per_pixel_divisor as RTSunShadow::trace()'s (pixels not traced this frame are filled
	// from this frame's rays, never their old ones); p_tlas and p_instance_motion (RTSunShadow::get_instance_motion(),
	// may be null) let moving casters keep their history.
	// p_trust_penumbra_px >= 0: a caller's own trust (ReSTIR's local lights), which also keeps the sun's
	// RT-REVISIT-B tuning (penumbra-limited filter, clamp_own_ray, trust_both) off and the variance remap on.
	void denoise(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_depth_texture, RID p_traced, RID p_output, const Projection &p_projection, const Transform3D &p_camera, float p_sun_angle, uint64_t p_frame, int p_rays_per_pixel_divisor = 1, RID p_tlas = RID(), RID p_instance_motion = RID(), float p_trust_penumbra_px = -1.0f);

private:
	enum Mode {
		MODE_PREPARE,
		MODE_CLASSIFY,
		MODE_FILTER,
		MODE_FILTER_FINAL,
		MODE_CLASSIFY_MOTION,
		MODE_MAX
	};

	struct PushConstant {
		int32_t pass_index;
		int32_t step_size;
		int32_t pad[2];
	};

	struct Data {
		float proj[4];
		float prev_proj[4];
		float reproj_row0[4];
		float reproj_row1[4];
		float reproj_row2[4];
		float depth[4];
		float size[4];
		float sun[4];
		float sparse[4]; // Divisor, turn, object motion, penumbra-limited filter.
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float prev_view_row0[4];
		float prev_view_row1[4];
		float prev_view_row2[4];
		float pad[4];
	};
	static_assert(sizeof(Data) == 256);

	struct History {
		Transform3D camera;
		float proj[4] = {};
		Size2i size;
		uint32_t parity = 0;
		uint64_t last_frame = 0;
		bool valid = false;
		RID ubo;
	};

	RtShadowDenoiserShaderRD shader;
	RID shader_version;
	RID pipelines[MODE_MAX];
	bool initialized = false;
	StringName scope_name;
	HashMap<ObjectID, History> histories;

	void _prune(uint64_t p_frame);
};

} // namespace RendererRD
