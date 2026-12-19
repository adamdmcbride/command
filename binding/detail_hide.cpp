#include "detail_hide.h"

#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <cmath>
#include <cstring>
#include <map>

using namespace godot;
using command::Hidden;

std::mutex Hidden::mutex;

static RenderingDevice *device() {
	return RenderingServer::get_singleton()->get_rendering_device();
}

bool command::can_hide() {
	static const bool can = !OS::get_singleton()->has_environment("COMMAND_HIDE_NOTHING") && RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus" && device() != nullptr &&
			bool(ProjectSettings::get_singleton()->get_setting_with_override("rendering/driver/depth_prepass/enable"));
	return can;
}

static const char *CULL = R"(#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) readonly buffer Cut { uvec2 cut[]; };
layout(set = 0, binding = 1, std430) buffer HiddenAt { uint hidden_at[]; };
layout(set = 0, binding = 2, std430) readonly buffer Balls { vec4 balls[]; };
layout(set = 0, binding = 3, std430) buffer Command { uint corner_count; uint drawn; uint rest[]; };
layout(set = 0, binding = 4, r32f) uniform restrict writeonly image2D shown;
layout(set = 1, binding = 0) uniform sampler2D far;
layout(push_constant, std430) uniform Push {
	vec4 x, y, z; // from the model to the eye
	vec4 lens; // across, up, and how far off the middle
	vec4 deep; // depth = (a * z + b) / -z; near; how many times as large
	uvec4 about; // clusters, this frame, second look, steps of `far`
	vec4 wide; // size of `far`; one dot of the screen
};

bool unseen(uint id) {
	vec4 ball = balls[id];
	vec3 p = vec3(dot(x, vec4(ball.xyz, 1.0)), dot(y, vec4(ball.xyz, 1.0)), dot(z, vec4(ball.xyz, 1.0)));
	float r = ball.w * deep.w * 1.001, away = -p.z;
	if (away + r < deep.z) return true; // behind
	if (away - r < deep.z * 1.01) return false; // round the eye
	// The box on the screen of a ball: Mara and McGuire, 2D Polyhedral Bounds of a Clipped, Perspective-Projected 3D Sphere, 2013
	vec2 low, high;
	for (int i = 0; i < 2; i++) {
		vec2 c = vec2(p[i], away);
		float t = sqrt(max(dot(c, c) - r * r, 0.0)) ;
		vec2 a = vec2(c.x * t - c.y * r, c.x * r + c.y * t), b = vec2(c.x * t + c.y * r, -c.x * r + c.y * t);
		float one = a.x / a.y, two = b.x / b.y;
		one = one * lens[i] - lens[2 + i];
		two = two * lens[i] - lens[2 + i];
		low[i] = min(one, two) * 0.5 + 0.5;
		high[i] = max(one, two) * 0.5 + 0.5;
	}
	low -= wide.zw * 1.5;
	high += wide.zw * 1.5;
	if (any(greaterThan(low, vec2(1.0))) || any(lessThan(high, vec2(0.0)))) return true; // beside
	low = clamp(low, vec2(0.0), vec2(1.0));
	high = clamp(high, vec2(0.0), vec2(1.0));
	float nearest = (deep.x * -(away - r) + deep.y) / (away - r); // 1 is near
	vec2 span = (high - low) * wide.xy;
	int step_ = clamp(int(ceil(log2(max(max(span.x, span.y), 1.0)))), 0, int(about.w) - 1);
	ivec2 size = textureSize(far, step_);
	ivec2 from = clamp(ivec2(low * vec2(size)), ivec2(0), size - 1), to = clamp(ivec2(high * vec2(size)), ivec2(0), size - 1);
	float furthest = 1.0;
	for (int v = from.y; v <= to.y; v++) {
		for (int u = from.x; u <= to.x; u++) furthest = min(furthest, texelFetch(far, ivec2(u, v), step_).r);
	}
	return nearest < furthest;
}

