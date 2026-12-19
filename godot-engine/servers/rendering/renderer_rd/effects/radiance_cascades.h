/**************************************************************************/
/*  radiance_cascades.h                                                   */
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
#include "servers/rendering/renderer_rd/shaders/effects/radiance_cascades.glsl.gen.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Screen-space radiance cascades (Command Engine RT-GI prototype; Sannikov 2023, Osborne & Sannikov
// 2024). Light from the frame's emissive effects and steep lit surfaces, gathered over the whole
// screen at a cost that does not depend on the number of lights; no ray-tracing hardware. Forward+
// only. See shaders/effects/radiance_cascades.glsl.
class RadianceCascades {
public:
	struct Settings {
		int cascades = 5;
		int spacing = 2; // Cascade 0's probe spacing, half-size pixels.
		float intensity = 1.0;
		float effects_gain = 16.0; // Effect sprites are LDR; 16 makes their light read at the strategy camera (RT-GI judging).
		float bounce = 0.1; // Higher bounce washes out night scenes.
		float knee_low = 0.05;
		float knee_high = 0.5;
		float emission_per_elmo = 1.0 / 32.0;
		float falloff = 96.0;
		float lift = 8.0;
		float soft = 16.0;
		float rise = 0.15;
		float elevation = 0.6;
		float temporal = 0.2; // Of a frame's own gather in the irradiance; the rest the last frames' (1: none kept).
		bool rise_only = false; // History given up only where the light rose (a blast), not where it flickered.
	};

	RadianceCascades();
	~RadianceCascades();

	bool is_ready() const { return ready; }

	// End of the opaque pass: the solid picture at half size into p_dest (RGBA16F).
	void capture_opaque(RID p_color, bool p_msaa, RID p_dest, const Size2i &p_half);
	// End of the transparent pass: the emission at half size into p_dest (RGBA16F), kept for next frame.
	void capture_final(RID p_color, bool p_layer, RID p_opaque, RID p_normal_roughness, RID p_depth, RID p_dest, const Size2i &p_half, const Transform3D &p_camera, const Settings &p_settings);
	// After the depth prepass: the field, the cascades and the irradiance (RGBA16F, half size) the scene
	// shader adds. p_field has one mip per cascade; p_cascade_a/b are ping-pong probe textures.
	void compute(RID p_depth, RID p_normal_roughness, RID p_emission, bool p_emission_valid, RID p_field, const Vector<RID> &p_field_mips, RID p_cascade_a, RID p_cascade_b, RID p_irradiance, RID p_history, bool p_history_valid, const Size2i &p_half, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_prev_clip, const Settings &p_settings);

	// Size of the probe textures for a half-size picture.
	static Size2i cascade_size(const Size2i &p_half, const Settings &p_settings);

private:
	enum Mode {
		MODE_CAPTURE_OPAQUE,
		MODE_CAPTURE_OPAQUE_MSAA,
		MODE_CAPTURE_FINAL,
		MODE_FIELD,
		MODE_MIP,
		MODE_CASCADE,
		MODE_GATHER,
		MODE_MAX
	};

	struct PushConstant {
		int32_t size[2];
		int32_t cascade;
		int32_t prev_valid;
	};

	struct FrameUBO {
		float world_to_prev_clip[16];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float proj[4];
		float depth_ab[4];
		float view_up[4];
		float fx[4];
		float march[4];
		float misc[4];
		float temporal[4];
	};

	RadianceCascadesShaderRD shader;
	RID version;
	RID pipelines[MODE_MAX];
	RID frame_ubo; // compute()
	RID capture_ubo; // capture_final()
	bool ready = false;

	void _fill(FrameUBO &r_ubo, const Size2i &p_half, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_prev_clip, const Settings &p_settings);
	void _dispatch(Mode p_mode, RID p_set0, RID p_ubo, const PushConstant &p_push, int p_x, int p_y);
};

} // namespace RendererRD
