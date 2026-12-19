/**************************************************************************/
/*  sound_tracer.cpp                                                      */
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

#include "sound_tracer.h"

#include "sound_trace.glsl.gen.h"

#include "core/math/face3.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_device_binds.h"
#include "servers/rendering/rendering_server.h"

#include "modules/modules_enabled.gen.h"

#ifdef MODULE_RAYCAST_ENABLED
#include <embree4/rtcore.h>
#endif

struct SoundTracer::PushConstant {
	float listener[3];
	uint32_t source_count;
	uint32_t ray_count;
	uint32_t bounces;
	uint32_t seed;
	uint32_t shade_count;
	uint32_t bin_count;
	float bin_meters;
	float max_meters;
	uint32_t bend_count;
	float air[4];
};

namespace {
constexpr float ENERGY_SCALE = 1048576.0f;

struct GPUResult {
	uint32_t energy[3];
	uint32_t first_mm;
	float visible;
	float transmission[3];
	float path_length;
	float bend[3];
};
} // namespace

/* Materials: absorption and transmission after Steam Audio's table (Apache-2.0), see THIRD_PARTY.md. */

SoundTracer::SoundMaterial SoundTracer::get_preset(const StringName &p_name) {
	struct Preset {
		const char *name;
		SoundMaterial material;
	};
	static const Preset presets[] = {
		{ "brick", { { 0.03f, 0.04f, 0.07f }, 0.5f, { 0.015f, 0.015f, 0.015f } } },
		{ "carpet", { { 0.24f, 0.69f, 0.73f }, 0.5f, { 0.020f, 0.005f, 0.003f } } },
		{ "ceramic", { { 0.01f, 0.02f, 0.02f }, 0.5f, { 0.060f, 0.044f, 0.011f } } },
		{ "concrete", { { 0.05f, 0.07f, 0.08f }, 0.5f, { 0.015f, 0.002f, 0.001f } } },
		{ "glass", { { 0.06f, 0.03f, 0.02f }, 0.2f, { 0.060f, 0.044f, 0.011f } } },
		{ "gravel", { { 0.60f, 0.70f, 0.80f }, 0.9f, { 0.031f, 0.012f, 0.008f } } },
		{ "metal", { { 0.20f, 0.07f, 0.06f }, 0.2f, { 0.200f, 0.025f, 0.010f } } },
		{ "plaster", { { 0.12f, 0.06f, 0.04f }, 0.5f, { 0.056f, 0.056f, 0.004f } } },
		{ "rock", { { 0.13f, 0.20f, 0.24f }, 0.8f, { 0.015f, 0.002f, 0.001f } } },
		{ "wood", { { 0.11f, 0.07f, 0.06f }, 0.5f, { 0.070f, 0.014f, 0.005f } } },
	};
	for (const Preset &p : presets) {
		if (p_name == StringName(p.name)) {
			return p.material;
		}
	}
	return SoundMaterial();
}

// What bending round an edge costs (amplitude): Maekawa's curve for a barrier, as fitted by Kurze and
// Anderson, 10 log10(3 + 20 N) dB, where N = 2 x the detour over the wavelength.
float SoundTracer::diffraction(float p_detour, float p_hz, float p_speed) {
	const float n = 2.0f * MAX(p_detour, 0.0f) * p_hz / p_speed;
	return 1.0f / Math::sqrt(3.0f + 20.0f * n);
}

void SoundTracer::set_geometry(const PackedVector3Array &p_faces, const PackedInt32Array &p_face_materials) {
	ERR_FAIL_COND_MSG(p_faces.size() % 3 != 0, "The faces' vertices must come in threes.");
	faces.clear();
	normals.clear();
	face_material.clear();
	const int count = p_faces.size() / 3;
	for (int i = 0; i < count; i++) {
		const Vector3 a = p_faces[i * 3], b = p_faces[i * 3 + 1], c = p_faces[i * 3 + 2];
		const Vector3 n = (b - a).cross(c - a);
		if (n.length_squared() < 1e-14) {
			continue; // (no area, no wall)
		}
		faces.push_back(a);
		faces.push_back(b);
		faces.push_back(c);
		normals.push_back(n.normalized());
		const int m = i < p_face_materials.size() ? p_face_materials[i] : 0;
		face_material.push_back(m >= 0 && m < int(sound_materials.size()) ? m : 0);
	}
	dirty = true;
}

void SoundTracer::clear_materials() {
	sound_materials.clear();
	dirty = true;
}