void main() {
	uint i = gl_GlobalInvocationID.x;
	if (i >= about.x) return;
	uint id = cut[i].x;
	if (about.z == 0u) {
		if (hidden_at[id] + 1u == about.y) return; // not seen a frame ago
	} else if (unseen(id)) {
		hidden_at[id] = about.y;
		return;
	}
	uint slot = atomicAdd(drawn, 1u);
	imageStore(shown, ivec2(slot % 256u, slot / 256u), vec4(float(cut[i].y)));
}
)";

// Each dot of a step holds the furthest of those under it.
static const char *NARROW = R"(layout(local_size_x = 8, local_size_y = 8) in;
#if SAMPLES > 1
layout(set = 0, binding = 0) uniform sampler2DMS from;
#else
layout(set = 0, binding = 0) uniform sampler2D from;
#endif
layout(set = 0, binding = 1, r32f) uniform restrict writeonly image2D to;
void main() {
	ivec2 size = imageSize(to), was =
#if SAMPLES > 1
		textureSize(from),
#else
		textureSize(from, 0),
#endif
		at = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(at, size))) return;
	ivec2 a = at * was / size, b = min(((at + 1) * was + size - 1) / size, was);
	float furthest = 1.0;
	for (int v = a.y; v < b.y; v++) {
		for (int u = a.x; u < b.x; u++) {
			for (int i = 0; i < SAMPLES; i++) furthest = min(furthest, texelFetch(from, ivec2(u, v), i).r);
		}
	}
	imageStore(to, at, vec4(furthest));
}
)";

static RID compile(const String &code) {
	Ref<RDShaderSource> source;
	source.instantiate();
	source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, code);
	const Ref<RDShaderSPIRV> made = device()->shader_compile_spirv_from_source(source);
	ERR_FAIL_COND_V(made.is_null(), RID());
	const String wrong = made->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
	ERR_FAIL_COND_V_MSG(!wrong.is_empty(), RID(), wrong);
	return device()->shader_create_from_spirv(made);
}
static Ref<RDUniform> uniform(int binding, RenderingDevice::UniformType type, const RID &a, const RID &b = RID()) {
	Ref<RDUniform> out;
	out.instantiate();
	out->set_binding(binding);
	out->set_uniform_type(type);
	out->add_id(a);
	if (b.is_valid()) {
		out->add_id(b);
	}
	return out;
}
static RID picture(int wide, int tall, int steps) {
	Ref<RDTextureFormat> format;
	format.instantiate();
	format->set_format(RenderingDevice::DATA_FORMAT_R32_SFLOAT);
	format->set_width(wide);
	format->set_height(tall);
	format->set_mipmaps(steps);
	format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
	Ref<RDTextureView> view;
	view.instantiate();
	return device()->texture_create(format, view);
}
static void let_go(const Array &some) {
	for (int i = 0; i < some.size(); i++) {
		const RID one = some[i];
		if (one.is_valid()) {
			device()->free_rid(one);
		}
	}
}
static void let_go_later(std::initializer_list<RID> some) {
	Array all;
	for (const RID &one : some) {
		if (one.is_valid()) {
			all.push_back(one);
		}
	}
	if (!all.is_empty() && RenderingServer::get_singleton()) {
		RenderingServer::get_singleton()->call_on_render_thread(callable_mp_static(&let_go).bind(all));
	}
}

Hidden::~Hidden() {
	if (shown.is_valid()) {
		shown->set_texture_rd_rid(RID());
	}
	let_go_later({ cut_buffer, hidden_buffer, ball_buffer, list });
}

void Hidden::draw(const std::vector<float> &ids, const std::vector<float> &places, const Transform3D &where) {
	const std::lock_guard<std::mutex> one(mutex);
	cut.clear();
	for (size_t i = 0; i < ids.size(); i++) {
		cut.push_back(uint32_t(ids[i]));
		cut.push_back(uint32_t(places[i]));
	}
	at = where;
	fresh = true;
}

