/**************************************************************************/
/*  xegtao.h                                                              */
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

#include "servers/rendering/renderer_rd/shaders/effects/xegtao.glsl.gen.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// XeGTAO (Intel, MIT; see xegtao.glsl for its notice): ground-truth ambient occlusion from the
// depth buffer and normals, in place of SSAO (ASSAO) where AO is not traced. Three compute passes:
// a five-mip view-space depth pyramid, the horizon search at full resolution (with packed depth
// edges), and an edge-aware 3x3 denoise into SSAO's texture, which the scene shader reads.
class XeGTAO {
public:
	struct Settings {
		float radius = 1.0; // World units.
		float falloff_range = 0.615f;
		float sample_distribution_power = 2.0f;
		float thin_occluder_compensation = 0.0f;
		float final_value_power = 2.2f;
		float depth_mip_sampling_offset = 3.30f;
		float fade_from = 1e30f; // View depth where it starts fading out (SSAO's fadeout).
		float fade_to = 2e30f;
		int slices = 2; // Intel's presets (slices x steps): low 1x2, medium 2x2, high 3x3, ultra 9x3.
		int steps = 2;
		// R-0434: the visibility-bitmask variant (thin occluders of this thickness, in world units).
		bool bitmask = false;
		float thickness = 1.0;
		// R-0412/R-0439 item 11: the depth-aware blur's half-width in pixels (0: none; O3DE Atom's SSAO blur).
		int blur = 0;
	};

	XeGTAO();
	~XeGTAO();

	bool is_ready() const { return ready; }

	// p_depth_mips: R32F, full size, 5 mips. p_working_ao, p_working_edges: R8, full size.
	// p_output: SSAO's R8 texture. p_noise_index: 0 without TAA (a still pattern).
	// p_output_specular (R-0434): an RG8 texture for AO and the bent normals' specular occlusion (p_working_ao
	// then RG8 too); invalid: none.
	void process(RID p_depth_texture, RID p_normal_roughness, const RID *p_depth_mip_slices, RID p_depth_mips, RID p_working_ao, RID p_working_edges, RID p_output, const Projection &p_projection, float p_z_far, const Settings &p_settings, uint32_t p_noise_index, RID p_output_specular = RID(), RID p_working_blur = RID());

private:
	struct PushConstant {
		float proj[4];
		float depth_ab[4];
		float size[2];
		float pixel_size[2];
		float effect_radius;
		float falloff_range;
		float sample_distribution_power;
		float thin_occluder_compensation;
		float final_value_power;
		float depth_mip_sampling_offset;
		float slice_count;
		float steps_per_slice;
		float denoise_blur_beta;
		float fade_from;
		float fade_to;
		float pad;
		float extra[4]; // flags (1: bitmask), thickness, blur half-width, blur direction.
	};
	static_assert(sizeof(PushConstant) == 112);

	XegtaoShaderRD shader;
	RID shader_version;
	RID prefilter_pipeline;
	RID main_pipeline;
	RID denoise_pipeline;
	RID main_so_pipeline;
	RID denoise_so_pipeline;
	RID blur_pipeline;
	RID blur_so_pipeline;
	RID point_sampler;
	bool ready = false;
};

} // namespace RendererRD
