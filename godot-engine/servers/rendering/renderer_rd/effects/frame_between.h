/* Frame generation: a frame between every two drawn ones, from AMD's FidelityFX frame interpolation (MIT).
 *
 * The 3D picture is drawn every other frame. The frame it is drawn, the frame halfway from the one before is
 * shown; the next frame, the drawn one is. The 2D is drawn anew both times. Off unless the project says so. */

#pragma once

#include "core/math/projection.h"
#include "core/templates/hash_map.h"
#include "servers/rendering/renderer_rd/shader_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"

namespace RendererRD {

class FrameBetween {
public:
	enum Pass {
		PASS_DILATE,
		PASS_SETUP,
		PASS_DEPTH,
		PASS_MOTION,
		PASS_MOTION_PYRAMID,
		PASS_DISOCCLUSION,
		PASS_BETWEEN,
		PASS_PYRAMID,
		PASS_INPAINT,
		PASS_FLOW_LUMA,
		PASS_FLOW_PYRAMID,
		PASS_FLOW_HISTOGRAM,
		PASS_FLOW_SCENE,
		PASS_FLOW_SEARCH,
		PASS_FLOW_FILTER,
		PASS_FLOW_SCALE,
		PASS_FLOW_FIELD,
		PASS_COUNT
	};

	struct Camera {
		Projection projection;
		Transform3D transform;
		Projection last_projection;
		Transform3D last_transform;
		float z_near = 0.05;
		float z_far = 4000.0;
	};

private:
	static FrameBetween *singleton;
	static bool waiting; // The drawn frame is to be shown next.
	static bool holding; // This frame shows it: nothing 3D moves on.
	static RID shown; // The render target that it goes to.
	static RID screen;

	ShaderRD *shaders[PASS_COUNT] = {};
	RID versions[PASS_COUNT];
	RID pipelines[PASS_COUNT];
	RID constants;
	RID pyramid_constants[2];
	RID counters;
	RID sampler;
	RID no_flow;
	RID flow_constants[7];
	RID flow_pyramid_constants;

	RID saved; // Copied to the screen at the next frame.
	Size2i saved_size;

	void _flow(RD::ComputeListID p_list, Ref<RenderSceneBuffersRD> p_buffers, HashMap<String, RD::Uniform> &r_uniforms, Size2i p_size, bool p_odd);
	void _pass(RD::ComputeListID p_list, Pass p_pass, const HashMap<String, RD::Uniform> &p_uniforms, Vector3i p_groups, const void *p_push = nullptr, uint32_t p_push_size = 0);

public:
	static FrameBetween *get_singleton() { return singleton; }

	// At the start of a frame: whether it shows the 3D picture already drawn.
	static bool begin_frame();
	static bool is_holding() { return holding; }

	// The view on the screen; no other has frames put between.
	static void set_screen(RID p_render_target) { screen = p_render_target; }
	static bool wanted(Ref<RenderSceneBuffersRD> p_buffers);
	// After the 3D picture is done and before the 2D.
	static void drawn(Ref<RenderSceneBuffersRD> p_buffers, const Camera &p_camera);
	// In place of drawing the 3D picture.
	static bool show(RID p_render_target);

	FrameBetween();
	~FrameBetween();
	static void finish();
};

} // namespace RendererRD