CommandDetailHider::CommandDetailHider() {
	set_effect_callback_type(EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
	RenderingServer::get_singleton()->connect("frame_pre_draw", callable_mp(this, &CommandDetailHider::begin));
}
CommandDetailHider::~CommandDetailHider() {
	for (const RID &one : levels) {
		let_go_later({ one });
	}
	let_go_later({ far, sampler, shader, narrow_shader, many_shader });
}

void CommandDetailHider::add(const std::shared_ptr<Hidden> &part) {
	const std::lock_guard<std::mutex> one(Hidden::mutex);
	all.push_back(part);
}
std::vector<std::shared_ptr<Hidden>> CommandDetailHider::live() {
	std::vector<std::shared_ptr<Hidden>> out;
	size_t kept = 0;
	for (auto &one : all) {
		if (auto part = one.lock()) {
			out.push_back(part);
			all[kept++] = one;
		}
	}
	all.resize(kept);
	return out;
}

bool CommandDetailHider::ready() {
	if (pipeline.is_valid() || bad) {
		return !bad;
	}
	bad = true;
	shader = compile(CULL);
	narrow_shader = compile(String("#version 450\n#define SAMPLES 1\n") + NARROW);
	ERR_FAIL_COND_V(!shader.is_valid() || !narrow_shader.is_valid(), false);
	pipeline = device()->compute_pipeline_create(shader);
	narrow = device()->compute_pipeline_create(narrow_shader);
	Ref<RDSamplerState> state;
	state.instantiate();
	sampler = device()->sampler_create(state);
	bad = !pipeline.is_valid() || !narrow.is_valid();
	if (!bad) {
		fit(Vector2i(4, 4));
	}
	return !bad;
}

void CommandDetailHider::begin() {
	RenderingServer::get_singleton()->call_on_render_thread(callable_mp(this, &CommandDetailHider::first));
}

// Before the frame: what was not hidden in the last.
void CommandDetailHider::first() {
	if (!ready()) {
		return;
	}
	frame++;
	const std::lock_guard<std::mutex> one(Hidden::mutex);
	RenderingDevice *rd = device();
	for (const auto &part : live()) {
		Hidden &h = *part;
		if (h.off) {
			continue;
		}
		if (h.fresh) {
			h.fresh = false;
			h.many = h.cut.size() / 2;
			if (h.many > h.room || !h.ball_buffer.is_valid()) {
				size_t room = 256;
				while (room < h.many) {
					room *= 2;
				}
				if (!h.ball_buffer.is_valid()) {
					PackedByteArray balls, none;
					balls.resize(h.balls->size() * 4);
					memcpy(balls.ptrw(), h.balls->data(), balls.size());
					none.resize(h.balls->size());
					none.fill(0);
					h.ball_buffer = rd->storage_buffer_create(balls.size(), balls);
					h.hidden_buffer = rd->storage_buffer_create(none.size(), none);
				}
				if (h.cut_buffer.is_valid()) {
					rd->free_rid(h.cut_buffer);
				}
				const RID old_list = h.list;
				h.room = room;
				h.cut_buffer = rd->storage_buffer_create(room * 8);
				h.list = picture(256, int(room / 256), 1);
				h.shown->set_texture_rd_rid(h.list);
				let_go_later({ old_list }); // once nothing shows it
				// every copy where the node is
				PackedFloat32Array still;
				still.resize(room * 12);
				for (size_t i = 0; i < room * 12; i++) {
					still.ptrw()[i] = (i % 12) % 5 == 0 && i % 12 < 11 ? 1.0f : 0.0f;
				}
				RenderingServer *rs = RenderingServer::get_singleton();
				rs->multimesh_allocate_data(h.copies->get_rid(), room, RenderingServer::MULTIMESH_TRANSFORM_3D, false, false, true);
				rs->multimesh_set_buffer(h.copies->get_rid(), still);
				TypedArray<RDUniform> uniforms;
				uniforms.push_back(uniform(0, RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, h.cut_buffer));
				uniforms.push_back(uniform(1, RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, h.hidden_buffer));
				uniforms.push_back(uniform(2, RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, h.ball_buffer));
				uniforms.push_back(uniform(3, RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, rs->multimesh_get_command_buffer_rd_rid(h.copies->get_rid())));
				uniforms.push_back(uniform(4, RenderingDevice::UNIFORM_TYPE_IMAGE, h.list));
				h.set = rd->uniform_set_create(uniforms, shader, 0);
			}
			if (h.many > 0) {
				PackedByteArray data;
				data.resize(h.many * 8);
				memcpy(data.ptrw(), h.cut.data(), data.size());
				rd->buffer_update(h.cut_buffer, 0, data.size(), data);
			}
		}
		if (h.set.is_valid()) {
			dispatch(h, false, Transform3D(), Projection());
		}
	}
}

void CommandDetailHider::dispatch(Hidden &h, bool second, const Transform3D &view, const Projection &lens) {
	RenderingDevice *rd = device();
	const RID orders = RenderingServer::get_singleton()->multimesh_get_command_buffer_rd_rid(h.copies->get_rid());
	PackedByteArray none;
	none.resize(4);
	none.fill(0);
	rd->buffer_update(orders, 4, 4, none);
	if (h.many == 0) {
		return;
	}
	const Transform3D to = view * h.at;
	const Vector3 scales = h.at.basis.get_scale().abs();
	float p[28] = {};
	for (int i = 0; i < 3; i++) {
		p[i * 4] = to.basis.rows[i].x, p[i * 4 + 1] = to.basis.rows[i].y, p[i * 4 + 2] = to.basis.rows[i].z, p[i * 4 + 3] = to.origin[i];
	}
	p[12] = lens.columns[0][0], p[13] = lens.columns[1][1], p[14] = lens.columns[2][0], p[15] = lens.columns[2][1];
	p[16] = lens.columns[2][2], p[17] = lens.columns[3][2], p[18] = lens.columns[3][2] / (1 + lens.columns[2][2]), p[19] = MAX(scales.x, MAX(scales.y, scales.z));
	const uint32_t about[4] = { uint32_t(h.many), uint32_t(frame), second, uint32_t(levels.size()) };
	memcpy(&p[20], about, 16);
	const Vector2i first_size(MAX(size.x / 2, 1), MAX(size.y / 2, 1));
	p[24] = first_size.x, p[25] = first_size.y, p[26] = 1.0f / MAX(size.x, 1), p[27] = 1.0f / MAX(size.y, 1);
	PackedByteArray push;
	push.resize(sizeof(p));
	memcpy(push.ptrw(), p, sizeof(p));
	const int64_t list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pipeline);
	rd->compute_list_bind_uniform_set(list, h.set, 0);
	rd->compute_list_bind_uniform_set(list, far_set, 1);
	rd->compute_list_set_push_constant(list, push, push.size());
	rd->compute_list_dispatch(list, (h.many + 63) / 64, 1, 1);
	rd->compute_list_end();
}

