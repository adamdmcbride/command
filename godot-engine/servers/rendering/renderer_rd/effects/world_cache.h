/**************************************************************************/
/*  world_cache.h                                                         */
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
#include "servers/rendering/renderer_rd/shaders/effects/world_cache.glsl.gen.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// World-space radiance cache on a hash grid (Command Engine RT-GI prototype; after AMD Capsaicin GI-1.x
// and Bevy Solari's world cache, MIT, ideas only): one-bounce-and-more diffuse light from rays traced
// per cache cell against the sun shadow's TLAS. Forward+ with ray queries only. See
// shaders/effects/world_cache.glsl.
class WorldCache {
public:
	struct Settings {
		float intensity = 1.0;
		int rays = 4; // Per live cell per frame.
		float cell_pixels = 8.0; // Half-size pixels a cell spans.
		float smallest_cell = 1.0; // Elmos.
		float ray_length = 512.0;
		float max_samples = 64.0;
		int life_frames = 30;
	};

	static bool is_supported();
	WorldCache();
	~WorldCache();
	bool is_ready() const { return ready; }

	// End of frame: the finished picture at half size (the light rays see next frame).
	void capture(RID p_color, RID p_dest, const Size2i &p_half);
	// After the depth prepass: update the cells, query them per pixel and blur into p_output (RGBA16F,
	// half size), which the scene shader adds times albedo.
	void compute(RID p_tlas, RID p_depth, RID p_normal_roughness, RID p_last_picture, bool p_last_valid, RID p_query, RID p_output, const Size2i &p_half,
			const Projection &p_projection, const Transform3D &p_camera, const Projection &p_world_to_last_clip, uint32_t p_frame, const Settings &p_settings);
	uint32_t get_capacity() const { return capacity; }

private:
	enum Mode {
		MODE_CAPTURE,
		MODE_UPDATE,
		MODE_QUERY,
		MODE_RESOLVE,
		MODE_MAX
	};
	struct PushConstant {
		int32_t size[2];
		uint32_t capacity;
		uint32_t last_valid;
	};
	struct FrameUBO {
		float world_to_last_clip[16];
		float world_to_clip[16];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float proj[4];
		float depth_ab[4];
		float cell[4];
		float misc[4];
	};

	WorldCacheShaderRD shader;
	RID version;
	RID pipelines[MODE_MAX];
	RID ubo;
	RID keys;
	RID radiance;
	RID cells;
	RID life;
	uint32_t capacity = 1u << 18;
	bool ready = false;

	void _dispatch(Mode p_mode, RID p_set0, bool p_buffers, const PushConstant &p_push, int p_x, int p_y);
};

} // namespace RendererRD
