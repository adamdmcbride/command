#include "frame_between.h"

#include "core/config/project_settings.h"
#include "core/os/os.h"
#include "servers/rendering/renderer_rd/effects/copy_effects.h"
#include "servers/rendering/renderer_rd/framebuffer_cache_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server_globals.h"

#include "servers/rendering/renderer_rd/shaders/effects/between/between.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_depth.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_dilate.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_disocclusion.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_field.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_filter.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_histogram.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_luma.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_pyramid.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_scale.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_scene.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_flow_search.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_inpaint.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_motion.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_motion_pyramid.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_pyramid.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/between/between_setup.glsl.gen.h"

namespace RendererRD {

#define SCOPE SNAME("frame_between")

FrameBetween *FrameBetween::singleton = nullptr;
bool FrameBetween::waiting = false;
bool FrameBetween::holding = false;
RID FrameBetween::shown;
RID FrameBetween::screen;

static constexpr uint32_t FLOW_LEVELS = 7;

static StringName _level(const char *p_what, int p_side, int p_level) {
	return vformat("%s_%d_%d", p_what, p_side, p_level);
}

struct Binding {
	int binding;
	const char *name;
};

// What each of AMD's passes reads and writes, by its own names.
static const Vector<Binding> &_bindings(FrameBetween::Pass p_pass) {
	static const Vector<Binding> bindings[FrameBetween::PASS_COUNT] = {
		// DILATE
		{ { 5, "cbFI_t" }, { 1, "r_input_depth" }, { 0, "r_input_motion_vectors" }, { 3, "rw_dilated_motion_vectors" }, { 4, "rw_dilated_depth" }, { 2, "rw_reconstructed_depth_previous_frame" } },
		// SETUP
		{ { 7, "cbFI_t" }, { 0, "r_optical_flow_scd" }, { 5, "rw_disocclusion_mask" }, { 1, "rw_game_motion_vector_field_x" }, { 2, "rw_game_motion_vector_field_y" }, { 3, "rw_optical_flow_motion_vector_field_x" }, { 4, "rw_optical_flow_motion_vector_field_y" }, { 6, "FrameInterpolationRWCounters_t" } },
		// DEPTH
		{ { 5, "cbFI_t" }, { 20, "s_LinearClamp" }, { 0, "r_dilated_motion_vectors" }, { 1, "r_dilated_depth" }, { 3, "r_input_distortion_field" }, { 4, "rw_reconstructed_depth_interpolated_frame" } },
		// MOTION
		{ { 7, "cbFI_t" }, { 20, "s_LinearClamp" }, { 2, "r_previous_interpolation_source" }, { 3, "r_current_interpolation_source" }, { 0, "r_dilated_motion_vectors" }, { 1, "r_dilated_depth" }, { 4, "r_input_distortion_field" }, { 5, "rw_game_motion_vector_field_x" }, { 6, "rw_game_motion_vector_field_y" } },
		// MOTION_PYRAMID
		{ { 16, "cbFI_t" }, { 17, "cbInpaintingPyramid_t" }, { 0, "r_game_motion_vector_field_x" }, { 1, "r_game_motion_vector_field_y" }, { 2, "FrameInterpolationRWCounters_t" }, { 3, "rw_inpainting_pyramid0" }, { 4, "rw_inpainting_pyramid1" }, { 5, "rw_inpainting_pyramid2" }, { 6, "rw_inpainting_pyramid3" }, { 7, "rw_inpainting_pyramid4" }, { 8, "rw_inpainting_pyramid5" }, { 9, "rw_inpainting_pyramid6" }, { 10, "rw_inpainting_pyramid7" }, { 11, "rw_inpainting_pyramid8" }, { 12, "rw_inpainting_pyramid9" }, { 13, "rw_inpainting_pyramid10" }, { 14, "rw_inpainting_pyramid11" }, { 15, "rw_inpainting_pyramid12" } },
		// DISOCCLUSION
		{ { 8, "cbFI_t" }, { 20, "s_LinearClamp" }, { 3, "r_dilated_depth" }, { 2, "r_reconstructed_depth_previous_frame" }, { 4, "r_reconstructed_depth_interpolated_frame" }, { 0, "r_game_motion_vector_field_x" }, { 1, "r_game_motion_vector_field_y" }, { 5, "r_inpainting_pyramid" }, { 6, "r_input_distortion_field" }, { 7, "rw_disocclusion_mask" } },
		// BETWEEN
		{ { 10, "cbFI_t" }, { 20, "s_LinearClamp" }, { 4, "r_previous_interpolation_source" }, { 5, "r_current_interpolation_source" }, { 6, "r_disocclusion_mask" }, { 0, "r_game_motion_vector_field_x" }, { 1, "r_game_motion_vector_field_y" }, { 2, "r_optical_flow_motion_vector_field_x" }, { 3, "r_optical_flow_motion_vector_field_y" }, { 7, "r_inpainting_pyramid" }, { 8, "FrameInterpolationCounters_t" }, { 9, "rw_output" } },
		// PYRAMID
		{ { 15, "cbFI_t" }, { 16, "cbInpaintingPyramid_t" }, { 0, "r_output" }, { 1, "FrameInterpolationRWCounters_t" }, { 2, "rw_inpainting_pyramid0" }, { 3, "rw_inpainting_pyramid1" }, { 4, "rw_inpainting_pyramid2" }, { 5, "rw_inpainting_pyramid3" }, { 6, "rw_inpainting_pyramid4" }, { 7, "rw_inpainting_pyramid5" }, { 8, "rw_inpainting_pyramid6" }, { 9, "rw_inpainting_pyramid7" }, { 10, "rw_inpainting_pyramid8" }, { 11, "rw_inpainting_pyramid9" }, { 12, "rw_inpainting_pyramid10" }, { 13, "rw_inpainting_pyramid11" }, { 14, "rw_inpainting_pyramid12" } },
		// INPAINT
		{ { 8, "cbFI_t" }, { 3, "r_current_interpolation_source" }, { 0, "r_optical_flow_scd" }, { 1, "r_inpainting_pyramid" }, { 2, "r_present_backbuffer" }, { 7, "rw_output" } },
		// FLOW_LUMA
		{ { 2, "cbOF_t" }, { 0, "r_input_color" }, { 1, "rw_optical_flow_input" } },
		// FLOW_PYRAMID
		{ { 7, "cbOF_t" }, { 8, "cbOF_SPD_t" }, { 0, "rw_optical_flow_input" }, { 1, "rw_optical_flow_input_level_1" }, { 2, "rw_optical_flow_input_level_2" }, { 3, "rw_optical_flow_input_level_3" }, { 4, "rw_optical_flow_input_level_4" }, { 5, "rw_optical_flow_input_level_5" }, { 6, "rw_optical_flow_input_level_6" } },
		// FLOW_HISTOGRAM
		{ { 2, "cbOF_t" }, { 0, "r_optical_flow_input" }, { 1, "rw_optical_flow_scd_histogram" } },
		// FLOW_SCENE
		{ { 4, "cbOF_t" }, { 0, "rw_optical_flow_scd_histogram" }, { 1, "rw_optical_flow_scd_previous_histogram" }, { 2, "rw_optical_flow_scd_temp" }, { 3, "rw_optical_flow_scd_output" } },
		// FLOW_SEARCH
		{ { 4, "cbOF_t" }, { 0, "r_optical_flow_input" }, { 1, "r_optical_flow_previous_input" }, { 2, "rw_optical_flow" }, { 3, "rw_optical_flow_scd_output" } },
		// FLOW_FILTER
		{ { 2, "cbOF_t" }, { 0, "r_optical_flow_previous" }, { 1, "rw_optical_flow" } },
		// FLOW_SCALE
		{ { 5, "cbOF_t" }, { 0, "r_optical_flow_input" }, { 1, "r_optical_flow_previous_input" }, { 2, "r_optical_flow" }, { 3, "rw_optical_flow_next_level" }, { 4, "rw_optical_flow_scd_output" } },
		// FLOW_FIELD
		{ { 8, "cbFI_t" }, { 20, "s_LinearClamp" }, { 3, "r_previous_interpolation_source" }, { 4, "r_current_interpolation_source" }, { 0, "r_optical_flow" }, { 1, "r_optical_flow_confidence" }, { 6, "rw_optical_flow_motion_vector_field_x" }, { 7, "rw_optical_flow_motion_vector_field_y" } },
	};
	return bindings[p_pass];
}

struct Constants { // As cbFI_t.
	int32_t render_size[2];
	int32_t display_size[2];
	float display_size_rcp[2];
	float z_near;
	float z_far;
	int32_t target_size[2];
	int32_t mode;
	int32_t reset;
	float device_to_view[4];
	float delta;
	int32_t hudless;
	int32_t distortion_size[2];
	float flow_scale[2];
	int32_t flow_block;
	uint32_t flags;
	int32_t max_render_size[2];
	int32_t flow_half;
	int32_t instances;
	int32_t rect_base[2];
	int32_t rect_size[2];
	float debug[3];
	uint32_t transfer;
	float luminance[2];
	float tan_half_fov;
	int32_t pad;
	float jitter[2];
	float motion_scale[2];
};
static_assert(sizeof(Constants) == 176);

bool FrameBetween::wanted(Ref<RenderSceneBuffersRD> p_buffers) {
	static const bool forced = OS::get_singleton()->get_environment("GODOT_FRAME_BETWEEN") == "1";
	return (forced || GLOBAL_GET_CACHED(bool, "rendering/frame_between/enabled")) && p_buffers->get_view_count() == 1 && screen.is_valid() && p_buffers->get_render_target() == screen;
}

bool FrameBetween::begin_frame() {
	holding = waiting;
	waiting = false;
	return holding;
}

FrameBetween::FrameBetween() {
	RD *rd = RD::get_singleton();
	shaders[PASS_DILATE] = memnew(BetweenDilateShaderRD);
	shaders[PASS_SETUP] = memnew(BetweenSetupShaderRD);
	shaders[PASS_DEPTH] = memnew(BetweenDepthShaderRD);
	shaders[PASS_MOTION] = memnew(BetweenMotionShaderRD);
	shaders[PASS_MOTION_PYRAMID] = memnew(BetweenMotionPyramidShaderRD);
	shaders[PASS_DISOCCLUSION] = memnew(BetweenDisocclusionShaderRD);
	shaders[PASS_BETWEEN] = memnew(BetweenShaderRD);
	shaders[PASS_PYRAMID] = memnew(BetweenPyramidShaderRD);
	shaders[PASS_INPAINT] = memnew(BetweenInpaintShaderRD);
	shaders[PASS_FLOW_LUMA] = memnew(BetweenFlowLumaShaderRD);
	shaders[PASS_FLOW_PYRAMID] = memnew(BetweenFlowPyramidShaderRD);
	shaders[PASS_FLOW_HISTOGRAM] = memnew(BetweenFlowHistogramShaderRD);
	shaders[PASS_FLOW_SCENE] = memnew(BetweenFlowSceneShaderRD);
	shaders[PASS_FLOW_SEARCH] = memnew(BetweenFlowSearchShaderRD);
	shaders[PASS_FLOW_FILTER] = memnew(BetweenFlowFilterShaderRD);
	shaders[PASS_FLOW_SCALE] = memnew(BetweenFlowScaleShaderRD);
	shaders[PASS_FLOW_FIELD] = memnew(BetweenFlowFieldShaderRD);
	Vector<String> modes;
	modes.push_back("");
	for (int i = 0; i < PASS_COUNT; i++) {
		shaders[i]->initialize(modes);
		versions[i] = shaders[i]->version_create();
		pipelines[i] = rd->compute_pipeline_create(shaders[i]->version_get_shader(versions[i], 0));
	}
	constants = rd->uniform_buffer_create(sizeof(Constants));
	for (int i = 0; i < 2; i++) {
		pyramid_constants[i] = rd->uniform_buffer_create(sizeof(uint32_t) * 4);
	}
	for (RID &one : flow_constants) {
		one = rd->uniform_buffer_create(sizeof(uint32_t) * 8);
	}
	flow_pyramid_constants = rd->uniform_buffer_create(sizeof(uint32_t) * 8);
	const uint32_t zeros[4] = {};
	counters = rd->storage_buffer_create(sizeof(zeros), Span<uint8_t>(reinterpret_cast<const uint8_t *>(zeros), sizeof(zeros)));
	RD::SamplerState linear;
	linear.mag_filter = RD::SAMPLER_FILTER_LINEAR;
	linear.min_filter = RD::SAMPLER_FILTER_LINEAR;
	sampler = rd->sampler_create(linear);
	RD::TextureFormat format;
	format.format = RD::DATA_FORMAT_R32_UINT;
	format.width = 4;
	format.height = 4;
	format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
	no_flow = rd->texture_create(format, RD::TextureView());
	rd->texture_clear(no_flow, Color(0, 0, 0, 0), 0, 1, 0, 1);
}

FrameBetween::~FrameBetween() {
	RD *rd = RD::get_singleton();
	for (int i = 0; i < PASS_COUNT; i++) {
		shaders[i]->version_free(versions[i]);
		memdelete(shaders[i]);
	}
	rd->free_rid(constants);
	rd->free_rid(pyramid_constants[0]);
	rd->free_rid(pyramid_constants[1]);
	for (const RID &one : flow_constants) {
		rd->free_rid(one);
	}
	rd->free_rid(flow_pyramid_constants);
	rd->free_rid(counters);
	rd->free_rid(sampler);
	rd->free_rid(no_flow);
}

void FrameBetween::finish() {
	if (singleton) {
		memdelete(singleton);
		singleton = nullptr;
	}
}

void FrameBetween::_pass(RD::ComputeListID p_list, Pass p_pass, const HashMap<String, RD::Uniform> &p_uniforms, Vector3i p_groups, const void *p_push, uint32_t p_push_size) {
	RD *rd = RD::get_singleton();
	RID shader = shaders[p_pass]->version_get_shader(versions[p_pass], 0);
	LocalVector<RD::Uniform> uniforms;
	for (const Binding &binding : _bindings(p_pass)) {
		const RD::Uniform *uniform = p_uniforms.getptr(binding.name);
		ERR_FAIL_NULL_MSG(uniform, vformat("Frame between: nothing for %s.", binding.name));
		RD::Uniform placed = *uniform;
		placed.binding = binding.binding;
		uniforms.push_back(placed);
	}
	rd->compute_list_bind_compute_pipeline(p_list, pipelines[p_pass]);
	rd->compute_list_bind_uniform_set(p_list, UniformSetCacheRD::get_singleton()->get_cache_vec(shader, 0, uniforms), 0);
	if (p_push) {
		rd->compute_list_set_push_constant(p_list, p_push, p_push_size);
	}
	rd->compute_list_dispatch(p_list, p_groups.x, p_groups.y, p_groups.z);
	rd->compute_list_add_barrier(p_list);
}

// Where the picture itself went, for what has no motion of its own: shadows, smoke, reflections.
void FrameBetween::_flow(RD::ComputeListID p_list, Ref<RenderSceneBuffersRD> p_buffers, HashMap<String, RD::Uniform> &r_uniforms, Size2i p_size, bool p_odd) {
	auto give = [&](const char *p_name, RD::UniformType p_type, RID p_rid) {
		r_uniforms[p_name] = RD::Uniform(p_type, 0, p_rid);
	};
	auto own = [&](const StringName &p_name) { return p_buffers->get_texture(SCOPE, p_name); };
	give("r_input_color", RD::UNIFORM_TYPE_TEXTURE, own(p_odd ? SNAME("frame_1") : SNAME("frame_0")));
	give("cbOF_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, flow_constants[0]);
	give("cbOF_SPD_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, flow_pyramid_constants);
	for (int i = 0; i < FLOW_LEVELS; i++) {
		const String name = i ? "rw_optical_flow_input_level_" + itos(i) : String("rw_optical_flow_input");
		r_uniforms[name] = RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 0, own(_level("luma", p_odd, i)));
	}
	give("r_optical_flow_input", RD::UNIFORM_TYPE_TEXTURE, own(_level("luma", p_odd, 0)));
	give("rw_optical_flow_scd_histogram", RD::UNIFORM_TYPE_IMAGE, own(SNAME("scene_histogram")));
	give("rw_optical_flow_scd_previous_histogram", RD::UNIFORM_TYPE_IMAGE, own(SNAME("scene_histogram_before")));
	give("rw_optical_flow_scd_temp", RD::UNIFORM_TYPE_IMAGE, own(SNAME("scene_temp")));
	give("rw_optical_flow_scd_output", RD::UNIFORM_TYPE_IMAGE, own(SNAME("scene_changed")));

	_pass(p_list, PASS_FLOW_LUMA, r_uniforms, Vector3i(((p_size.x + 1) / 2 + 15) / 16, ((p_size.y + 1) / 2 + 15) / 16, 1));
	_pass(p_list, PASS_FLOW_PYRAMID, r_uniforms, Vector3i((p_size.x - 1) / 64 + 1, (p_size.y - 1) / 64 + 1, 1));
	_pass(p_list, PASS_FLOW_HISTOGRAM, r_uniforms, Vector3i((p_size.x / 4 / 3 + 31) / 32, 16, 9));
	_pass(p_list, PASS_FLOW_SCENE, r_uniforms, Vector3i(9, 3, 1));

	// From the smallest picture up: look for where each block went, take out what is unlike its neighbors, start the next there.
	for (int level = FLOW_LEVELS - 1; level >= 0; level--) {
		const bool side = level & 1;
		const Size2i size(MAX(1, p_size.x >> level), MAX(1, p_size.y >> level));
		give("cbOF_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, flow_constants[level]);
		give("r_optical_flow_input", RD::UNIFORM_TYPE_TEXTURE, own(_level("luma", p_odd, level)));
		give("r_optical_flow_previous_input", RD::UNIFORM_TYPE_TEXTURE, own(_level("luma", !p_odd, level)));
		const RID found = own(_level("flow", side, level));
		const RID kept = level ? own(_level("flow", !side, level)) : own(SNAME("flow"));
		give("rw_optical_flow", RD::UNIFORM_TYPE_IMAGE, found);
		_pass(p_list, PASS_FLOW_SEARCH, r_uniforms, Vector3i(((size.x + 3) / 4 * 16 + 63) / 64, (size.y + 15) / 16, 1));
		give("r_optical_flow_previous", RD::UNIFORM_TYPE_TEXTURE, found);
		give("rw_optical_flow", RD::UNIFORM_TYPE_IMAGE, kept);
		const Size2i blocks = p_buffers->get_texture_slice_size(SCOPE, _level("flow", side, level), 0);
		_pass(p_list, PASS_FLOW_FILTER, r_uniforms, Vector3i((blocks.x + 15) / 16, (blocks.y + 3) / 4, 1));
		if (level) {
			give("r_optical_flow", RD::UNIFORM_TYPE_TEXTURE, kept);
			give("rw_optical_flow_next_level", RD::UNIFORM_TYPE_IMAGE, own(_level("flow", !side, level - 1)));
			const Size2i next = p_buffers->get_texture_slice_size(SCOPE, _level("flow", side, level - 1), 0);
			_pass(p_list, PASS_FLOW_SCALE, r_uniforms, Vector3i((next.x + 3) / 4, (next.y + 3) / 4, 1));
		}
	}
}

void FrameBetween::drawn(Ref<RenderSceneBuffersRD> p_buffers, const Camera &p_camera) {
	if (!wanted(p_buffers) || !p_buffers->has_velocity_buffer(false)) {
		return;
	}
	TextureStorage *textures = TextureStorage::get_singleton();
	RID target = p_buffers->get_render_target();
	if (!singleton) {
		singleton = memnew(FrameBetween);
	}
	FrameBetween &self = *singleton;
	RD *rd = RD::get_singleton();

	const Size2i size = p_buffers->get_internal_size();
	const Size2i display = p_buffers->get_target_size();
	if (display.x < 64 || display.y < 64) {
		return;
	}

	const uint32_t both = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
	const uint32_t atomic = both | RD::TEXTURE_USAGE_STORAGE_ATOMIC_BIT;
	const bool first = !p_buffers->has_texture(SCOPE, SNAME("out"));
	if (first) {
		const RD::DataFormat rgba = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
		p_buffers->create_texture(SCOPE, SNAME("out"), rgba, both, RD::TEXTURE_SAMPLES_1, display);
		p_buffers->create_texture(SCOPE, SNAME("frame_0"), rgba, both | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT, RD::TEXTURE_SAMPLES_1, display);
		p_buffers->create_texture(SCOPE, SNAME("frame_1"), rgba, both | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT, RD::TEXTURE_SAMPLES_1, display);
		const Size2i half = Size2i(MAX(1, display.x / 2), MAX(1, display.y / 2));
		const uint32_t mips = MIN(13, int(Math::floor(Math::log2(float(MAX(half.x, half.y))))) + 1);
		p_buffers->create_texture(SCOPE, SNAME("pyramid"), rgba, both, RD::TEXTURE_SAMPLES_1, half, 1, mips);
		for (const StringName &name : { SNAME("prev_depth"), SNAME("depth"), SNAME("motion_x"), SNAME("motion_y"), SNAME("flow_x"), SNAME("flow_y") }) {
			p_buffers->create_texture(SCOPE, name, RD::DATA_FORMAT_R32_UINT, atomic, RD::TEXTURE_SAMPLES_1, size);
		}
		p_buffers->create_texture(SCOPE, SNAME("dilated_motion"), RD::DATA_FORMAT_R16G16_SFLOAT, both, RD::TEXTURE_SAMPLES_1, size);
		p_buffers->create_texture(SCOPE, SNAME("dilated_depth"), RD::DATA_FORMAT_R32_SFLOAT, both, RD::TEXTURE_SAMPLES_1, size);
		p_buffers->create_texture(SCOPE, SNAME("mask"), RD::DATA_FORMAT_R8G8_UNORM, both, RD::TEXTURE_SAMPLES_1, size);
		Size2i blocks = (display + Size2i(7, 7)) / 8;
		p_buffers->create_texture(SCOPE, SNAME("flow"), RD::DATA_FORMAT_R16G16_SINT, both, RD::TEXTURE_SAMPLES_1, blocks);
		for (int i = 0; i < FLOW_LEVELS; i++) {
			const Size2i luma(MAX(1, display.x >> i), MAX(1, display.y >> i));
			for (int k = 0; k < 2; k++) {
				p_buffers->create_texture(SCOPE, _level("luma", k, i), RD::DATA_FORMAT_R8_UINT, both, RD::TEXTURE_SAMPLES_1, luma);
				p_buffers->create_texture(SCOPE, _level("flow", k, i), RD::DATA_FORMAT_R16G16_SINT, both, RD::TEXTURE_SAMPLES_1, blocks);
			}
			blocks = (blocks + Size2i(1, 1)) / 2;
		}
		p_buffers->create_texture(SCOPE, SNAME("scene_histogram"), RD::DATA_FORMAT_R32_UINT, atomic, RD::TEXTURE_SAMPLES_1, Size2i(256 * 9, 1));
		p_buffers->create_texture(SCOPE, SNAME("scene_histogram_before"), RD::DATA_FORMAT_R32_SFLOAT, both, RD::TEXTURE_SAMPLES_1, Size2i(256 * 9, 1));
		p_buffers->create_texture(SCOPE, SNAME("scene_temp"), RD::DATA_FORMAT_R32_UINT, atomic, RD::TEXTURE_SAMPLES_1, Size2i(3, 1));
		p_buffers->create_texture(SCOPE, SNAME("scene_changed"), RD::DATA_FORMAT_R32_UINT, atomic, RD::TEXTURE_SAMPLES_1, Size2i(3, 1));
		for (const StringName &name : { SNAME("scene_histogram"), SNAME("scene_histogram_before"), SNAME("scene_temp"), SNAME("scene_changed") }) {
			rd->texture_clear(p_buffers->get_texture(SCOPE, name), Color(0, 0, 0, 0), 0, 1, 0, 1);
		}
		for (int i = 0; i < FLOW_LEVELS; i++) {
			for (int k = 0; k < 2; k++) {
				rd->texture_clear(p_buffers->get_texture(SCOPE, _level("luma", k, i)), Color(0, 0, 0, 0), 0, 1, 0, 1);
			}
		}
	}

	static uint64_t count = 0;
	count++;
	RID now = p_buffers->get_texture(SCOPE, count % 2 ? SNAME("frame_1") : SNAME("frame_0"));
	RID before = p_buffers->get_texture(SCOPE, count % 2 ? SNAME("frame_0") : SNAME("frame_1"));

	// A jump of the camera has nothing halfway.
	const Transform3D &cam = p_camera.transform;
	const Transform3D &last = p_camera.last_transform;
	const bool jumped = cam.basis.get_column(2).normalized().dot(last.basis.get_column(2).normalized()) < 0.7;
	static uint32_t frames_seen = 0;
	const bool reset = first || jumped || shown != target;
	frames_seen = reset ? 0 : frames_seen + 1;
	for (uint32_t i = 0; i < FLOW_LEVELS; i++) {
		const uint32_t values[8] = { uint32_t(display.x), uint32_t(display.y), i, FLOW_LEVELS, frames_seen, 0, 0, 0 };
		rd->buffer_update(singleton->flow_constants[i], 0, sizeof(values), values);
	}
	shown = target;

	RENDER_TIMESTAMP("Frame Between");
	rd->draw_command_begin_label("Frame Between");
	CopyEffects::get_singleton()->copy_to_fb_rect(textures->render_target_get_rd_texture(target), FramebufferCacheRD::get_singleton()->get_cache(now), Rect2i(Point2i(), display));

	Constants c = {};
	c.render_size[0] = c.max_render_size[0] = size.x;
	c.render_size[1] = c.max_render_size[1] = size.y;
	c.display_size[0] = c.target_size[0] = c.rect_size[0] = display.x;
	c.display_size[1] = c.target_size[1] = c.rect_size[1] = display.y;
	c.display_size_rcp[0] = 1.0 / display.x;
	c.display_size_rcp[1] = 1.0 / display.y;
	c.z_near = p_camera.z_near;
	c.z_far = p_camera.z_far;
	c.reset = reset;
	const float q = c.z_near / (c.z_far - c.z_near);
	c.device_to_view[0] = -q;
	c.device_to_view[1] = q * c.z_far;
	const Vector2 half_extents = p_camera.projection.get_viewport_half_extents() / c.z_near;
	c.device_to_view[2] = half_extents.x;
	c.device_to_view[3] = half_extents.y;
	c.tan_half_fov = half_extents.x;
	c.delta = 16.0;
	c.distortion_size[0] = c.distortion_size[1] = 1;
	c.flow_scale[0] = 1.0 / display.x;
	c.flow_scale[1] = 1.0 / display.y;
	c.flow_block = 8;
	c.luminance[1] = 1.0;
	c.motion_scale[0] = c.motion_scale[1] = 1.0;
	rd->buffer_update(self.constants, 0, sizeof(c), &c);

	Vector3i groups[2];
	const Size2i sizes[2] = { size, display };
	for (int i = 0; i < 2; i++) {
		groups[i] = Vector3i((sizes[i].x - 1) / 64 + 1, (sizes[i].y - 1) / 64 + 1, 1);
		const uint32_t mips = MIN(12, int(Math::floor(Math::log2(float(MAX(sizes[i].x, sizes[i].y))))));
		const uint32_t values[4] = { mips, uint32_t(groups[i].x * groups[i].y), 0, 0 };
		rd->buffer_update(self.pyramid_constants[i], 0, sizeof(values), values);
	}
	const uint32_t flow_pyramid[8] = { 4, uint32_t(groups[1].x * groups[1].y), 0, 0, uint32_t(groups[1].x * groups[1].y) };
	rd->buffer_update(self.flow_pyramid_constants, 0, sizeof(flow_pyramid), flow_pyramid);
	rd->texture_clear(p_buffers->get_texture(SCOPE, SNAME("prev_depth")), Color(0, 0, 0, 0), 0, 1, 0, 1);
	rd->texture_clear(p_buffers->get_texture(SCOPE, SNAME("depth")), Color(0, 0, 0, 0), 0, 1, 0, 1);

	HashMap<String, RD::Uniform> uniforms;
	auto give = [&](const char *p_name, RD::UniformType p_type, RID p_rid) {
		uniforms[p_name] = RD::Uniform(p_type, 0, p_rid);
	};
	auto texture = [&](const char *p_read, const char *p_write, RID p_rid) {
		give(p_read, RD::UNIFORM_TYPE_TEXTURE, p_rid);
		if (p_write) {
			give(p_write, RD::UNIFORM_TYPE_IMAGE, p_rid);
		}
	};
	auto own = [&](const char *p_name) { return p_buffers->get_texture(SCOPE, StringName(p_name)); };
	give("cbFI_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, self.constants);
	give("s_LinearClamp", RD::UNIFORM_TYPE_SAMPLER, self.sampler);
	give("FrameInterpolationRWCounters_t", RD::UNIFORM_TYPE_STORAGE_BUFFER, self.counters);
	give("FrameInterpolationCounters_t", RD::UNIFORM_TYPE_STORAGE_BUFFER, self.counters);
	texture("r_input_depth", nullptr, p_buffers->get_depth_texture());
	texture("r_input_motion_vectors", nullptr, p_buffers->get_velocity_buffer(false));
	texture("r_previous_interpolation_source", nullptr, before);
	texture("r_current_interpolation_source", nullptr, now);
	texture("r_present_backbuffer", nullptr, now);
	texture("r_output", "rw_output", own("out"));
	texture("r_dilated_motion_vectors", "rw_dilated_motion_vectors", own("dilated_motion"));
	texture("r_dilated_depth", "rw_dilated_depth", own("dilated_depth"));
	texture("r_reconstructed_depth_previous_frame", "rw_reconstructed_depth_previous_frame", own("prev_depth"));
	texture("r_reconstructed_depth_interpolated_frame", "rw_reconstructed_depth_interpolated_frame", own("depth"));
	texture("r_game_motion_vector_field_x", "rw_game_motion_vector_field_x", own("motion_x"));
	texture("r_game_motion_vector_field_y", "rw_game_motion_vector_field_y", own("motion_y"));
	texture("r_optical_flow_motion_vector_field_x", "rw_optical_flow_motion_vector_field_x", own("flow_x"));
	texture("r_optical_flow_motion_vector_field_y", "rw_optical_flow_motion_vector_field_y", own("flow_y"));
	texture("r_disocclusion_mask", "rw_disocclusion_mask", own("mask"));
	texture("r_inpainting_pyramid", nullptr, own("pyramid"));
	texture("r_input_distortion_field", nullptr, textures->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_BLACK));
	texture("r_optical_flow_scd", nullptr, own("scene_changed"));
	texture("r_optical_flow_confidence", nullptr, self.no_flow);
	const int mips = p_buffers->get_texture_format(SCOPE, SNAME("pyramid")).mipmaps;
	for (int i = 0; i < 13; i++) {
		const String name = "rw_inpainting_pyramid" + itos(i);
		uniforms[name] = RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 0, p_buffers->get_texture_slice(SCOPE, SNAME("pyramid"), 0, MIN(i, mips - 1)));
	}

	const Vector3i render_groups((size.x + 7) / 8, (size.y + 7) / 8, 1);
	const Vector3i display_groups((display.x + 7) / 8, (display.y + 7) / 8, 1);

	// Where something has no motion of its own (the sky, at least), the camera's.
	Projection correction;
	correction.set_depth_correction(true, true, false);
	float reprojection[16];
	MaterialStorage::store_camera((correction * p_camera.last_projection) * last.affine_inverse() * cam * (correction * p_camera.projection).inverse(), reprojection);

	RD::ComputeListID list = rd->compute_list_begin();
	self._pass(list, PASS_DILATE, uniforms, render_groups, reprojection, sizeof(reprojection));
	self._flow(list, p_buffers, uniforms, display, count % 2);
	self._pass(list, PASS_SETUP, uniforms, render_groups);
	if (!reset) {
		self._pass(list, PASS_DEPTH, uniforms, render_groups);
		self._pass(list, PASS_MOTION, uniforms, render_groups);
		give("cbInpaintingPyramid_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, self.pyramid_constants[0]);
		self._pass(list, PASS_MOTION_PYRAMID, uniforms, groups[0]);
		texture("r_optical_flow", nullptr, own("flow"));
		self._pass(list, PASS_FLOW_FIELD, uniforms, Vector3i((display.x / 8 + 7) / 8, (display.y / 8 + 7) / 8, 1));
		self._pass(list, PASS_DISOCCLUSION, uniforms, render_groups);
		self._pass(list, PASS_BETWEEN, uniforms, display_groups);
		give("cbInpaintingPyramid_t", RD::UNIFORM_TYPE_UNIFORM_BUFFER, self.pyramid_constants[1]);
		self._pass(list, PASS_PYRAMID, uniforms, groups[1]);
		self._pass(list, PASS_INPAINT, uniforms, display_groups);
	}
	rd->compute_list_end();

	if (!reset) {
		self.saved = now;
		self.saved_size = display;
		CopyEffects::get_singleton()->copy_to_fb_rect(own("out"), textures->render_target_get_rd_framebuffer(target), Rect2i(Point2i(), display));
		waiting = true;
	}
	rd->draw_command_end_label();
}

bool FrameBetween::show(RID p_render_target) {
	if (!singleton || p_render_target != shown || !RD::get_singleton()->texture_is_valid(singleton->saved)) {
		return false;
	}
	TextureStorage *textures = TextureStorage::get_singleton();
	if (textures->render_target_get_size(p_render_target) != singleton->saved_size) {
		return false;
	}
	textures->render_target_disable_clear_request(p_render_target);
	CopyEffects::get_singleton()->copy_to_fb_rect(singleton->saved, textures->render_target_get_rd_framebuffer(p_render_target), Rect2i(Point2i(), singleton->saved_size));
	return true;
}

} // namespace RendererRD