// The picture of how far things are, for a screen of this size.
void CommandDetailHider::fit(const Vector2i &to) {
	RenderingDevice *rd = device();
	if (far.is_valid()) {
		for (const RID &one : levels) {
			rd->free_rid(one);
		}
		rd->free_rid(far);
	}
	size = to;
	depth = RID();
	levels.clear();
	narrow_sets.clear();
	const int wide = MAX(size.x / 2, 1), tall = MAX(size.y / 2, 1);
	int steps = 1;
	while (MAX(wide, tall) >> steps > 0) {
		steps++;
	}
	far = picture(wide, tall, steps);
	Ref<RDTextureView> view;
	view.instantiate();
	for (int i = 0; i < steps; i++) {
		levels.push_back(rd->texture_create_shared_from_slice(view, far, 0, i));
	}
	TypedArray<RDUniform> uniforms;
	uniforms.push_back(uniform(0, RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, sampler, far));
	far_set = rd->uniform_set_create(uniforms, shader, 1);
}

// In the frame, when the depth of what was not hidden is drawn and nothing else is.
void CommandDetailHider::_render_callback(int32_t, RenderData *data) {
	if (!pipeline.is_valid() || data == nullptr) {
		return;
	}
	const std::lock_guard<std::mutex> one(Hidden::mutex);
	const auto parts = live();
	Ref<RenderSceneBuffersRD> buffers = data->get_render_scene_buffers();
	RenderSceneData *scene = data->get_render_scene_data();
	if (parts.empty() || buffers.is_null() || scene == nullptr || buffers->get_view_count() != 1) {
		return;
	}
	const Projection lens = scene->get_cam_projection();
	if (lens.columns[2][3] == 0) { // no perspective
		return;
	}
	RenderingDevice *rd = device();
	if (size != buffers->get_internal_size()) {
		fit(buffers->get_internal_size());
	}
	const RenderingServer::ViewportMSAA kind = buffers->get_msaa_3d();
	const RID now = buffers->get_depth_layer(0, kind != RenderingServer::VIEWPORT_MSAA_DISABLED);
	const int each = kind == RenderingServer::VIEWPORT_MSAA_8X ? 8 : kind == RenderingServer::VIEWPORT_MSAA_4X ? 4 : kind == RenderingServer::VIEWPORT_MSAA_2X ? 2 : 1;
	if (each != samples) {
		samples = each;
		depth = RID();
		if (many_shader.is_valid()) {
			rd->free_rid(many_shader);
			many_shader = many = RID();
		}
		if (samples > 1) {
			many_shader = compile("#version 450\n#define SAMPLES " + String::num_int64(samples) + "\n" + NARROW);
			ERR_FAIL_COND(!many_shader.is_valid());
			many = rd->compute_pipeline_create(many_shader);
		}
	}
	if (samples > 1 && !many.is_valid()) {
		return;
	}
	if (now != depth || narrow_sets.empty() || !rd->uniform_set_is_valid(narrow_sets[0])) {
		depth = now;
		narrow_sets.clear();
		for (size_t i = 0; i < levels.size(); i++) {
			TypedArray<RDUniform> uniforms;
			uniforms.push_back(uniform(0, RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, sampler, i ? levels[i - 1] : depth));
			uniforms.push_back(uniform(1, RenderingDevice::UNIFORM_TYPE_IMAGE, levels[i]));
			narrow_sets.push_back(rd->uniform_set_create(uniforms, i == 0 && samples > 1 ? many_shader : narrow_shader, 0));
		}
	}
	for (size_t i = 0; i < levels.size(); i++) {
		const int wide = MAX(MAX(size.x / 2, 1) >> i, 1), tall = MAX(MAX(size.y / 2, 1) >> i, 1);
		const int64_t list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, i == 0 && samples > 1 ? many : narrow);
		rd->compute_list_bind_uniform_set(list, narrow_sets[i], 0);
		rd->compute_list_dispatch(list, (wide + 7) / 8, (tall + 7) / 8, 1);
		rd->compute_list_end();
	}
	const Transform3D view = scene->get_cam_transform().affine_inverse();
	for (const auto &part : parts) {
		if (!part->off && part->set.is_valid()) {
			dispatch(*part, true, view, lens);
		}
	}
}

Ref<CommandDetailHider> CommandDetailHider::of(Camera3D *camera) {
	static std::map<uint64_t, Ref<CommandDetailHider>> all; // by view
	Ref<CommandDetailHider> &own = all[camera->get_viewport()->get_instance_id()];
	if (own.is_null()) {
		own.instantiate();
	}
	Ref<Compositor> compositor = camera->get_compositor();
	if (compositor.is_null()) {
		compositor.instantiate();
		const TypedArray<Node> worlds = camera->get_viewport()->find_children("*", "WorldEnvironment", true, false);
		const WorldEnvironment *world = worlds.is_empty() ? nullptr : Object::cast_to<WorldEnvironment>(worlds[0]);
		if (world && world->get_compositor().is_valid()) { // the camera's would be instead of it
			compositor->set_compositor_effects(world->get_compositor()->get_compositor_effects());
		}
		camera->set_compositor(compositor);
	}
	TypedArray<CompositorEffect> effects = compositor->get_compositor_effects();
	if (!effects.has(own)) {
		effects.push_back(own);
		compositor->set_compositor_effects(effects);
	}
	return own;
}

void CommandDetailHider::_bind_methods() {}
