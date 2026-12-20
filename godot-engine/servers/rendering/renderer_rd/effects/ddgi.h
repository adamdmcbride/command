/**************************************************************************/
/*  ddgi.h                                                                */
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
#include "servers/rendering/renderer_rd/shaders/effects/ddgi.glsl.gen.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Dynamic diffuse GI probes (Command Engine RT-GI2 prototype; after Majercik et al., JCGT 2019 and
// 2021; our own code): a scrolling grid of irradiance and distance probes over the view, traced with
// ray queries against the sun shadow's TLAS. Forward+ with ray queries only (in hardware on M3 and
// later; on the shader cores on M1 and M2). See shaders/effects/ddgi.glsl.
class DDGI {
public:
	struct Settings {
		float intensity = 1.0;
		int columns = 32; // A side.
		int layers = 4;
		int rays = 64; // Per probe per frame.
		float spacing = 0.0; // Elmos; 0: from the view.
		float layer_scale = 0.5; // Layer spacing over column spacing.
		float hysteresis = 0.97;
		float ray_length_scale = 4.0; // Ray length over spacing.
		float hit_albedo = 0.25; // Off-screen hits.
		float normal_bias = 0.25; // Over layer spacing.
		bool visibility = true;
		float sky_occlusion = 0.0; // 0..1: how much the probes' sky visibility darkens the ambient light.
		float effects_gain = 1.0; // On-screen hits brighter than effects_threshold are raised by this (1: off).
		float effects_threshold = 0.05;
	};

	static bool is_supported();
	DDGI();
	~DDGI();
	bool is_ready() const { return ready; }

	// End of frame: the finished picture at half size (what rays see next frame).
	void capture(RID p_color, RID p_dest, const Size2i &p_half);
	// After the depth prepass: place, trace and update the probes, then light each half-size pixel
	// into p_output (RGBA16F), which the scene shader adds times albedo.
	void compute(RID p_tlas, RID p_depth, RID p_normal_roughness, RID p_last_picture, bool p_last_valid, RID p_output, const Size2i &p_half,
			const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_last_clip, uint32_t p_frame,
			const Vector3 &p_to_sun, const Color &p_sun, const Settings &p_settings);

private:
	enum Mode {
		MODE_CAPTURE,
		MODE_PLACE,
		MODE_TRACE,
		MODE_UPDATE,
		MODE_APPLY,
		MODE_MAX
	};
	struct PushConstant {
		int32_t size[2];
		uint32_t probes;
		uint32_t pad;
	};
	struct FrameUBO {
		float world_to_last_clip[16];
		float world_to_clip[16];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float proj[4];
		float depth_ab[4];
		float grid[4];
		int32_t counts[4];
		float sun_dir[4];
		float sun_color[4];
		float misc[4];
		float misc2[4];
		float rot0[4];
		float rot1[4];
		float rot2[4];
		float misc3[4];
	};

	DdgiShaderRD shader;
	RID version;
	RID pipelines[MODE_MAX];
	RID ubo;
	RID probes;
	RID rays;
	RID irradiance;
	RID distance;
	int columns = 0;
	int layers = 0;
	int ray_count = 0;
	bool ready = false;

	void _ensure(int p_columns, int p_layers, int p_rays);
	void _free_probes();
	void _dispatch(Mode p_mode, RID p_set0, int p_buffers, const PushConstant &p_push, int p_x, int p_y);
};

} // namespace RendererRD