int SoundTracer::add_material(const Vector3 &p_absorption, float p_scattering, const Vector3 &p_transmission) {
	SoundMaterial m;
	for (int i = 0; i < 3; i++) {
		m.absorption[i] = CLAMP(float(p_absorption[i]), 0.0f, 1.0f);
		m.transmission[i] = CLAMP(float(p_transmission[i]), 0.0f, 1.0f);
	}
	m.scattering = CLAMP(p_scattering, 0.0f, 1.0f);
	sound_materials.push_back(m);
	dirty = true;
	return sound_materials.size() - 1;
}

int SoundTracer::add_preset(const StringName &p_name) {
	sound_materials.push_back(get_preset(p_name));
	dirty = true;
	return sound_materials.size() - 1;
}

void SoundTracer::set_hardware(bool p_enabled) {
	hardware_wanted = p_enabled;
	dirty = true;
}

bool SoundTracer::is_hardware_used() {
	if (!hardware_wanted) {
		return false;
	}
	_gpu_start();
	return rd != nullptr;
}

/* The device's ray tracer. */

void SoundTracer::_gpu_start() {
	if (gpu_tried) {
		return;
	}
	gpu_tried = true;
	RenderingDevice *main = RenderingDevice::get_singleton();
	if (main == nullptr || !main->has_feature(RD::SUPPORTS_RAY_QUERY)) {
		return;
	}
	RenderingDevice *local = main->create_local_device();
	if (local == nullptr) {
		return;
	}
	Ref<RDShaderFile> file;
	file.instantiate();
	Error err = file->parse_versions_from_text(sound_trace_shader_glsl);
	if (err != OK) {
		file->print_errors("sound_trace");
		memdelete(local);
		return;
	}
	const char *modes[3] = { "direct", "reflect", "bend" };
	for (int i = 0; i < 3; i++) {
		shader[i] = local->shader_create_from_spirv(file->get_spirv_stages(modes[i]));
		if (shader[i].is_valid()) {
			pipeline[i] = local->compute_pipeline_create(shader[i]);
		}
		if (pipeline[i].is_null()) {
			memdelete(local);
			ERR_FAIL_MSG("Traced sound's shaders could not be made; it traces on the processor.");
		}
	}
	rd = local;
}

void SoundTracer::_gpu_free_scene() {
	if (!rd) {
		return;
	}
	for (RID *r : { &tlas, &blas, &vertices, &triangle_buffer, &material_buffer, &source_buffer, &result_buffer, &histogram_buffer, &guess_buffer }) {
		if (r->is_valid()) {
			rd->free_rid(*r); // (the uniform sets go with what they hold)
			*r = RID();
		}
	}
}

