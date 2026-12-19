/**************************************************************************/
/*  rt_sky_occlusion.h                                                    */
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

#include "servers/rendering/renderer_rd/shaders/effects/rt_sky_occlusion.glsl.gen.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Traced sky occlusion (R-0478 #5): how much of the sky's (ambient) light reaches each pixel, by rays against a TLAS.
// The shader says what it takes and gives. Needs hardware ray queries; elsewhere the caller leaves the sky unhidden.
class RTSkyOcclusion {
public:
	struct Settings {
		int rays = 2; // A half-size pixel.
		int frames = 16; // The most frames kept; 1 keeps none.
		float distance = 4000.0; // The rays' length, world units.
		float ground_light = 0.5; // The light a ray brings that meets something below the horizon.
		float floor_light = 0.0; // The least that reaches any pixel.
	};
	struct Camera {
		Projection projection;
		Transform3D transform;
	};

	RTSkyOcclusion();
	~RTSkyOcclusion();
	bool is_ready() const { return ready; }
	// p_traced: RG16F, half size. p_history[2]: RGBA16F, half size: [0] the last frame's, [1] this one's to write.
	// p_output: R8, the depth buffer's size.
	void process(RID p_tlas, RID p_depth, RID p_traced, const RID p_history[2], RID p_output, const Camera &p_camera, const Camera &p_last, bool p_history_valid, const Settings &p_settings, uint32_t p_frame);

private:
	struct PushConstant {
		float proj[4];
		float prev_proj[4];
		float rows[3][4];
		float shape[4];
		int32_t size_rays[4];
	};
	static_assert(sizeof(PushConstant) == 128 - 16);

	enum {
		MODE_TRACE,
		MODE_ACCUMULATE,
		MODE_FILTER,
		MODE_TRACE_QUERY, // (Metal's intersection_query, as rendering/raytracing/opaque_intersector = false asks)
		MODE_MAX,
	};
	RtSkyOcclusionShaderRD shader;
	RID version;
	RID pipelines[MODE_MAX];
	bool ready = false;
};

} // namespace RendererRD