void SoundTracer::_gpu_upload() {
	_gpu_free_scene();
	// (A structure must hold something: in the open, one face far below.)
	Vector<uint8_t> bytes;
	Vector<uint8_t> tri_bytes;
	const uint32_t count = MAX(1u, normals.size());
	bytes.resize(count * 9 * sizeof(float));
	tri_bytes.resize(count * 4 * sizeof(float));
	float *w = reinterpret_cast<float *>(bytes.ptrw());
	float *t = reinterpret_cast<float *>(tri_bytes.ptrw());
	if (normals.is_empty()) {
		const float far_face[9] = { 0, -1e7, 0, 1, -1e7, 0, 0, -1e7, 1 };
		memcpy(w, far_face, sizeof(far_face));
		const float up[4] = { 0, 1, 0, 0 };
		memcpy(t, up, sizeof(up));
	}
	for (uint32_t i = 0; i < normals.size(); i++) {
		for (int j = 0; j < 3; j++) {
			const Vector3 &v = faces[i * 3 + j];
			*w++ = v.x;
			*w++ = v.y;
			*w++ = v.z;
		}
		*t++ = normals[i].x;
		*t++ = normals[i].y;
		*t++ = normals[i].z;
		*t++ = face_material[i];
	}
	vertices = rd->vertex_buffer_create(bytes.size(), bytes, RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
	RD::AccelerationStructureGeometry geometry;
	geometry.flags = RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
	geometry.geometry.triangles.vertex_buffer = vertices;
	geometry.geometry.triangles.vertex_stride = 12;
	geometry.geometry.triangles.vertex_count = count * 3;
	geometry.geometry.triangles.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
	blas = rd->blas_create({ &geometry, 1 }, RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
	rd->blas_build(blas);
	tlas = rd->tlas_create(1, RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
	RD::AccelerationStructureInstance instance;
	instance.blas = blas;
	rd->tlas_build(tlas, Span<RD::AccelerationStructureInstance>(&instance, 1));

	triangle_buffer = rd->storage_buffer_create(tri_bytes.size(), tri_bytes);
	material_buffer = rd->storage_buffer_create(sound_materials.size() * sizeof(SoundMaterial), Span<uint8_t>(reinterpret_cast<const uint8_t *>(sound_materials.ptr()), sound_materials.size() * sizeof(SoundMaterial)));
	source_buffer = rd->storage_buffer_create(MAX_SOURCES * 16);
	guess_buffer = rd->storage_buffer_create(MAX_SOURCES * 16);
	result_buffer = rd->storage_buffer_create(MAX_SOURCES * sizeof(GPUResult));
	histogram_buffer = rd->storage_buffer_create((2 + BINS * 3) * sizeof(uint32_t));

	Vector<RD::Uniform> uniforms;
	{
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE;
		u.binding = 0;
		u.append_id(tlas);
		uniforms.push_back(u);
	}
	const RID buffers[6] = { triangle_buffer, material_buffer, source_buffer, result_buffer, histogram_buffer, guess_buffer };
	for (int i = 0; i < 6; i++) {
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.binding = i + 1;
		u.append_id(buffers[i]);
		uniforms.push_back(u);
	}
	for (int i = 0; i < 3; i++) {
		uniform_set[i] = rd->uniform_set_create(uniforms, shader[i], 0);
	}
}

void SoundTracer::_gpu_trace(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, float *r_bins, float &r_mean_path) {
	const uint32_t count = p_sources.size();
	LocalVector<float> where;
	LocalVector<float> guess;
	LocalVector<GPUResult> results;
	where.resize(count * 4);
	guess.resize(count * 4);
	results.resize(count);
	for (uint32_t i = 0; i < count; i++) {
		const Source &s = p_sources[i];
		for (int k = 0; k < 3; k++) {
			where[i * 4 + k] = s.position[k];
			guess[i * 4 + k] = s.guess[k];
		}
		where[i * 4 + 3] = s.radius;
		guess[i * 4 + 3] = s.has_guess ? 1.0f : 0.0f;
		GPUResult &r = results[i];
		memset(&r, 0, sizeof(r));
		r.first_mm = UINT32_MAX;
		r.visible = 1.0f;
	}
	if (count > 0) {
		rd->buffer_update(source_buffer, 0, count * 16, where.ptr());
		rd->buffer_update(guess_buffer, 0, count * 16, guess.ptr());
		rd->buffer_update(result_buffer, 0, count * sizeof(GPUResult), results.ptr());
	}
	rd->buffer_clear(histogram_buffer, 0, (2 + BINS * 3) * sizeof(uint32_t));

	PushConstant push;
	for (int k = 0; k < 3; k++) {
		push.listener[k] = p_listener[k];
		push.air[k] = AIR[k];
	}
	push.air[3] = 0.0f;
	push.source_count = count;
	push.ray_count = CLAMP(rays, 64, 16384);
	push.bounces = CLAMP(bounces, 1, 256);
	push.seed = seed;
	push.shade_count = MAX(shade_count, 1);
	push.bin_count = BINS;
	push.bin_meters = max_seconds * speed / BINS;
	push.max_meters = max_seconds * speed;
	push.bend_count = MAX(bend_count, 16);

	const uint32_t groups[3] = { (count + 63) / 64, (push.ray_count + 63) / 64, (count + 3) / 4 };
	RD::ComputeListID list = rd->compute_list_begin();
	for (int i = 0; i < 3; i++) {
		if (groups[i] == 0) {
			continue;
		}
		rd->compute_list_bind_compute_pipeline(list, pipeline[i]);
		rd->compute_list_bind_uniform_set(list, uniform_set[i], 0);
		rd->compute_list_set_push_constant(list, &push, sizeof(push));
		rd->compute_list_dispatch(list, groups[i], 1, 1);
		rd->compute_list_add_barrier(list);
	}
	rd->compute_list_end();
	rd->submit();
	rd->sync();

	const Vector<uint8_t> bins = rd->buffer_get_data(histogram_buffer);
	const uint32_t *b = reinterpret_cast<const uint32_t *>(bins.ptr());
	r_mean_path = b[0] > 0 ? float(double(b[1]) * 0.01 / b[0]) : 0.0f;
	for (int i = 0; i < BINS * 3; i++) {
		r_bins[i] = b[2 + i] / ENERGY_SCALE;
	}
	if (count > 0) {
		const Vector<uint8_t> data = rd->buffer_get_data(result_buffer, 0, count * sizeof(GPUResult));
		const GPUResult *g = reinterpret_cast<const GPUResult *>(data.ptr());
		for (uint32_t i = 0; i < count; i++) {
			Path &p = r_paths[i];
			p.visible = g[i].visible;
			for (int k = 0; k < 3; k++) {
				p.transmission[k] = g[i].transmission[k];
				p.echo[k] = g[i].energy[k] / ENERGY_SCALE;
			}
			p.first_echo = g[i].first_mm == UINT32_MAX ? 0.0f : g[i].first_mm * 0.001f;
			p.bend_length = g[i].path_length;
			p.bend = Vector3(g[i].bend[0], g[i].bend[1], g[i].bend[2]);
		}
	}
}

/* The processor: as sound_trace.glsl, with fewer rays. Embree's, which Godot has for occlusion culling, or Godot's own. */

#ifdef MODULE_RAYCAST_ENABLED
static RTCDevice embree_device() {
	static RTCDevice device = rtcNewDevice("threads=1");
	return device;
}
#endif

void SoundTracer::_cpu_build() {
	_cpu_free();
	if (normals.is_empty()) {
		return;
	}
#ifdef MODULE_RAYCAST_ENABLED
	RTCScene scene = rtcNewScene(embree_device());
	RTCGeometry mesh = rtcNewGeometry(embree_device(), RTC_GEOMETRY_TYPE_TRIANGLE);
	float *v = static_cast<float *>(rtcSetNewGeometryBuffer(mesh, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, 3 * sizeof(float), faces.size()));
	uint32_t *t = static_cast<uint32_t *>(rtcSetNewGeometryBuffer(mesh, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, 3 * sizeof(uint32_t), normals.size()));
	ERR_FAIL_COND(v == nullptr || t == nullptr);
	for (int i = 0; i < int(normals.size()) * 3; i++) {
		for (int k = 0; k < 3; k++) {
			*v++ = faces[i][k];
		}
		t[i] = i;
	}
	rtcCommitGeometry(mesh);
	rtcAttachGeometry(scene, mesh);
	rtcReleaseGeometry(mesh);
	rtcCommitScene(scene);
	embree_scene = scene;
#else
	bvh.instantiate();
	bvh->create(faces);
#endif
}

void SoundTracer::_cpu_free() {
#ifdef MODULE_RAYCAST_ENABLED
	if (embree_scene) {
		rtcReleaseScene(static_cast<RTCScene>(embree_scene));
		embree_scene = nullptr;
	}
#endif
	bvh.unref();
}

struct SoundTracer::Walker {
	const SoundTracer &tracer;
	const void *mesh; // The Embree scene or the TriangleMesh; null = nothing there.
	RandomPCG rng;
	float max_meters;

	float rand() { return rng.randf() * 0.999999f; }

	Vector3 sphere_dir() {
		const float z = 1.0f - 2.0f * rand();
		const float a = Math::TAU * rand();
		const float r = Math::sqrt(MAX(0.0f, 1.0f - z * z));
		return Vector3(r * Math::cos(a), r * Math::sin(a), z);
	}

	bool clear_between(const Vector3 &p_a, const Vector3 &p_b) const {
		const Vector3 rel = p_b - p_a;
		const float len = rel.length();
		if (mesh == nullptr || len < 0.004f) {
			return true;
		}
#ifdef MODULE_RAYCAST_ENABLED
		const Vector3 dir = rel / len;
		RTCRay ray;
		ray.org_x = p_a.x;
		ray.org_y = p_a.y;
		ray.org_z = p_a.z;
		ray.tnear = 0.001f;
		ray.dir_x = dir.x;
		ray.dir_y = dir.y;
		ray.dir_z = dir.z;
		ray.time = 0.0f;
		ray.tfar = len - 0.001f;
		ray.mask = 0xFFFFFFFF;
		ray.flags = 0;
		rtcOccluded1(static_cast<RTCScene>(const_cast<void *>(mesh)), &ray);
		return ray.tfar >= 0.0f;
#else
		Vector3 at, n;
		return !static_cast<const TriangleMesh *>(mesh)->intersect_segment(p_a + rel * (0.001f / len), p_b - rel * (0.001f / len), at, n);
#endif
	}

	bool closest(const Vector3 &p_from, const Vector3 &p_dir, float p_max, float &r_t, uint32_t &r_tri) const {
		if (mesh == nullptr || p_max <= 0.002f) {
			return false;
		}
#ifdef MODULE_RAYCAST_ENABLED
		RTCRayHit hit;
		hit.ray.org_x = p_from.x;
		hit.ray.org_y = p_from.y;
		hit.ray.org_z = p_from.z;
		hit.ray.tnear = 0.001f;
		hit.ray.dir_x = p_dir.x;
		hit.ray.dir_y = p_dir.y;
		hit.ray.dir_z = p_dir.z;
		hit.ray.time = 0.0f;
		hit.ray.tfar = p_max;
		hit.ray.mask = 0xFFFFFFFF;
		hit.ray.flags = 0;
		hit.hit.geomID = RTC_INVALID_GEOMETRY_ID;
		hit.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
		rtcIntersect1(static_cast<RTCScene>(const_cast<void *>(mesh)), &hit);
		if (hit.hit.geomID == RTC_INVALID_GEOMETRY_ID) {
			return false;
		}
		r_t = hit.ray.tfar;
		r_tri = hit.hit.primID;
		return true;
#else
		Vector3 at, n;
		int32_t face = -1;
		if (!static_cast<const TriangleMesh *>(mesh)->intersect_segment(p_from + p_dir * 0.001f, p_from + p_dir * p_max, at, n, nullptr, &face) || face < 0) {
			return false;
		}
		r_t = p_from.distance_to(at);
		r_tri = face;
		return true;
#endif
	}

	Vector3 candidate(const Vector3 &p_from) {
		const Vector3 dir = sphere_dir();
		float t;
		uint32_t tri;
		if (!closest(p_from, dir, max_meters, t, tri)) {
			t = MIN(max_meters, 60.0f);
		}
		return p_from + dir * (MAX(t - 0.02f, 0.0f) * Math::sqrt(rand()));
	}
};

void SoundTracer::_cpu_trace(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, float *r_bins, float &r_mean_path) {
	const int count = p_sources.size();
	const int ray_count = CLAMP(rays / 4, 64, 4096);
	const int bounce_count = CLAMP(bounces, 1, 256);
	const float bin_meters = max_seconds * speed / BINS;
	Walker walk{ *this, embree_scene ? embree_scene : (bvh.is_valid() && bvh->is_valid() ? static_cast<const void *>(bvh.ptr()) : nullptr), RandomPCG(seed * 7919ull + 1), max_seconds * speed };
	double way_sum = 0.0;
	uint32_t way_hits = 0;
	LocalVector<float> first;
	first.resize(count);
	for (float &f : first) {
		f = 1e9f;
	}

	for (int ray = 0; ray < ray_count; ray++) {
		const float z = 1.0f - 2.0f * (ray + walk.rand()) / ray_count;
		const float a = ray * 2.39996323f + (seed % 1024u) * 0.61803399f;
		const float rr = Math::sqrt(MAX(0.0f, 1.0f - z * z));
		Vector3 dir(rr * Math::cos(a), rr * Math::sin(a), z);
		Vector3 pos = p_listener;
		float kept[3] = { 1.0f, 1.0f, 1.0f };
		float way = 0.0f;
		for (int b = 0; b < bounce_count; b++) {
			float t;
			uint32_t tri;
			if (!walk.closest(pos, dir, walk.max_meters, t, tri)) {
				break;
			}
			way += t;
			if (way > walk.max_meters) {
				break;
			}
			if (b > 0) {
				way_hits++;
				way_sum += t;
			}
			const Vector3 normal = normals[tri].dot(dir) > 0.0f ? -normals[tri] : normals[tri];
			pos += dir * t + normal * 0.002f;
			const SoundMaterial &m = sound_materials[face_material[tri]];
			for (int k = 0; k < 3; k++) {
				kept[k] *= 1.0f - m.absorption[k];
			}
			{
				const Vector3 to = p_listener - pos;
				const float r = MAX(float(to.length()), 0.1f);
				const float cosine = normal.dot(to) / r;
				const int bin = int((way + r) / bin_meters);
				if (cosine > 0.0f && bin < BINS && (b == 0 || walk.clear_between(pos, p_listener))) {
					for (int k = 0; k < 3; k++) {
						r_bins[k * BINS + bin] += 4.0f / ray_count * kept[k] * cosine / (r * r) * Math::exp(-AIR[k] * (way + r));
					}
				}
			}
			const int shade = MIN(count, MAX(shade_count, 1));
			const float share = float(count) / MAX(shade, 1);
			for (int i = 0; i < shade; i++) {
				const int s = shade == count ? i : MIN(int(walk.rand() * count), count - 1);
				const Vector3 to = p_sources[s].position - pos;
				const float r = MAX(float(to.length()), 0.1f);
				const float cosine = normal.dot(to) / r;
				if (cosine <= 0.0f || way + r > walk.max_meters || !walk.clear_between(pos, p_sources[s].position)) {
					continue;
				}
				for (int k = 0; k < 3; k++) {
					r_paths[s].echo[k] += 4.0f / ray_count * share * kept[k] * cosine / (r * r) * Math::exp(-AIR[k] * (way + r));
				}
				first[s] = MIN(first[s], way + r);
			}
			if (walk.rand() < m.scattering) {
				dir = (normal + walk.sphere_dir() * 0.9999f).normalized();
			} else {
				dir = dir.bounce(normal);
			}
		}
	}
	r_mean_path = way_hits > 0 ? float(way_sum / way_hits) : 0.0f;

	for (int s = 0; s < count; s++) {
		Path &p = r_paths[s];
		p.first_echo = first[s] < 1e8f ? first[s] : 0.0f;
		const Vector3 source = p_sources[s].position;
		walk.rng.seed(s * 1664525ull + 77);
		int seen = 0, tried = 0;
		for (int i = 0; i < 16; i++) {
			Vector3 q = source;
			if (i > 0) {
				q += walk.sphere_dir() * (p_sources[s].radius * Math::pow(walk.rand(), 1.0f / 3.0f));
				if (!walk.clear_between(source, q)) {
					continue;
				}
			}
			tried++;
			seen += walk.clear_between(p_listener, q) ? 1 : 0;
		}
		p.visible = float(seen) / MAX(tried, 1);

		const float len = p_listener.distance_to(source);
		const Vector3 dir = (source - p_listener) / MAX(len, 1e-4f);
		float through[3] = { 1.0f, 1.0f, 1.0f };
		float last[3] = { 1.0f, 1.0f, 1.0f };
		int hit_faces = 0;
		float from = 0.0f;
		for (int i = 0; i < 16 && from < len - 0.002f; i++) {
			float t;
			uint32_t tri;
			if (!walk.closest(p_listener + dir * from, dir, len - from - 0.001f, t, tri)) {
				break;
			}
			for (int k = 0; k < 3; k++) {
				last[k] = Math::sqrt(sound_materials[face_material[tri]].transmission[k]);
				through[k] *= last[k];
			}
			hit_faces++;
			from += t + 0.002f;
		}
		for (int k = 0; k < 3; k++) {
			p.transmission[k] = through[k] * ((hit_faces & 1) ? last[k] : 1.0f);
		}

		if (p.visible > 0.999f) {
			continue;
		}
		walk.rng.seed(s * 1664525ull + seed * 7919ull);
		const int tries = MAX(bend_count, 16);
		float best = 1e9f;
		Vector3 p1 = p_listener, p2 = source;
		bool two = false;
		if (p_sources[s].has_guess && walk.clear_between(p_listener, p_sources[s].guess) && walk.clear_between(p_sources[s].guess, source)) {
			p1 = p_sources[s].guess;
			best = p_listener.distance_to(p1) + p1.distance_to(source);
		}
		for (int i = 0; i < tries; i++) {
			const bool ours = (i & 1) == 0;
			const Vector3 c = walk.candidate(ours ? p_listener : source);
			const float l = p_listener.distance_to(c) + c.distance_to(source);
			if (l < best && (ours ? walk.clear_between(c, source) : walk.clear_between(p_listener, c))) {
				best = l;
				p1 = c;
			}
		}
		if (best > 1e8f) {
			Vector3 theirs[16];
			for (Vector3 &c : theirs) {
				c = walk.candidate(source);
			}
			for (int i = 0; i < tries / 2; i++) {
				const Vector3 c = walk.candidate(p_listener);
				for (const Vector3 &d : theirs) {
					const float l = p_listener.distance_to(c) + c.distance_to(d) + d.distance_to(source);
					if (l < best && walk.clear_between(c, d)) {
						best = l;
						p1 = c;
						p2 = d;
						two = true;
					}
				}
			}
		}
		if (best > 1e8f) {
			continue;
		}
		float reach = best * (p_sources[s].has_guess && p1 == p_sources[s].guess ? 0.03f : 0.2f);
		for (int i = 0; i < 16; i++) {
			for (int j = 0; j < 24; j++) {
				const Vector3 q1 = p1 + walk.sphere_dir() * (reach * walk.rand());
				const Vector3 q2 = two ? p2 + walk.sphere_dir() * (reach * walk.rand()) : source;
				const float l = p_listener.distance_to(q1) + q1.distance_to(q2) + q2.distance_to(source);
				if (l < best && walk.clear_between(p_listener, q1) && walk.clear_between(q1, q2) && (!two || walk.clear_between(q2, source))) {
					best = l;
					p1 = q1;
					p2 = q2;
				}
			}
			reach *= 0.65f;
		}
		p.bend_length = best;
		p.bend = p1;
	}
}

/* Together. */

void SoundTracer::_resolve(const Vector3 &p_listener, const Source &p_source, Path &r_path) const {
	const Vector3 rel = p_source.position - p_listener;
	const float d = rel.length();
	r_path.distance = d;
	const float detour = r_path.bend_length > 0.0f ? MAX(r_path.bend_length - d, 0.0f) : -1.0f;
	float bent_mid = 0.0f;
	for (int k = 0; k < 3; k++) {
		const float bent = detour >= 0.0f ? diffraction(detour, BAND_HZ[k], speed) : 0.0f;
		if (k == 1) {
			bent_mid = bent;
		}
		const float hidden = Math::sqrt(bent * bent + r_path.transmission[k] * r_path.transmission[k]);
		r_path.gain[k] = MIN(1.0f, r_path.visible + (1.0f - r_path.visible) * hidden);
	}
	const Vector3 straight = d > 1e-4f ? rel / d : Vector3(0, 0, -1);
	r_path.heard_direction = straight;
	r_path.heard_length = d;
	if (detour >= 0.0f && r_path.visible < 0.999f) {
		const float through = r_path.transmission[1] * r_path.transmission[1];
		const float w = r_path.visible + (1.0f - r_path.visible) * through / MAX(through + bent_mid * bent_mid, 1e-12f);
		const Vector3 to_bend = (r_path.bend - p_listener);
		if (to_bend.length() > 0.01f) {
			const Vector3 mixed = to_bend.normalized().lerp(straight, w);
			if (mixed.length() > 0.01f) {
				r_path.heard_direction = mixed.normalized();
			}
		}
		r_path.heard_length = Math::lerp(r_path.bend_length, d, w);
	}
}

// The time to fall by 60 dB, from the line through the decay (Schroeder's backward sum) between -5 and -25 dB.
float SoundTracer::_decay_of(const float *p_bins) const {
	double total = 0.0;
	for (int i = 0; i < BINS; i++) {
		total += p_bins[i];
	}
	if (total < 1e-7) {
		return 0.0f;
	}
	// What has yet to die away when the time traced ends: as much as its last tenth promises.
	double late = 0.0, before = 0.0;
	const int tenth = BINS / 10;
	for (int i = 0; i < tenth; i++) {
		late += p_bins[BINS - 1 - i];
		before += p_bins[BINS - 1 - tenth * 3 - i];
	}
	if (late > 0.0 && before > late) {
		const double fall = Math::pow(late / before, 1.0 / 3.0); // (a tenth to the next)
		total += late * fall / (1.0 - fall);
	}
	double left = total;
	double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
	const double bin_seconds = max_seconds / BINS;
	for (int i = 0; i < BINS; i++) {
		if (left <= 0.0) {
			break;
		}
		const double y = 10.0 * Math::log(left / total) / Math::log(10.0);
		if (y <= -5.0 && y >= -25.0) {
			const double x = i * bin_seconds;
			n += 1;
			sx += x;
			sy += y;
			sxx += x * x;
			sxy += x * y;
		}
		left -= p_bins[i];
	}
	if (n < 2) {
		return 0.1f;
	}
	const double slope = (n * sxy - sx * sy) / MAX(n * sxx - sx * sx, 1e-12);
	return slope < -1e-3 ? float(CLAMP(-60.0 / slope, 0.05, 20.0)) : 20.0f;
}

void SoundTracer::trace_paths(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, Room &r_room) {
	ERR_FAIL_COND_MSG(p_sources.size() > MAX_SOURCES, vformat("Traced sound takes at most %d sounds.", MAX_SOURCES));
	if (sound_materials.is_empty()) {
		sound_materials.push_back(SoundMaterial());
		dirty = true;
	}
	const bool hardware = is_hardware_used();
	if (dirty) {
		const uint64_t start = OS::get_singleton()->get_ticks_usec();
		if (hardware) {
			_gpu_upload();
		} else {
			_cpu_build();
		}
		dirty = false;
		last_setup_ms = (OS::get_singleton()->get_ticks_usec() - start) / 1000.0;
	}
	r_paths.clear();
	r_paths.resize(p_sources.size());
	seed++;
	float bins[BINS * 3] = {};
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	if (hardware) {
		_gpu_trace(p_listener, p_sources, r_paths, bins, r_room.mean_path);
	} else {
		_cpu_trace(p_listener, p_sources, r_paths, bins, r_room.mean_path);
	}
	last_ms = (OS::get_singleton()->get_ticks_usec() - start) / 1000.0;
	for (int k = 0; k < 3; k++) {
		r_room.decay[k] = _decay_of(&bins[k * BINS]);
	}
	for (uint32_t i = 0; i < p_sources.size(); i++) {
		_resolve(p_listener, p_sources[i], r_paths[i]);
	}
}

Dictionary SoundTracer::trace(const Vector3 &p_listener, const PackedVector3Array &p_sources, float p_radius) {
	LocalVector<Source> list;
	for (const Vector3 &p : p_sources) {
		Source s;
		s.position = p;
		s.radius = p_radius;
		list.push_back(s);
	}
	LocalVector<Path> paths;
	Room room;
	trace_paths(p_listener, list, paths, room);
	Array out;
	for (const Path &p : paths) {
		Dictionary d;
		d["distance"] = p.distance;
		d["visible"] = p.visible;
		d["transmission"] = Vector3(p.transmission[0], p.transmission[1], p.transmission[2]);
		d["bend_length"] = p.bend_length;
		d["bend"] = p.bend;
		d["echo"] = Vector3(p.echo[0], p.echo[1], p.echo[2]);
		d["first_echo"] = p.first_echo;
		d["gain"] = Vector3(p.gain[0], p.gain[1], p.gain[2]);
		d["heard_length"] = p.heard_length;
		d["heard_direction"] = p.heard_direction;
		out.push_back(d);
	}
	Dictionary result;
	result["sounds"] = out;
	result["decay"] = Vector3(room.decay[0], room.decay[1], room.decay[2]);
	result["mean_path"] = room.mean_path;
	result["hardware"] = is_hardware_used();
	result["ms"] = last_ms;
	result["setup_ms"] = last_setup_ms;
	return result;
}

void SoundTracer::set_setting(const StringName &p_name, float p_value) {
	if (p_name == SNAME("rays")) {
		rays = p_value;
	} else if (p_name == SNAME("bounces")) {
		bounces = p_value;
	} else if (p_name == SNAME("shade_count")) {
		shade_count = p_value;
	} else if (p_name == SNAME("bend_count")) {
		bend_count = p_value;
	} else if (p_name == SNAME("max_seconds")) {
		max_seconds = CLAMP(p_value, 0.1f, 10.0f);
	} else if (p_name == SNAME("speed")) {
		speed = MAX(p_value, 1.0f);
	} else {
		ERR_FAIL_MSG(vformat("SoundTracer has no setting \"%s\".", p_name));
	}
}

void SoundTracer::shutdown() {
	if (rd) {
		_gpu_free_scene();
		for (int i = 0; i < 3; i++) {
			rd->free_rid(shader[i]);
		}
		memdelete(rd);
		rd = nullptr;
	}
	gpu_tried = false;
	dirty = true;
}

void SoundTracer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_geometry", "faces", "face_materials"), &SoundTracer::set_geometry);
	ClassDB::bind_method(D_METHOD("clear_materials"), &SoundTracer::clear_materials);
	ClassDB::bind_method(D_METHOD("add_material", "absorption", "scattering", "transmission"), &SoundTracer::add_material);
	ClassDB::bind_method(D_METHOD("add_preset", "name"), &SoundTracer::add_preset);
	ClassDB::bind_method(D_METHOD("set_hardware", "enabled"), &SoundTracer::set_hardware);
	ClassDB::bind_method(D_METHOD("is_hardware_used"), &SoundTracer::is_hardware_used);
	ClassDB::bind_method(D_METHOD("set_setting", "name", "value"), &SoundTracer::set_setting);
	ClassDB::bind_method(D_METHOD("trace", "listener", "sources", "radius"), &SoundTracer::trace, DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("shutdown"), &SoundTracer::shutdown);
}

SoundTracer::SoundTracer() {}

SoundTracer::~SoundTracer() {
	_cpu_free();
	if (rd) {
		shutdown();
	}
}
