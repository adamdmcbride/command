/**************************************************************************/
/*  rt_sun_shadow.cpp                                                     */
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

#include "rt_sun_shadow.h"

#include "core/config/project_settings.h"
#include "core/io/resource.h"
#include "core/os/os.h"
#include "core/object/callable_mp.h"

#include "servers/rendering/renderer_rd/forward_clustered/render_raytracing.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server_globals.h"
#include "servers/rendering/rendering_server.h"

using namespace RendererRD;

RTSunShadow *RTSunShadow::alpha_singleton = nullptr;
bool RTSunShadow::build_refused = false;

bool RTSunShadow::is_supported() {
	RenderingDevice *rd = RD::get_singleton();
	return rd != nullptr && !build_refused && rd->has_feature(RD::SUPPORTS_RAY_QUERY);
}

RTSunShadow::RTSunShadow(bool p_sky_array) {
	sky_array = p_sky_array;
	if (!is_supported()) {
		return;
	}
	Vector<String> modes;
	modes.push_back("");
	// RT-FAST: 0 opaque rays (Metal intersector), 1 the same as intersection_query, 2 debug heatmap.
	// RT-DENOISE: 3 and 4 trace one ray for 2 or 4 pixels a frame (opaque rays; GODOT-28 merge).
	Vector<String> trace_modes;
	trace_modes.push_back("");
	trace_modes.push_back("\n#define RT_QUERY_LOOP\n");
	trace_modes.push_back("\n#define RT_HEATMAP\n");
	trace_modes.push_back("\n#define MODE_CHECKERBOARD\n");
	trace_modes.push_back("\n#define MODE_QUARTER\n");
	shader.initialize(trace_modes);
	shader_version = shader.version_create();
	RID s = shader.version_get_shader(shader_version, 0);
	ERR_FAIL_COND_MSG(s.is_null(), "Ray-traced sun shadow: the shader did not compile.");
	pipeline = RD::get_singleton()->compute_pipeline_create(s);
	RID sq = shader.version_get_shader(shader_version, 1);
	if (sq.is_valid()) {
		pipeline_query = RD::get_singleton()->compute_pipeline_create(sq);
	}
	RID sh = shader.version_get_shader(shader_version, 2);
	if (sh.is_valid()) {
		pipeline_heatmap = RD::get_singleton()->compute_pipeline_create(sh);
	}
	for (int i = 0; i < 2; i++) {
		RID sparse = shader.version_get_shader(shader_version, 3 + i);
		if (sparse.is_valid()) {
			sparse_pipelines[i] = RD::get_singleton()->compute_pipeline_create(sparse);
		}
	}
	filter_shader.initialize(modes);
	filter_version = filter_shader.version_create();
	RID fs = filter_shader.version_get_shader(filter_version, 0);
	ERR_FAIL_COND_MSG(fs.is_null(), "Ray-traced sun shadow: the filter shader did not compile.");
	filter_pipeline = RD::get_singleton()->compute_pipeline_create(fs);
	temporal_shader.initialize(modes);
	temporal_version = temporal_shader.version_create();
	RID ts = temporal_shader.version_get_shader(temporal_version, 0);
	if (ts.is_valid()) {
		temporal_pipeline = RD::get_singleton()->compute_pipeline_create(ts);
	}
	initialized = pipeline.is_valid() && filter_pipeline.is_valid();
	if (initialized) {
		alpha_singleton = this;
	}

	Vector<String> ao_modes;
	ao_modes.push_back("\n#define MODE_TRACE\n");
	ao_modes.push_back("\n#define MODE_FILTER\n");
	ao_modes.push_back("\n#define MODE_TRACE\n#define RT_QUERY_LOOP\n");
	Vector<String> traced_ao_modes = ao_modes;
	traced_ao_modes.push_back("\n#define MODE_TEMPORAL\n"); // R-0434
	ao_shader.initialize(traced_ao_modes);
	ao_version = ao_shader.version_create();
	RID ao_trace = ao_shader.version_get_shader(ao_version, 0);
	RID ao_filter = ao_shader.version_get_shader(ao_version, 1);
	if (ao_trace.is_valid() && ao_filter.is_valid()) {
		ao_trace_pipeline = RD::get_singleton()->compute_pipeline_create(ao_trace);
		ao_filter_pipeline = RD::get_singleton()->compute_pipeline_create(ao_filter);
	}
	RID ao_trace_query = ao_shader.version_get_shader(ao_version, 2);
	if (ao_trace_query.is_valid()) {
		ao_trace_query_pipeline = RD::get_singleton()->compute_pipeline_create(ao_trace_query);
	}
	RID ao_temporal = ao_shader.version_get_shader(ao_version, 3);
	if (ao_temporal.is_valid()) {
		ao_temporal_pipeline = RD::get_singleton()->compute_pipeline_create(ao_temporal);
	}
	ao_initialized = initialized && ao_trace_pipeline.is_valid() && ao_filter_pipeline.is_valid();

	// rt-aorefl's local-light shadows: trace and filter only (their rays are opaque, so Metal takes its
	// intersector without a query-loop variant).
	Vector<String> local_modes;
	local_modes.push_back("\n#define MODE_TRACE\n");
	local_modes.push_back("\n#define MODE_FILTER\n");
	local_shader.initialize(local_modes);
	local_version = local_shader.version_create();
	RID local_trace = local_shader.version_get_shader(local_version, 0);
	RID local_filter = local_shader.version_get_shader(local_version, 1);
	if (initialized && local_trace.is_valid() && local_filter.is_valid()) {
		local_trace_pipeline = RD::get_singleton()->compute_pipeline_create(local_trace);
		local_filter_pipeline = RD::get_singleton()->compute_pipeline_create(local_filter);
	}

	// R-0434: 0 trace (opaque rays), 1 the same through intersection_query, 2 temporal, 3 resolve. The sky's
	// radiance map is an array where the sky keeps its roughness levels in layers (sky.cpp's choice).
	Vector<String> refl_modes;
	refl_modes.push_back("\n#define MODE_TRACE\n");
	refl_modes.push_back("\n#define MODE_TRACE\n#define RT_QUERY_LOOP\n");
	refl_modes.push_back("\n#define MODE_TEMPORAL\n");
	refl_modes.push_back("\n#define MODE_RESOLVE\n");
	reflections_shader.initialize(refl_modes, sky_array ? "\n#define USE_RADIANCE_OCTMAP_ARRAY\n" : ""); // (sky_array: as the renderer made the sky)
	reflections_version = reflections_shader.version_create();
	RID refl = reflections_shader.version_get_shader(reflections_version, 0);
	RID refl_query = reflections_shader.version_get_shader(reflections_version, 1);
	RID refl_temporal = reflections_shader.version_get_shader(reflections_version, 2);
	RID refl_resolve = reflections_shader.version_get_shader(reflections_version, 3);
	if (initialized && refl_query.is_valid()) {
		reflections_query_pipeline = RD::get_singleton()->compute_pipeline_create(refl_query);
	}
	if (initialized && refl_temporal.is_valid() && refl_resolve.is_valid()) {
		reflections_temporal_pipeline = RD::get_singleton()->compute_pipeline_create(refl_temporal);
		reflections_resolve_pipeline = RD::get_singleton()->compute_pipeline_create(refl_resolve);
	}
	if (initialized && refl.is_valid()) {
		reflections_pipeline = RD::get_singleton()->compute_pipeline_create(refl);
		reflections_ubo = RD::get_singleton()->uniform_buffer_create(sizeof(float) * REFLECTIONS_UBO_FLOATS);
		probe_shader.initialize(modes);
		probe_version = probe_shader.version_create();
		RID probe = probe_shader.version_get_shader(probe_version, 0);
		if (probe.is_valid()) {
			probe_pipeline = RD::get_singleton()->compute_pipeline_create(probe);
		}
		Vector<uint8_t> white;
		white.resize(MAX_MATERIAL_SLOTS * 16);
		float *w = reinterpret_cast<float *>(white.ptrw());
		for (uint32_t i = 0; i < MAX_MATERIAL_SLOTS * 4; i++) {
			w[i] = 1.0f;
		}
		material_average_buffer = RD::get_singleton()->storage_buffer_create(white.size(), white);
	}

	// RT-VOL: the volumes' shadow and the water's refraction and caustics.
	{
		Vector<String> volume_modes;
		volume_modes.push_back("");
		volume_modes.push_back("\n#define MODE_GRID\n");
		volume_shader.initialize(volume_modes);
		volume_version = volume_shader.version_create();
		RID vs = volume_shader.version_get_shader(volume_version, 0);
		if (initialized && vs.is_valid()) {
			volume_pipeline = RD::get_singleton()->compute_pipeline_create(vs);
		}
		RID vg = volume_shader.version_get_shader(volume_version, 1);
		if (initialized && vg.is_valid()) {
			volume_grid_pipeline = RD::get_singleton()->compute_pipeline_create(vg);
		}
		// Command R-0466 #3: the smoke's shadow.
		smoke_shader.initialize({ "" });
		smoke_version = smoke_shader.version_create();
		RID vsmoke = smoke_shader.version_get_shader(smoke_version, 0);
		if (initialized && vsmoke.is_valid()) {
			smoke_pipeline = RD::get_singleton()->compute_pipeline_create(vsmoke);
		}
		Vector<String> water_modes;
		const String sky_define = sky_array ? "\n#define USE_RADIANCE_OCTMAP_ARRAY\n" : "";
		water_modes.push_back("\n#define MODE_REFRACT\n" + sky_define);
		water_modes.push_back("\n#define MODE_CAUSTICS\n");
		water_modes.push_back("\n#define MODE_GLASS\n" + sky_define); // (Command R-0466 #4)
		hits_supported = initialized && RD::get_singleton()->has_feature(RD::SUPPORTS_BUFFER_DEVICE_ADDRESS);
		if (hits_supported) {
			hit_textures.initialize(RD::get_singleton());
		}
		water_shader.initialize(water_modes);
		water_version = water_shader.version_create();
		RID wr = water_shader.version_get_shader(water_version, 0);
		RID wc = water_shader.version_get_shader(water_version, 1);
		RID wg = water_shader.version_get_shader(water_version, 2);
		if (initialized && wg.is_valid()) {
			glass_pipeline = RD::get_singleton()->compute_pipeline_create(wg);
		}
		if (initialized && wr.is_valid() && wc.is_valid()) {
			water_refract_pipeline = RD::get_singleton()->compute_pipeline_create(wr);
			water_caustics_pipeline = RD::get_singleton()->compute_pipeline_create(wc);
			for (int i = 0; i < 2; i++) {
				water_ubo[i] = RD::get_singleton()->uniform_buffer_create(sizeof(float) * WATER_DATA_FLOATS);
			}
		}
	}

	// A TLAS exists from the start (the scene shader binds it for transparent surfaces): one
	// triangle far below everything until the first frame with casters rebuilds it.
	if (initialized) {
		RenderingDevice *rd = RD::get_singleton();
		const float tri[9] = { 0, -1e7, 0, 1, -1e7, 0, 0, -1e7, 1 };
		Vector<uint8_t> bytes;
		bytes.resize(sizeof(tri));
		memcpy(bytes.ptrw(), tri, sizeof(tri));
		empty_vertices = rd->vertex_buffer_create(bytes.size(), bytes, RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
		RD::AccelerationStructureGeometry geom;
		geom.flags = RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
		geom.geometry.triangles = {};
		geom.geometry.triangles.vertex_buffer = empty_vertices;
		geom.geometry.triangles.vertex_stride = 12;
		geom.geometry.triangles.vertex_count = 3;
		geom.geometry.triangles.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
		empty_blas = rd->blas_create({ &geom, 1 }, RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
		rd->blas_build(empty_blas);
		tlas_capacity = 1024;
		tlas = rd->tlas_create(tlas_capacity, RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		rd->tlas_set_ray_queries_only(tlas);
		RD::AccelerationStructureInstance inst;
		inst.blas = empty_blas;
		if (rd->tlas_build(tlas, Span<RD::AccelerationStructureInstance>(&inst, 1)) != OK) {
			// (nothing is traced, or bound, on a card that refuses the structure)
			ERR_PRINT("The traced sun's acceleration structure was not built: no ray queries.");
			initialized = false;
			ao_initialized = false;
			build_refused = true;
			rd->free_rid(tlas);
			tlas = RID();
		}

		// RT-VOL: the puffs' hull, a regular icosahedron whose inscribed sphere is the unit sphere (its corners
		// at 1.258), not opaque, so the volume rays see each puff as candidate hits.
		if (volume_pipeline.is_valid()) {
			const float phi = 1.6180339887f;
			const float corner = 1.2584085723f / Math::sqrt(1.0f + phi * phi);
			const Vector3 v[12] = {
				Vector3(-1, phi, 0), Vector3(1, phi, 0), Vector3(-1, -phi, 0), Vector3(1, -phi, 0),
				Vector3(0, -1, phi), Vector3(0, 1, phi), Vector3(0, -1, -phi), Vector3(0, 1, -phi),
				Vector3(phi, 0, -1), Vector3(phi, 0, 1), Vector3(-phi, 0, -1), Vector3(-phi, 0, 1)
			};
			const int f[60] = { 0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
				3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1 };
			Vector<uint8_t> hull;
			hull.resize(60 * 3 * sizeof(float));
			float *w = (float *)hull.ptrw();
			for (int i = 0; i < 60; i++) {
				Vector3 p = v[f[i]] * corner;
				w[i * 3 + 0] = p.x;
				w[i * 3 + 1] = p.y;
				w[i * 3 + 2] = p.z;
			}
			volume_vertices = rd->vertex_buffer_create(hull.size(), hull, RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
			RD::AccelerationStructureGeometry vgeom;
			vgeom.geometry.triangles = {};
			vgeom.geometry.triangles.vertex_buffer = volume_vertices;
			vgeom.geometry.triangles.vertex_stride = 12;
			vgeom.geometry.triangles.vertex_count = 60;
			vgeom.geometry.triangles.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
			volume_blas = rd->blas_create({ &vgeom, 1 }, RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
			rd->blas_build(volume_blas);
		}

		// Command R-0466 #3: the smoke's quads, one acceleration structure of MAX_SMOKE of them; those past a frame's
		// count are left at zero (no area: never crossed), so the structure's size never changes (NVIDIA's fork
		// collapses dead particles the same way, multimesh_merge.glsl).
		if (smoke_pipeline.is_valid()) {
			Vector<uint8_t> corners;
			corners.resize(MAX_SMOKE * 6 * 3 * sizeof(float));
			memset(corners.ptrw(), 0, corners.size());
			smoke_vertices = rd->vertex_buffer_create(corners.size(), corners, RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
			RD::AccelerationStructureGeometry sgeom;
			sgeom.geometry.triangles = {};
			sgeom.geometry.triangles.vertex_buffer = smoke_vertices;
			sgeom.geometry.triangles.vertex_stride = 12;
			sgeom.geometry.triangles.vertex_count = MAX_SMOKE * 6;
			sgeom.geometry.triangles.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
			smoke_blas = rd->blas_create({ &sgeom, 1 }, RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
			smoke_buffer = rd->storage_buffer_create(MAX_SMOKE * 16 * sizeof(float));
		}
	}
}

RTSunShadow::~RTSunShadow() {
	RenderingDevice *rd = RD::get_singleton();
	if (alpha_singleton == this) {
		alpha_singleton = nullptr;
	}
	_alpha_clear();
	if (motion_buffer.is_valid()) {
		rd->free_rid(motion_buffer);
	}
	for (KeyValue<void *, BLASEntry> &e : blas_cache) {
		if (rd->acceleration_structure_is_valid(e.value.blas)) {
			rd->free_rid(e.value.blas);
		}
	}
	if (tlas.is_valid()) {
		rd->free_rid(tlas);
	}
	if (empty_vertices.is_valid()) {
		rd->free_rid(empty_vertices); // Frees empty_blas with it.
	}
	if (shader_version.is_valid()) {
		shader.version_free(shader_version);
	}
	if (filter_version.is_valid()) {
		filter_shader.version_free(filter_version);
	}
	if (temporal_version.is_valid()) {
		temporal_shader.version_free(temporal_version);
	}
	if (ao_version.is_valid()) {
		ao_shader.version_free(ao_version);
	}
	if (local_version.is_valid()) {
		local_shader.version_free(local_version);
	}
	if (reflections_ubo.is_valid()) {
		rd->free_rid(reflections_ubo);
	}
	if (instance_albedo_buffer.is_valid()) {
		rd->free_rid(instance_albedo_buffer);
	}
	if (material_average_buffer.is_valid()) {
		rd->free_rid(material_average_buffer);
	}
	if (probe_version.is_valid()) {
		probe_shader.version_free(probe_version);
	}
	if (reflections_version.is_valid()) {
		reflections_shader.version_free(reflections_version);
	}
	if (volume_tlas.is_valid()) {
		rd->free_rid(volume_tlas);
	}
	hit_textures.clear();
	for (RID rid : { smoke_tlas, glass_tlas, thin_buffer, glass_buffer, glass_ubo, hit_table_buffer, hit_instance_buffer }) {
		if (rid.is_valid()) {
			rd->free_rid(rid);
		}
	}
	if (smoke_vertices.is_valid()) {
		rd->free_rid(smoke_vertices); // Frees smoke_blas with it.
	}
	if (smoke_buffer.is_valid()) {
		rd->free_rid(smoke_buffer);
	}
	if (volume_vertices.is_valid()) {
		rd->free_rid(volume_vertices); // Frees volume_blas with it.
	}
	if (puff_buffer.is_valid()) {
		rd->free_rid(puff_buffer);
	}
	if (grid_buffer.is_valid()) {
		rd->free_rid(grid_buffer);
	}
	if (smoke_version.is_valid()) {
		smoke_shader.version_free(smoke_version);
	}
	if (volume_version.is_valid()) {
		volume_shader.version_free(volume_version);
	}
	for (int i = 0; i < 2; i++) {
		if (water_ubo[i].is_valid()) {
			rd->free_rid(water_ubo[i]);
		}
	}
	if (lens_tiles.is_valid()) {
		rd->free_rid(lens_tiles);
	}
	if (water_version.is_valid()) {
		water_shader.version_free(water_version);
		if (no_mirror.is_valid()) {
			RD::get_singleton()->free_rid(no_mirror);
		}
	}
}

void RTSunShadow::_clear_blas_cache() {
	RenderingDevice *rd = RD::get_singleton();
	for (KeyValue<void *, BLASEntry> &e : blas_cache) {
		if (rd->acceleration_structure_is_valid(e.value.blas)) {
			rd->free_rid(e.value.blas);
		}
	}
	blas_cache.clear();
	for (KeyValue<RID, DeformedEntry> &e : deformed_cache) {
		if (rd->acceleration_structure_is_valid(e.value.blas)) {
			rd->free_rid(e.value.blas);
		}
	}
	deformed_cache.clear();
	deformed_builds.clear();
	deformed_refits.clear();
	compact_queue.clear();
	_clear_slots(); // They point at the freed structures.
	structures_changed = true;
}

void RTSunShadow::begin_scene(uint64_t p_frame) {
	frame = p_frame;
	instances.clear();
	next_hit_surface = 0;
	if (hits_supported && wants_hits()) {
		const uint64_t before = hit_textures.get_version();
		hit_textures.begin_frame();
		if (hit_textures.get_version() != before) {
			hits_redo_before = frame; // (a texture is gone, and its place may be given again)
		}
	}
	stats = Stats();

	// Static casters' BLASes: build hint (0 trace speed, 1 memory, 2 none) and compaction. See docs/RT_3_METAL_FEATURES.md.
	const int preference = GLOBAL_GET_CACHED(int, "rendering/raytracing/blas_build_preference");
	BitField<RD::AccelerationStructureFlagBits> flags = {};
	if (preference == 0) {
		flags.set_flag(RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
	} else if (preference == 1) {
		flags.set_flag(RD::ACCELERATION_STRUCTURE_LOW_MEMORY_BIT);
	}
	const bool compact = GLOBAL_GET_CACHED(bool, "rendering/raytracing/blas_compaction");
	if (compact) {
		flags.set_flag(RD::ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT);
	}
	// RT-REVISIT-B: rendering/raytracing/blas_lod > 0 builds the casters' BLASes from that mesh LOD (smaller trees
	// for rays on the shader cores, M1 and M2).
	const uint32_t lod = uint32_t(MAX(0, GLOBAL_GET_CACHED(int, "rendering/raytracing/blas_lod")));
	if (flags != blas_flags || compact != compaction || lod != blas_lod) {
		_clear_blas_cache();
		blas_lod = lod;
		blas_flags = flags;
		compaction = compact;
	}
	const bool refit = GLOBAL_GET_CACHED(bool, "rendering/raytracing/tlas_refit");
	const int tlas_preference = GLOBAL_GET_CACHED(int, "rendering/raytracing/tlas_build_preference");
	// Stable slots refit with other casters in a slot, which Metal allows (checked by tracing against a fresh build);
	// other drivers keep building (untested there: Vulkan and D3D12 may allow it too).
	const bool slots = GLOBAL_GET_CACHED(bool, "rendering/raytracing/tlas_stable_slots") && RD::get_singleton()->get_device_api_name() == "Metal";
	if ((refit != tlas_refit || tlas_preference != tlas_build_preference || slots != slots_enabled) && initialized) {
		tlas_refit = refit;
		tlas_build_preference = tlas_preference;
		slots_enabled = slots;
		_clear_slots();
		if (tlas.is_valid()) {
			RD::get_singleton()->free_rid(tlas);
			tlas = RID();
		}
		structures_changed = true;
	}

	if ((frame % 120) == 0) {
		_prune();
	}

	// Compact BLASes once the GPU has finished their builds (ERR_BUSY until then). The TLAS is built after this.
	if (compaction && !compact_queue.is_empty()) {
		RenderingDevice *rd = RD::get_singleton();
		uint32_t done = 0;
		for (uint32_t i = 0; i < compact_queue.size() && done < 256;) {
			BLASEntry *e = blas_cache.getptr(compact_queue[i]);
			// (a freed mesh frees its BLAS with its vertex buffer: nothing to compact)
			Error err = e && rd->acceleration_structure_is_valid(e->blas) ? rd->blas_compact(e->blas) : ERR_DOES_NOT_EXIST;
			if (err == ERR_BUSY) {
				i++;
				continue;
			}
			if (err == OK && e) {
				e->compacted = true;
				stats.blas_compacted++;
				structures_changed = true; // The TLAS points at the old structure.
			}
			if (e) {
				e->compact_pending = false;
			}
			compact_queue.remove_at_unordered(i);
			done++;
		}
	}
}

void RTSunShadow::get_blas_memory(uint64_t &r_structures, uint64_t &r_scratch, uint32_t &r_compacted) const {
	RenderingDevice *rd = RD::get_singleton();
	r_structures = 0;
	r_scratch = 0;
	r_compacted = 0;
	for (const KeyValue<void *, BLASEntry> &e : blas_cache) {
		if (!rd->acceleration_structure_is_valid(e.value.blas)) {
			continue;
		}
		uint64_t s = rd->acceleration_structure_get_size(e.value.blas);
		r_structures += s;
		r_scratch += rd->acceleration_structure_get_size(e.value.blas, true) - s;
		r_compacted += e.value.compacted ? 1 : 0;
	}
}

RID RTSunShadow::get_surface_blas(void *p_surface, Transform3D &r_decompress) {
	if (!initialized) {
		return RID();
	}
	RenderingDevice *rd = RD::get_singleton();
	MeshStorage::RTSurfaceGeometry g;
	if (!MeshStorage::get_singleton()->mesh_surface_get_rt_geometry(p_surface, g, blas_lod)) {
		stats.skipped_surfaces++;
		return RID();
	}

	BLASEntry *e = blas_cache.getptr(p_surface);
	// A freed mesh frees its BLAS with its vertex buffer; a reused surface pointer has another buffer.
	if (e && (e->vertex_buffer != g.vertex_buffer || !rd->acceleration_structure_is_valid(e->blas))) {
		if (rd->acceleration_structure_is_valid(e->blas)) {
			rd->free_rid(e->blas);
		}
		blas_cache.erase(p_surface);
		e = nullptr;
		structures_changed = true;
	}
	if (!e) {
		RD::AccelerationStructureGeometry geom;
		geom.flags = RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
		geom.geometry.triangles = {};
		geom.geometry.triangles.vertex_buffer = g.vertex_buffer;
		geom.geometry.triangles.vertex_stride = g.vertex_stride;
		geom.geometry.triangles.vertex_count = g.vertex_count;
		geom.geometry.triangles.vertex_format = g.vertex_format;
		if (g.index_buffer.is_valid() && g.index_count >= 3) {
			geom.geometry.triangles.index_buffer = g.index_buffer;
			geom.geometry.triangles.index_count = g.index_count - g.index_count % 3;
		} else if (g.vertex_count % 3 != 0) {
			stats.skipped_surfaces++;
			return RID();
		}
		RID blas = rd->blas_create({ &geom, 1 }, blas_flags);
		if (blas.is_null() || rd->blas_build(blas) != OK) {
			stats.skipped_surfaces++;
			return RID();
		}
		stats.blas_built++;
		structures_changed = true;
		BLASEntry entry;
		entry.blas = blas;
		entry.vertex_buffer = g.vertex_buffer;
		entry.decompress = g.decompress;
		entry.compact_pending = compaction;
		e = &blas_cache.insert(p_surface, entry)->value;
		if (compaction) {
			compact_queue.push_back(p_surface);
		}
	}
	e->last_used = frame;
	r_decompress = e->decompress;
	return e->blas;
}

RID RTSunShadow::get_deformed_blas(void *p_surface, RID p_vertex_buffer, uint64_t p_change) {
	MeshStorage::RTSurfaceGeometry g;
	if (!initialized || !MeshStorage::get_singleton()->mesh_surface_get_rt_geometry(p_surface, g) || g.vertex_format != RD::DATA_FORMAT_R32G32B32_SFLOAT) {
		stats.skipped_surfaces++;
		return RID();
	}
	RenderingDevice *rd = RD::get_singleton();
	DeformedEntry *e = deformed_cache.getptr(p_vertex_buffer);
	if (e && !rd->acceleration_structure_is_valid(e->blas)) {
		deformed_cache.erase(p_vertex_buffer);
		e = nullptr;
	}
	if (!e) {
		RD::AccelerationStructureGeometry geom;
		geom.flags = RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
		geom.geometry.triangles = {};
		geom.geometry.triangles.vertex_buffer = p_vertex_buffer;
		geom.geometry.triangles.vertex_stride = g.vertex_stride;
		geom.geometry.triangles.vertex_count = g.vertex_count;
		geom.geometry.triangles.vertex_format = g.vertex_format;
		if (g.index_buffer.is_valid() && g.index_count >= 3) {
			geom.geometry.triangles.index_buffer = g.index_buffer;
			geom.geometry.triangles.index_count = g.index_count - g.index_count % 3;
		} else if (g.vertex_count % 3 != 0) {
			stats.skipped_surfaces++;
			return RID();
		}
		DeformedEntry entry;
		entry.blas = rd->blas_create({ &geom, 1 }, RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT | RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		if (entry.blas.is_null()) {
			stats.skipped_surfaces++;
			return RID();
		}
		entry.change = p_change;
		// (a crowd made in one frame does not build again in one frame)
		entry.refits = hash_murmur3_one_64(p_vertex_buffer.get_id()) % (DEFORMED_REFITS / 2);
		e = &deformed_cache.insert(p_vertex_buffer, entry)->value;
		deformed_builds.push_back(e->blas);
		stats.blas_built++;
	} else if (e->change != p_change) {
		e->change = p_change;
		if (++e->refits > DEFORMED_REFITS) {
			e->refits = 0;
			deformed_builds.push_back(e->blas);
		} else {
			deformed_refits.push_back(e->blas);
		}
	}
	e->last_used = frame;
	return e->blas;
}

void RTSunShadow::_deformed_build() {
	if (deformed_builds.is_empty() && deformed_refits.is_empty()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	// All at once, sharing the scratch memory; the barriers round them cover the skinning before and the TLAS after.
	rd->acceleration_structure_build_batch(deformed_builds, deformed_refits, {});
	rd->untracked_barrier();
	deformed_builds.clear();
	deformed_refits.clear();
	structures_changed = true;
}

// Opaque casters are forced opaque; alpha-cut ones forced non-opaque (sun rays test them; AO and reflection rays,
// opaque, take them whole). The custom index (24 bits) holds two things (GODOT-28, merging RT-FAST and RT-AOREFL):
// bits 0-11 an alpha-cut caster's record plus one (0: opaque), bits 12-23 the index of its material's albedo for
// shading reflection hits (0: none, mid grey). Both are fixed per surface, so a kept TLAS stays right.
static _FORCE_INLINE_ void _caster_instance(RD::AccelerationStructureInstance &r_inst, int p_alpha_record, uint32_t p_albedo_index) {
	if (p_alpha_record >= int(RTSunShadow::MAX_ALPHA_RECORD_ID)) {
		p_alpha_record = -1; // Past the custom index's field: traced solid.
	}
	r_inst.flags = (p_alpha_record >= 0 ? RD::ACCELERATION_STRUCTURE_INSTANCE_FORCE_NO_OPAQUE_BIT : RD::ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE_BIT) | RD::ACCELERATION_STRUCTURE_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT;
	r_inst.id = (p_alpha_record >= 0 ? uint32_t(p_alpha_record) + 1u : 0u) | (MIN(p_albedo_index, RTSunShadow::MAX_ALBEDO_INDEX - 1u) << 12);
}

// Whether a caster's place can be in the ray scene, which must never hold one that cannot be inverted (a Metal refit
// with them loses others, see _empty_slot()): one scaled flat along an axis gets a little thickness there; one scaled
// to a line or a point cannot be seen and stays out.
static _FORCE_INLINE_ bool _traceable(Transform3D &r_place) {
	if (likely(Math::abs(r_place.basis.determinant()) > 1e-9f * r_place.basis.get_column(0).length() * r_place.basis.get_column(1).length() * r_place.basis.get_column(2).length())) {
		return true;
	}
	for (int i = 0; i < 3; i++) {
		const Vector3 a = r_place.basis.get_column((i + 1) % 3);
		const Vector3 b = r_place.basis.get_column((i + 2) % 3);
		const Vector3 across = a.cross(b);
		if (r_place.basis.get_column(i) == Vector3() && across != Vector3()) {
			r_place.basis.set_column(i, across.normalized() * (MIN(a.length(), b.length()) * 1e-3f));
			return true;
		}
	}
	return false;
}

void RTSunShadow::add_instance(RID p_blas, const Transform3D &p_transform, uint32_t p_mask, int p_alpha_record, uint32_t p_albedo_index) {
	RD::AccelerationStructureInstance inst;
	inst.transform = p_transform;
	if (!_traceable(inst.transform)) {
		return;
	}
	inst.blas = p_blas;
	inst.mask = p_mask;
	_caster_instance(inst, p_alpha_record, p_albedo_index);
	if (hit_of_instance.size() != instances.size() + 1) {
		hit_of_instance.resize(instances.size() + 1);
	}
	hit_of_instance[instances.size()] = next_hit_surface;
	hit_instances_dirty = true;
	instances.push_back(inst);
}

void RTSunShadow::_alpha_clear() {
	RenderingDevice *rd = RD::get_singleton();
	if (alpha_records_buffer.is_valid()) {
		rd->free_rid(alpha_records_buffer);
	}
	if (alpha_geometry_buffer.is_valid()) {
		rd->free_rid(alpha_geometry_buffer);
	}
	alpha_records_buffer = RID();
	alpha_geometry_buffer = RID();
	alpha_records_capacity = 0;
	alpha_geometry_capacity = 0;
	alpha_entries.clear();
	alpha_records.clear();
	alpha_geometry.clear();
	alpha_textures.clear();
	alpha_dirty = true;
	alpha_generation++;
}

void RTSunShadow::_alpha_readback(const Vector<uint8_t> &p_data, int64_t p_surface, int p_kind, int64_t p_generation) {
	RTSunShadow *self = alpha_singleton;
	if (self == nullptr || uint64_t(p_generation) != self->alpha_generation) {
		return;
	}
	AlphaEntry *e = self->alpha_entries.getptr((void *)(uintptr_t)p_surface);
	if (e == nullptr || e->failed || e->record >= 0) {
		return;
	}
	(p_kind == 0 ? e->attributes : e->indices) = p_data;
	e->arrived |= p_kind == 0 ? 1u : 2u;
	if (e->arrived == 3u) {
		self->_alpha_finish((void *)(uintptr_t)p_surface, *e);
	}
}

void RTSunShadow::_alpha_finish(void *p_surface, AlphaEntry &p_entry) {
	uint32_t offsets[RSE::ARRAY_MAX];
	uint32_t vertex_size = 0, normal_size = 0, attribute_size = 0, skin_size = 0;
	RenderingServer::get_singleton()->mesh_surface_make_offsets_from_format(p_entry.format, p_entry.vertex_count, p_entry.index_count, offsets, vertex_size, normal_size, attribute_size, skin_size);
	const bool compressed = p_entry.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES;
	const uint32_t index_size = p_entry.index_count > 0 ? p_entry.indices.size() / p_entry.index_count : 0;
	if (attribute_size == 0 || uint64_t(attribute_size) * p_entry.vertex_count > uint64_t(p_entry.attributes.size()) || (index_size != 2 && index_size != 4)) {
		p_entry.failed = true;
		p_entry.attributes.clear();
		p_entry.indices.clear();
		return;
	}
	const uint32_t uv_base = alpha_geometry.size();
	alpha_geometry.resize(uv_base + p_entry.vertex_count * 2);
	const uint8_t *a = p_entry.attributes.ptr();
	const bool scaled = compressed && !Vector2(p_entry.uv_scale.x, p_entry.uv_scale.y).is_zero_approx();
	for (uint32_t v = 0; v < p_entry.vertex_count; v++) {
		const uint8_t *at = a + v * attribute_size + offsets[RSE::ARRAY_TEX_UV];
		Vector2 uv;
		if (compressed) {
			uint16_t q[2];
			memcpy(q, at, 4);
			uv = Vector2(q[0] / 65535.0f, q[1] / 65535.0f);
			if (scaled) {
				uv = (uv - Vector2(0.5f, 0.5f)) * Vector2(p_entry.uv_scale.x, p_entry.uv_scale.y);
			}
		} else {
			memcpy(&uv, at, 8);
		}
		memcpy(&alpha_geometry[uv_base + v * 2], &uv, 8);
	}
	const uint32_t triangles = p_entry.index_count / 3;
	const uint32_t index_base = alpha_geometry.size();
	alpha_geometry.resize(index_base + triangles * 3);
	const uint8_t *ix = p_entry.indices.ptr();
	for (uint32_t i = 0; i < triangles * 3; i++) {
		uint32_t value;
		if (index_size == 2) {
			uint16_t q;
			memcpy(&q, ix + i * 2, 2);
			value = q;
		} else {
			memcpy(&value, ix + i * 4, 4);
		}
		alpha_geometry[index_base + i] = MIN(value, p_entry.vertex_count - 1);
	}
	p_entry.attributes.clear();
	p_entry.indices.clear();
	AlphaRecordGPU r = {};
	r.uv_base = uv_base;
	r.index_base = index_base;
	p_entry.record = alpha_records.size();
	alpha_records.push_back(r);
	alpha_dirty = true;
	(void)p_surface;
}

int RTSunShadow::get_alpha_record(void *p_surface, RID p_texture, float p_threshold, const Vector2 &p_uv_mul, const Vector2 &p_uv_add) {
	if (!initialized || p_texture.is_null()) {
		return -1;
	}
	MeshStorage::RTSurfaceAttributes attributes;
	if (!MeshStorage::get_singleton()->mesh_surface_get_rt_attributes(p_surface, attributes)) {
		return -1;
	}
	AlphaEntry *e = alpha_entries.getptr(p_surface);
	if (e && e->vertex_buffer != attributes.vertex_buffer) {
		alpha_entries.erase(p_surface); // A reused surface pointer: another mesh (its old record stays unused).
		e = nullptr;
	}
	if (e == nullptr) {
		e = &alpha_entries.insert(p_surface, AlphaEntry())->value;
		e->vertex_buffer = attributes.vertex_buffer;
		e->format = attributes.format;
		e->vertex_count = attributes.vertex_count;
		e->index_count = attributes.index_count;
		e->uv_scale = attributes.uv_scale;
		e->requested = true;
		RenderingDevice *rd = RD::get_singleton();
		const int64_t key = int64_t(uintptr_t(p_surface));
		const int64_t generation = int64_t(alpha_generation);
		if (rd->buffer_get_data_async(attributes.attribute_buffer, callable_mp_static(&RTSunShadow::_alpha_readback).bind(key, 0, generation), 0, attributes.attribute_buffer_size) != OK ||
				rd->buffer_get_data_async(attributes.index_buffer, callable_mp_static(&RTSunShadow::_alpha_readback).bind(key, 1, generation), 0, attributes.index_buffer_size) != OK) {
			e->failed = true;
		}
	}
	if (e->failed || e->record < 0) {
		return -1;
	}
	int texture_index = alpha_textures.find(p_texture);
	if (texture_index < 0) {
		if (alpha_textures.size() >= 16) {
			return -1; // The shader's array is full: traced whole.
		}
		texture_index = alpha_textures.size();
		alpha_textures.push_back(p_texture);
	}
	AlphaRecordGPU &r = alpha_records[e->record];
	if (r.texture_index != uint32_t(texture_index) || r.threshold != p_threshold || r.uv_mul[0] != p_uv_mul.x || r.uv_mul[1] != p_uv_mul.y || r.uv_add[0] != p_uv_add.x || r.uv_add[1] != p_uv_add.y) {
		r.texture_index = texture_index;
		r.threshold = p_threshold;
		r.uv_mul[0] = p_uv_mul.x;
		r.uv_mul[1] = p_uv_mul.y;
		r.uv_add[0] = p_uv_add.x;
		r.uv_add[1] = p_uv_add.y;
		alpha_dirty = true;
	}
	return e->record;
}

void RTSunShadow::_alpha_upload() {
	if (!alpha_dirty && alpha_records_buffer.is_valid() && alpha_geometry_buffer.is_valid()) {
		return;
	}
	alpha_dirty = false;
	RenderingDevice *rd = RD::get_singleton();
	const uint32_t records_size = MAX(alpha_records.size(), 1u) * sizeof(AlphaRecordGPU);
	if (records_size > alpha_records_capacity) {
		if (alpha_records_buffer.is_valid()) {
			rd->free_rid(alpha_records_buffer);
		}
		alpha_records_capacity = MAX(Math::next_power_of_2(records_size), 1024u);
		alpha_records_buffer = rd->storage_buffer_create(alpha_records_capacity);
	}
	const uint32_t geometry_size = MAX(alpha_geometry.size(), 1u) * sizeof(uint32_t);
	if (geometry_size > alpha_geometry_capacity) {
		if (alpha_geometry_buffer.is_valid()) {
			rd->free_rid(alpha_geometry_buffer);
		}
		alpha_geometry_capacity = MAX(Math::next_power_of_2(geometry_size), 65536u);
		alpha_geometry_buffer = rd->storage_buffer_create(alpha_geometry_capacity);
		// The whole pool again: the new buffer is empty.
		if (!alpha_geometry.is_empty()) {
			rd->buffer_update(alpha_geometry_buffer, 0, alpha_geometry.size() * sizeof(uint32_t), alpha_geometry.ptr());
		}
	} else if (!alpha_geometry.is_empty()) {
		rd->buffer_update(alpha_geometry_buffer, 0, alpha_geometry.size() * sizeof(uint32_t), alpha_geometry.ptr());
	}
	if (!alpha_records.is_empty()) {
		rd->buffer_update(alpha_records_buffer, 0, alpha_records.size() * sizeof(AlphaRecordGPU), alpha_records.ptr());
	}
}

// The splitmix64 finalizer: a well-mixed 64-bit hash, so sums of them stay order-independent and unlikely to collide.
static _FORCE_INLINE_ uint64_t _mix64(uint64_t p_x) {
	p_x = (p_x ^ (p_x >> 30)) * 0xBF58476D1CE4E5B9ull;
	p_x = (p_x ^ (p_x >> 27)) * 0x94D049BB133111EBull;
	return p_x ^ (p_x >> 31);
}

RD::AccelerationStructureInstance RTSunShadow::_empty_slot(const Vector3 &p_at) const {
	// Next to no size where it last was (keeps the tree's boxes where they were), and no ray's mask matches it. Never no
	// size at all: a Metal refit (seen on an M5 Max) with instances that shrank to nothing loses others beside them, and
	// their shadows stay gone until the next full build. (empty_blas lies 1e7 down, so this puts it 1 below p_at.)
	RD::AccelerationStructureInstance inst;
	inst.transform = Transform3D(Basis::from_scale(Vector3(1e-7, 1e-7, 1e-7)), p_at);
	inst.blas = empty_blas;
	inst.mask = 0;
	inst.flags = RD::ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE_BIT | RD::ACCELERATION_STRUCTURE_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT;
	return inst;
}

void RTSunShadow::_clear_slots() {
	slot_groups.clear();
	slot_instances.clear();
	slot_motion.clear();
	slot_motion_frame.clear();
	slot_unknown_frame.clear();
	free_slots.clear();
	slots_live = 0;
	slots_handed_out = 0;
	slots_built_count = 0;
	slots_dirty = true;
	structures_changed = true;
}

void RTSunShadow::_release_slot(uint32_t p_slot) {
	slot_instances[p_slot] = _empty_slot(slot_instances[p_slot].transform.origin);
	free_slots.push_back(p_slot);
	slots_live--;
	slots_dirty = true;
}

const uint32_t *RTSunShadow::get_slots(uint64_t p_key, uint32_t p_count) {
	SlotGroup *g = slot_groups.getptr(p_key);
	if (g == nullptr) {
		g = &slot_groups.insert(p_key, SlotGroup())->value;
	}
	g->frame = frame;
	while (g->slots.size() > p_count) {
		_release_slot(g->slots[g->slots.size() - 1]);
		g->slots.resize(g->slots.size() - 1);
	}
	while (g->slots.size() < p_count) {
		uint32_t slot;
		if (!free_slots.is_empty()) {
			slot = free_slots[free_slots.size() - 1];
			free_slots.resize(free_slots.size() - 1);
		} else {
			slot = slot_instances.size();
			slot_instances.push_back(_empty_slot(Vector3()));
			slot_motion.push_back(Transform3D());
			slot_motion_frame.push_back(0);
			slot_unknown_frame.push_back(0);
		}
		slot_unknown_frame[slot] = frame;
		g->slots.push_back(slot);
		slots_live++;
		slots_handed_out++;
		slots_dirty = true;
	}
	return g->slots.ptr();
}

void RTSunShadow::set_slot(uint32_t p_slot, RID p_blas, const Transform3D &p_transform, uint32_t p_mask, int p_alpha_record, uint32_t p_albedo_index) {
	Transform3D place = p_transform;
	if (!_traceable(place)) {
		clear_slot(p_slot);
		return;
	}
	RD::AccelerationStructureInstance &inst = slot_instances[p_slot];
	if (hit_of_instance.size() <= p_slot) {
		const uint32_t from = hit_of_instance.size();
		hit_of_instance.resize(slot_instances.size());
		memset(hit_of_instance.ptr() + from, 0, (hit_of_instance.size() - from) * sizeof(uint32_t));
		hit_instances_dirty = true;
	}
	if (hit_of_instance[p_slot] != next_hit_surface) {
		hit_of_instance[p_slot] = next_hit_surface;
		hit_instances_dirty = true;
	}
	stats.instances++;
	RD::AccelerationStructureInstance want;
	_caster_instance(want, p_alpha_record, p_albedo_index);
	if (inst.blas == p_blas && inst.mask == p_mask && inst.transform == place && inst.flags == want.flags && inst.id == want.id) {
		return;
	}
	if (inst.blas == p_blas && inst.mask == p_mask) {
		// The same caster moved: where its points were last frame (the denoiser's object motion).
		slot_motion[p_slot] = inst.transform * p_transform.affine_inverse();
		slot_motion_frame[p_slot] = frame;
	} else {
		slot_unknown_frame[p_slot] = frame;
	}
	inst.blas = p_blas;
	inst.mask = p_mask;
	inst.transform = place;
	inst.flags = want.flags;
	inst.id = want.id;
	slots_dirty = true;
}

void RTSunShadow::clear_slot(uint32_t p_slot) {
	RD::AccelerationStructureInstance &inst = slot_instances[p_slot];
	if (inst.mask != 0 || inst.blas != empty_blas) {
		inst = _empty_slot(inst.transform.origin);
		slots_dirty = true;
	}
}

bool RTSunShadow::_end_scene_slots() {
	// Surfaces not seen this frame give their slots back.
	thread_local LocalVector<uint64_t> gone;
	gone.clear();
	for (KeyValue<uint64_t, SlotGroup> &e : slot_groups) {
		if (e.value.frame != frame) {
			for (uint32_t slot : e.value.slots) {
				_release_slot(slot);
			}
			gone.push_back(e.key);
		}
	}
	for (uint64_t key : gone) {
		slot_groups.erase(key);
	}
	if (slots_live == 0) {
		return false; // end_scene() keeps the TLAS valid with the far-away triangle.
	}

	RenderingDevice *rd = RD::get_singleton();
	if (slot_instances.size() > tlas_capacity || tlas.is_null()) {
		if (tlas.is_valid()) {
			rd->free_rid(tlas);
		}
		tlas_capacity = MAX(Math::next_power_of_2(slot_instances.size()), 1024u);
		BitField<RD::AccelerationStructureFlagBits> flags = RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT;
		if (tlas_build_preference == 0) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		} else if (tlas_build_preference == 1) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
		}
		tlas = rd->tlas_create(tlas_capacity, flags);
		ERR_FAIL_COND_V(tlas.is_null(), false);
		rd->tlas_set_ray_queries_only(tlas);
		structures_changed = true;
	}
	if (change_diagnostics) {
		(slots_dirty || structures_changed ? change_counts.changed : change_counts.kept)++;
	}
	if (!slots_dirty && !structures_changed && GLOBAL_GET_CACHED(bool, "rendering/raytracing/tlas_keep_unchanged") && rd->acceleration_structure_is_valid(tlas)) {
		stats.tlas_kept = true;
		return true;
	}
	Span<RD::AccelerationStructureInstance> span(slot_instances.ptr(), slot_instances.size());
	// Refit unless a structure changed, the slot count grew, 30 refits ran, or an eighth of the slots were handed out
	// anew (their boxes then sit in the tree where other casters were).
	const bool try_refit = !structures_changed && slot_instances.size() == slots_built_count && tlas_refits_in_row < 30 && slots_handed_out * 8 < slots_live + 64;
	slots_dirty = false;
	structures_changed = false;
	if (try_refit) {
		bool refit = false;
		const Error err = rd->tlas_update(tlas, span, &refit, true);
		if (refit) {
			tlas_refits_in_row++;
			tlas_refit_count++;
			stats.tlas_refit = true;
			return err == OK;
		}
		// The device built it after all.
		tlas_build_count++;
		tlas_refits_in_row = 0;
		slots_handed_out = 0;
		slots_built_count = slot_instances.size();
		return err == OK;
	}
	tlas_refits_in_row = 0;
	slots_handed_out = 0;
	slots_built_count = slot_instances.size();
	tlas_build_count++;
	return rd->tlas_build(tlas, span) == OK;
}

RID RTSunShadow::get_instance_motion() {
	if (!slots_enabled || !initialized || slot_instances.is_empty()) {
		return RID();
	}
	RenderingDevice *rd = RD::get_singleton();
	if (motion_uploaded_frame == frame && motion_buffer.is_valid()) {
		return motion_buffer;
	}
	const uint32_t count = slot_instances.size();
	motion_rows.resize(count * 12);
	float *w = motion_rows.ptr();
	for (uint32_t i = 0; i < count; i++, w += 12) {
		if (slot_unknown_frame[i] == frame) {
			memset(w, 0, sizeof(float) * 12);
			continue;
		}
		const Transform3D m = slot_motion_frame[i] == frame ? slot_motion[i] : Transform3D();
		for (int r = 0; r < 3; r++) {
			w[r * 4 + 0] = m.basis.rows[r][0];
			w[r * 4 + 1] = m.basis.rows[r][1];
			w[r * 4 + 2] = m.basis.rows[r][2];
			w[r * 4 + 3] = m.origin[r];
		}
	}
	const uint32_t bytes = count * 12 * sizeof(float);
	if (motion_buffer.is_null() || motion_buffer_size < bytes) {
		if (motion_buffer.is_valid()) {
			rd->free_rid(motion_buffer);
		}
		motion_buffer_size = Math::next_power_of_2(MAX(bytes, 4096u));
		motion_buffer = rd->storage_buffer_create(motion_buffer_size);
	}
	rd->buffer_update(motion_buffer, 0, bytes, motion_rows.ptr());
	motion_uploaded_frame = frame;
	return motion_buffer;
}

bool RTSunShadow::end_scene() {
	_deformed_build();
	stats.blas_live = blas_cache.size() + deformed_cache.size();
	if (slots_enabled && initialized) {
		if (_end_scene_slots()) {
			return true;
		}
		instances.clear(); // Nothing to trace: the empty path below.
	} else {
		stats.instances = instances.size();
	}
	if (!initialized) {
		return false;
	}
	if (instances.is_empty()) {
		RD::AccelerationStructureInstance inst;
		inst.blas = empty_blas;
		instances.push_back(inst); // Keep the TLAS valid for the scene shader.
		structures_changed = true; // The next frame with casters builds again.
		slots_built_count = 0;
		if (tlas.is_null()) { // A settings change freed it.
			tlas_capacity = 1024;
			tlas = RD::get_singleton()->tlas_create(tlas_capacity, RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT | RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT);
			ERR_FAIL_COND_V(tlas.is_null(), false);
			RD::get_singleton()->tlas_set_ray_queries_only(tlas);
		}
		RD::get_singleton()->tlas_build(tlas, Span<RD::AccelerationStructureInstance>(instances.ptr(), 1));
		return false;
	}
	RenderingDevice *rd = RD::get_singleton();
	if (instances.size() > tlas_capacity || tlas.is_null()) {
		if (tlas.is_valid()) {
			rd->free_rid(tlas);
		}
		tlas_capacity = MAX(Math::next_power_of_2(instances.size()), 1024u);
		// RT-FAST: rendering/raytracing/tlas_build_preference: 0 fast build, 1 fast trace, 2 no hint.
		BitField<RD::AccelerationStructureFlagBits> flags = {};
		if (tlas_build_preference == 0) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		} else if (tlas_build_preference == 1) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
		}
		if (tlas_refit) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT);
		}
		tlas = rd->tlas_create(tlas_capacity, flags);
		ERR_FAIL_COND_V(tlas.is_null(), false);
		rd->tlas_set_ray_queries_only(tlas);
		structures_changed = true;
	}
	Span<RD::AccelerationStructureInstance> span(instances.ptr(), instances.size());

	// RT-FAST: a frame whose casters are exactly last frame's (same BLASes, masks, flags and transforms, no BLAS
	// built, compacted or freed since) keeps last frame's TLAS instead of building it again. The order does not
	// matter: no traced shader reads instance indices, so the same instances in another order (the cull's order
	// varies) make the same TLAS. A refit (tlas_update) still needs the same order.
	uint64_t set_hash = hash_murmur3_one_64(instances.size()); // Ordered: what a refit needs.
	uint64_t any_order_set = instances.size();
	uint64_t any_order_full = instances.size();
	for (const RD::AccelerationStructureInstance &inst : instances) {
		const uint64_t id = (uint64_t(inst.mask) << 32) ^ (uint64_t(inst.id) << 40) ^ uint64_t(uint32_t(inst.flags)) ^ (inst.blas.get_id() * 0x9E3779B97F4A7C15ull); // (GODOT-28: with the custom index)
		set_hash = hash_murmur3_one_64(id, set_hash);
		// The transform's words folded by multiply and xor (cheap: thousands of instances a frame), mixed once below.
		static_assert(sizeof(Transform3D) % sizeof(uint64_t) == 0);
		uint64_t words[sizeof(Transform3D) / sizeof(uint64_t)];
		memcpy(words, &inst.transform, sizeof(Transform3D));
		uint64_t full = id;
		for (uint64_t w : words) {
			full = (full ^ w) * 0x9E3779B97F4A7C15ull;
			full ^= full >> 32;
		}
		// Sums of well-mixed hashes do not depend on the order.
		any_order_set += _mix64(id + 0x632BE59BD9B4E019ull);
		any_order_full += _mix64(full);
	}
	const bool same_set = any_order_set == last_any_order_set;
	const bool unchanged = GLOBAL_GET_CACHED(bool, "rendering/raytracing/tlas_keep_unchanged") && !wants_hits() /* (which reads the order) */ && !structures_changed && same_set && any_order_full == last_any_order_full && rd->acceleration_structure_is_valid(tlas);
	if (change_diagnostics) {
		if (unchanged) {
			change_counts.kept++;
		} else if (set_hash == last_set_hash) {
			change_counts.moved++; // Same instances in the same order: a refit could do.
		} else if (same_set) {
			change_counts.reordered++; // The same instances in another order.
		} else {
			change_counts.changed++;
		}
	}
	last_set_hash = set_hash;
	last_any_order_set = any_order_set;
	last_any_order_full = any_order_full;
	structures_changed = false;
	if (unchanged) {
		stats.tlas_kept = true;
		return true;
	}

	// Refit while the instance set holds (units move, none appear or die); a full build at least every 30 frames
	// keeps the tree from degrading as things move far.
	if (tlas_refit && tlas_refits_in_row < 30) {
		bool refit = false;
		Error err = rd->tlas_update(tlas, span, &refit);
		tlas_refits_in_row = refit ? tlas_refits_in_row + 1 : 0;
		stats.tlas_refit = refit;
		(refit ? tlas_refit_count : tlas_build_count)++;
		return err == OK;
	}
	tlas_refits_in_row = 0;
	tlas_build_count++;
	return rd->tlas_build(tlas, span) == OK;
}

void RTSunShadow::trace(RID p_depth_texture, RID p_traced, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, float p_normal_offset, float p_sun_angle, uint32_t p_frame, bool p_filter, int p_rays_per_pixel_divisor) {
	ERR_FAIL_COND(!initialized || tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float tan_half = Math::tan(p_sun_angle * 0.5f);
	// z_lin = A / (depth + B) for a perspective projection (reverse-Z, corrected).
	const float c2w = inv.columns[2][3];
	const float depth_a = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	const float depth_b = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;

	PushConstant pc = {};
	pc.proj[0] = 1.0f / proj.columns[0][0];
	pc.proj[1] = 1.0f / proj.columns[1][1];
	pc.proj[2] = proj.columns[2][0];
	pc.proj[3] = proj.columns[2][1];
	pc.depth_sun[0] = depth_a;
	pc.depth_sun[1] = depth_b;
	pc.depth_sun[2] = tan_half;
	// RT-VOL: plus 64 with translucency (rt_sun_shadow.glsl).
	pc.depth_sun[3] = float(p_frame % 64) + (is_translucency_enabled() || !thin_instances.is_empty() ? 64.0f : 0.0f);
	const Basis &b = p_camera.basis;
	const Vector3 &o = p_camera.origin;
	float *rows[3] = { pc.cam_row0, pc.cam_row1, pc.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = b.rows[r][0];
		rows[r][1] = b.rows[r][1];
		rows[r][2] = b.rows[r][2];
		rows[r][3] = o[r];
	}
	pc.light_dir_bias[0] = p_to_light_world.x;
	pc.light_dir_bias[1] = p_to_light_world.y;
	pc.light_dir_bias[2] = p_to_light_world.z;
	pc.light_dir_bias[3] = p_normal_offset;

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));

	// Cloud shadows (R-0434), from three global shader parameters a game may declare: rt_cloud_shadow_texture
	// (the clouds' cover over the ground, red 0 to 1, as seen along the light from height 0), rt_cloud_shadow_rect
	// (world x, z of its corner and its x, z size) and rt_cloud_shadow_strength. Each lit pixel's ray is dimmed by
	// the cover where the receiver, slid along the light to height 0, lands. None declared: nothing changes.
	TracePushConstant tpc = {};
	tpc.base = pc;
	RID cloud_texture;
	{
		const float strength = material_storage->global_shader_parameter_get_value_internal(SNAME("rt_cloud_shadow_strength"));
		const Variant tex = material_storage->global_shader_parameter_get_value_internal(SNAME("rt_cloud_shadow_texture"));
		const Variant rect_v = material_storage->global_shader_parameter_get_value_internal(SNAME("rt_cloud_shadow_rect"));
		Color rect;
		if (rect_v.get_type() == Variant::COLOR) {
			rect = rect_v;
		} else if (rect_v.get_type() == Variant::VECTOR4) {
			const Vector4 r4 = rect_v;
			rect = Color(r4.x, r4.y, r4.z, r4.w);
		}
		RID tex_rid;
		if (tex.get_type() == Variant::RID) {
			tex_rid = tex;
		} else if (tex.get_type() == Variant::OBJECT) {
			const Ref<Resource> res = tex;
			tex_rid = res.is_valid() ? res->get_rid() : RID();
		}
		if (strength > 0.0f && tex_rid.is_valid() && rect.b > 0.0f && rect.a > 0.0f) {
			cloud_texture = TextureStorage::get_singleton()->texture_get_rd_texture(tex_rid);
			if (cloud_texture.is_valid()) {
				tpc.cloud_rect[0] = rect.r;
				tpc.cloud_rect[1] = rect.g;
				tpc.cloud_rect[2] = 1.0f / rect.b;
				tpc.cloud_rect[3] = 1.0f / rect.a;
				tpc.cloud_strength[0] = MIN(strength, 1.0f);
			}
		}
	}
	if (cloud_texture.is_null()) {
		cloud_texture = TextureStorage::get_singleton()->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		tpc.cloud_strength[0] = 0.0f;
	}
	RD::Uniform u_cloud(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 7, Vector<RID>({ material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED), cloud_texture }));
	// The heatmap writes the triangle count straight into p_output for the scene shader, unfiltered.
	const bool heatmap = pipeline_heatmap.is_valid() && GLOBAL_GET_CACHED(bool, "rendering/raytracing/debug_traversal_heatmap");
	const int variant = heatmap ? 2 : (use_opaque_intersector() || pipeline_query.is_null() ? 0 : 1);
	RD::Uniform u_traced_out(RD::UNIFORM_TYPE_IMAGE, 2, heatmap ? p_output : p_traced);
	RID shader_rd = shader.version_get_shader(shader_version, variant);
	// Alpha cut: the records, the UVs and indices, and up to 16 cut-out textures (white where none).
	_alpha_upload();
	RD::Uniform u_alpha_records(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, alpha_records_buffer);
	RD::Uniform u_alpha_geometry(RD::UNIFORM_TYPE_STORAGE_BUFFER, 4, alpha_geometry_buffer);
	RD::Uniform u_alpha_textures;
	u_alpha_textures.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
	u_alpha_textures.binding = 5;
	TextureStorage *texture_storage = TextureStorage::get_singleton();
	const RID white = texture_storage->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
	for (uint32_t i = 0; i < 16; i++) {
		RID t = i < alpha_textures.size() ? texture_storage->texture_get_rd_texture(alpha_textures[i]) : RID();
		u_alpha_textures.append_id(t.is_valid() ? t : white);
	}
	RD::Uniform u_alpha_sampler(RD::UNIFORM_TYPE_SAMPLER, 6, material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED));

	RD::TextureFormat tf = rd->texture_get_format(p_output);
	Size2i size = Size2i(tf.width, tf.height);

	// A ray for every pixel, or (for the denoiser, which reuses the others) for one of 2 or 4 a frame, in turn.
	// The sparse variants are opaque-ray ones: with the intersection_query A/B (variant 1) or the heatmap, every
	// pixel is traced (GODOT-28 merge of RT-FAST and RT-DENOISE).
	const int sparse = variant != 0 ? -1 : ((p_rays_per_pixel_divisor == 2 && sparse_pipelines[0].is_valid()) ? 0 : ((p_rays_per_pixel_divisor == 4 && sparse_pipelines[1].is_valid()) ? 1 : -1));
	if (sparse >= 0) {
		shader_rd = shader.version_get_shader(shader_version, 3 + sparse);
	}
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, sparse >= 0 ? sparse_pipelines[sparse] : (variant == 2 ? pipeline_heatmap : (variant == 1 ? pipeline_query : pipeline)));
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(shader_rd, 0, u_tlas, u_depth, u_traced_out, u_alpha_records, u_alpha_geometry, u_alpha_textures, u_alpha_sampler, u_cloud), 0);
	rd->compute_list_set_push_constant(cl, &tpc, sizeof(TracePushConstant));
	if (sparse == 0) {
		rd->compute_list_dispatch_threads(cl, (size.x + 1) / 2, size.y, 1);
	} else if (sparse == 1) {
		rd->compute_list_dispatch_threads(cl, (size.x + 1) / 2, (size.y + 1) / 2, 1);
	} else {
		rd->compute_list_dispatch_threads(cl, size.x, size.y, 1);
	}
	rd->compute_list_end();

	// Command R-0466 #3: the light through the smoke as drawn, before the visibility is filtered or denoised (with
	// the denoiser's sparse rays, whose texels are not pixels, into the tint alone).
	smoke_drawn = !heatmap && smoke_shadow(p_depth_texture, p_traced, p_projection, p_camera, p_to_light_world, sparse >= 0);
	if (heatmap || !p_filter) {
		return;
	}

	// RT-VOL: the light through the volumes' proxies, into the traced visibility before it is filtered.
	if (volume_count > 0 && volume_grid) {
		RENDER_TIMESTAMP("RT Volume Shadow");
		_build_volume_grid(p_to_light_world);
		PushConstant vpc = pc;
		vpc.light_dir_bias[3] = 0.0f;
		RD::Uniform u_vtraced(RD::UNIFORM_TYPE_IMAGE, 2, p_traced);
		RD::Uniform u_puffs(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, puff_buffer);
		RD::Uniform u_grid(RD::UNIFORM_TYPE_STORAGE_BUFFER, 4, grid_buffer);
		RID volume_rd = volume_shader.version_get_shader(volume_version, 1);
		cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, volume_grid_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(volume_rd, 0, u_depth, u_vtraced, u_puffs, u_grid), 0);
		rd->compute_list_set_push_constant(cl, &vpc, sizeof(PushConstant));
		rd->compute_list_dispatch_threads(cl, size.x, size.y, 1);
		rd->compute_list_end();
	} else if (volume_count > 0 && volume_pipeline.is_valid() && volume_tlas.is_valid()) {
		RENDER_TIMESTAMP("RT Volume Shadow");
		PushConstant vpc = pc;
		vpc.light_dir_bias[3] = 0.0f;
		RD::Uniform u_vtlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, volume_tlas);
		RD::Uniform u_vtraced(RD::UNIFORM_TYPE_IMAGE, 2, p_traced);
		RD::Uniform u_puffs(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, puff_buffer);
		RID volume_rd = volume_shader.version_get_shader(volume_version, 0);
		cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, volume_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(volume_rd, 0, u_vtlas, u_depth, u_vtraced, u_puffs), 0);
		rd->compute_list_set_push_constant(cl, &vpc, sizeof(PushConstant));
		rd->compute_list_dispatch_threads(cl, size.x, size.y, 1);
		rd->compute_list_end();
	}
	RENDER_TIMESTAMP("RT Sun Shadow: Filter");

	// Filter: z_view = A / (depth + B) for a perspective projection (reverse-Z, corrected).
	FilterPushConstant fpc = {};
	fpc.projection_info[0] = depth_a;
	fpc.projection_info[1] = depth_b;
	fpc.projection_info[2] = Math::abs(pc.proj[1]);
	fpc.projection_info[3] = tan_half;
	fpc.screen_size[0] = size.x;
	fpc.screen_size[1] = size.y;
	fpc.frame = float(p_frame % 64);
	fpc.max_radius_px = tan_half > 0.0f ? 12.0f : 0.0f;
	fpc.trust_penumbra_px = MAX(0.0f, float(GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_filter_trust_penumbra_px")));

	RD::Uniform u_traced(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_traced }));
	RD::Uniform u_depth2(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 2, p_output);
	RID filter_rd = filter_shader.version_get_shader(filter_version, 0);
	cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, filter_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(filter_rd, 0, u_traced, u_depth2, u_out), 0);
	rd->compute_list_set_push_constant(cl, &fpc, sizeof(FilterPushConstant));
	rd->compute_list_dispatch_threads(cl, size.x, size.y, 1);
	rd->compute_list_end();
}

void RTSunShadow::accumulate(RID p_depth_texture, RID p_filtered, RID p_history_prev, RID p_history, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_prev_projection, const Transform3D &p_prev_camera, bool p_history_valid, float p_blend) {
	ERR_FAIL_COND(temporal_pipeline.is_null());
	RenderingDevice *rd = RD::get_singleton();
	Projection correction;
	correction.set_depth_correction(true);
	TemporalPushConstant pc = {};
	const Projection *projections[2] = { &p_projection, &p_prev_projection };
	float *out[2] = { pc.proj, pc.prev_proj };
	for (int i = 0; i < 2; i++) {
		const Projection proj = correction * *projections[i];
		out[i][0] = 1.0f / proj.columns[0][0];
		out[i][1] = 1.0f / proj.columns[1][1];
		out[i][2] = proj.columns[2][0];
		out[i][3] = proj.columns[2][1];
	}
	const Projection inv = (correction * p_projection).inverse();
	const float c2w = inv.columns[2][3];
	pc.depth_blend[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	pc.depth_blend[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	pc.depth_blend[2] = p_blend;
	pc.depth_blend[3] = p_history_valid ? 1.0f : 0.0f;
	const Transform3D reproject = p_prev_camera.affine_inverse() * p_camera;
	float *rows[3] = { pc.reproject_row0, pc.reproject_row1, pc.reproject_row2 };
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			rows[r][c] = reproject.basis.rows[r][c];
		}
		rows[r][3] = reproject.origin[r];
	}
	RID nearest = MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_filtered(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_filtered }));
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_prev(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_history_prev }));
	RD::Uniform u_history(RD::UNIFORM_TYPE_IMAGE, 3, p_history);
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 4, p_output);
	RD::TextureFormat tf = rd->texture_get_format(p_output);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, temporal_pipeline);
	rd->compute_list_bind_uniform_set(cl, UniformSetCacheRD::get_singleton()->get_cache(temporal_shader.version_get_shader(temporal_version, 0), 0, u_filtered, u_depth, u_prev, u_history, u_out), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(TemporalPushConstant));
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
}

static void _rt_store_matrix(const Projection &p_m, float *r_out) {
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			r_out[c * 4 + r] = p_m.columns[c][r];
		}
	}
}

void RTSunShadow::trace_ao(const AOInputs &p_in) {
	ERR_FAIL_COND(!ao_initialized || tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_in.projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	const bool temporal = p_in.history_out.is_valid() && ao_temporal_pipeline.is_valid();

	AOPushConstant pc = {};
	pc.proj[0] = 1.0f / proj.columns[0][0];
	pc.proj[1] = 1.0f / proj.columns[1][1];
	pc.proj[2] = proj.columns[2][0];
	pc.proj[3] = proj.columns[2][1];
	pc.depth_sun[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	pc.depth_sun[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	pc.depth_sun[2] = MAX(p_in.radius, 0.01f);
	// Without a history to average them in, the same rays every frame (turning them would flicker); with
	// one, they turn each frame and add up (R-0434).
	pc.depth_sun[3] = temporal ? float(p_in.frame % 64) : 0.0f;
	const Basis &b = p_in.camera.basis;
	const Vector3 &o = p_in.camera.origin;
	float *rows[3] = { pc.cam_row0, pc.cam_row1, pc.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = b.rows[r][0];
		rows[r][1] = b.rows[r][1];
		rows[r][2] = b.rows[r][2];
		rows[r][3] = o[r];
	}
	RD::TextureFormat tf = rd->texture_get_format(p_in.output);
	pc.light_dir_bias[0] = p_in.intensity;
	pc.light_dir_bias[1] = p_in.power;
	pc.light_dir_bias[2] = tf.width;
	pc.light_dir_bias[3] = tf.height;
	pc.rays[0] = float(CLAMP(p_in.rays, 1u, 8u));
	RD::TextureFormat htf = rd->texture_get_format(p_in.traced);

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const bool ao_query = !use_opaque_intersector() && ao_trace_query_pipeline.is_valid();
	RID trace_rd = ao_shader.version_get_shader(ao_version, ao_query ? 2 : 0);
	RID filter_rd = ao_shader.version_get_shader(ao_version, 1);

	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_in.depth }));
	RD::Uniform u_traced_out(RD::UNIFORM_TYPE_IMAGE, 2, p_in.traced);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, ao_query ? ao_trace_query_pipeline : ao_trace_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(trace_rd, 0, u_tlas, u_depth, u_traced_out), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(AOPushConstant));
	rd->compute_list_dispatch_threads(cl, htf.width, htf.height, 1);
	rd->compute_list_end();

	RID filtered_from = p_in.traced;
	if (temporal) {
		AOTemporalPushConstant tpc = {};
		_rt_store_matrix(p_in.reproject, tpc.reproject);
		memcpy(tpc.proj, pc.proj, sizeof(tpc.proj));
		tpc.depth_ab[0] = pc.depth_sun[0];
		tpc.depth_ab[1] = pc.depth_sun[1];
		tpc.depth_ab[2] = float(MAX(p_in.max_frames, 1u));
		tpc.depth_ab[3] = p_in.history_valid ? 1.0f : 0.0f;
		tpc.shape[2] = tf.width;
		tpc.shape[3] = tf.height;
		RID temporal_rd = ao_shader.version_get_shader(ao_version, 3);
		RD::Uniform t_traced(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_in.traced }));
		RD::Uniform t_history(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ linear, p_in.history_in }));
		RD::Uniform t_out(RD::UNIFORM_TYPE_IMAGE, 2, p_in.history_out);
		cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, ao_temporal_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(temporal_rd, 0, t_traced, t_history, t_out), 0);
		rd->compute_list_set_push_constant(cl, &tpc, sizeof(AOTemporalPushConstant));
		rd->compute_list_dispatch_threads(cl, htf.width, htf.height, 1);
		rd->compute_list_end();
		filtered_from = p_in.history_out;
	}

	RD::Uniform u_traced(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, filtered_from }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 2, p_in.output);
	cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, ao_filter_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(filter_rd, 0, u_traced, u_depth, u_out), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(AOPushConstant));
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
}

void RTSunShadow::trace_local_shadows(RID p_depth_texture, RID p_traced, RID p_output, RID p_omni_lights, RID p_spot_lights, uint32_t p_omni_count, uint32_t p_spot_count, const Projection &p_projection, const Transform3D &p_camera, uint32_t p_rays, uint32_t p_frame, float p_strength) {
	ERR_FAIL_COND(!is_local_shadows_ready() || tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];

	PushConstant pc = {};
	pc.proj[0] = 1.0f / proj.columns[0][0];
	pc.proj[1] = 1.0f / proj.columns[1][1];
	pc.proj[2] = proj.columns[2][0];
	pc.proj[3] = proj.columns[2][1];
	pc.depth_sun[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	pc.depth_sun[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	pc.depth_sun[2] = float(CLAMP(p_rays, 1u, 8u));
	pc.depth_sun[3] = float(p_frame % 64);
	const Basis &b = p_camera.basis;
	const Vector3 &o = p_camera.origin;
	float *rows[3] = { pc.cam_row0, pc.cam_row1, pc.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = b.rows[r][0];
		rows[r][1] = b.rows[r][1];
		rows[r][2] = b.rows[r][2];
		rows[r][3] = o[r];
	}
	RD::TextureFormat tf = rd->texture_get_format(p_output);
	pc.light_dir_bias[0] = float(p_omni_count);
	pc.light_dir_bias[1] = float(p_spot_count);
	pc.light_dir_bias[2] = tf.width;
	pc.light_dir_bias[3] = tf.height;
	RD::TextureFormat htf = rd->texture_get_format(p_traced);

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID trace_rd = local_shader.version_get_shader(local_version, 0);
	RID filter_rd = local_shader.version_get_shader(local_version, 1);

	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_traced_out(RD::UNIFORM_TYPE_IMAGE, 2, p_traced);
	RD::Uniform u_omni(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, p_omni_lights);
	RD::Uniform u_spot(RD::UNIFORM_TYPE_STORAGE_BUFFER, 4, p_spot_lights);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, local_trace_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(trace_rd, 0, u_tlas, u_depth, u_traced_out, u_omni, u_spot), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, htf.width, htf.height, 1);
	rd->compute_list_end();

	RD::Uniform u_traced(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_traced }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 2, p_output);
	pc.depth_sun[2] = p_strength; // The filter's: how much of the shadow is drawn.
	cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, local_filter_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(filter_rd, 0, u_traced, u_depth, u_out), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
}

void RTSunShadow::trace_reflections(const ReflectionInputs &p_in) {
	ERR_FAIL_COND(!initialized || reflections_pipeline.is_null() || tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();

	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_in.projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	RD::TextureFormat tf = rd->texture_get_format(p_in.output);
	RD::TextureFormat lf = rd->texture_get_format(p_in.last_frame);
	const bool half_size = p_in.trace_color.is_valid() && reflections_temporal_pipeline.is_valid();

	// The materials' albedo (by the index in the custom index's bits 12-23), and the texture averages still to make.
	const uint32_t albedo_bytes = MAX(albedo_table.size(), 4u) * sizeof(float);
	if (instance_albedo_buffer.is_null() || albedo_bytes > instance_albedo_capacity) {
		if (instance_albedo_buffer.is_valid()) {
			rd->free_rid(instance_albedo_buffer);
		}
		instance_albedo_capacity = MAX(Math::next_power_of_2(albedo_bytes), 16384u);
		instance_albedo_buffer = rd->storage_buffer_create(instance_albedo_capacity);
	}
	if (p_in.shade_hits && !albedo_table.is_empty()) {
		rd->buffer_update(instance_albedo_buffer, 0, albedo_table.size() * sizeof(float), albedo_table.ptr());
		_run_probes();
	}

	float data[REFLECTIONS_UBO_FLOATS] = {};
	_rt_store_matrix(Projection(p_in.camera), data);
	_rt_store_matrix(Projection(p_in.camera.affine_inverse()), data + 16);
	_rt_store_matrix(p_in.world_to_last_clip, data + 32);
	float *v = data + 48;
	v[0] = 1.0f / proj.columns[0][0];
	v[1] = 1.0f / proj.columns[1][1];
	v[2] = proj.columns[2][0];
	v[3] = proj.columns[2][1];
	v[4] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	v[5] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	v[6] = p_in.max_distance;
	v[7] = float(MAX(lf.mipmaps, 1u));
	v[8] = tf.width;
	v[9] = tf.height;
	v[10] = p_in.shade_hits ? 1.0f : 0.0f;
	v[11] = half_size ? 2.0f : 1.0f;
	v[12] = p_in.to_light.x;
	v[13] = p_in.to_light.y;
	v[14] = p_in.to_light.z;
	v[15] = float(p_in.frame % 4096);
	v[16] = p_in.sun_color.r;
	v[17] = p_in.sun_color.g;
	v[18] = p_in.sun_color.b;
	v[19] = p_in.max_roughness_lod;
	v[20] = p_in.ambient.r;
	v[21] = p_in.ambient.g;
	v[22] = p_in.ambient.b;
	v[23] = p_in.scene_data_ubo.is_valid() && p_in.radiance.is_valid() ? 1.0f : 0.0f;
	v[24] = p_in.roughness_cutoff;
	v[25] = p_in.min_history_weight;
	v[26] = p_in.history_valid ? 1.0f : 0.0f;
	v[27] = p_in.camera_cut ? 1.0f : 0.0f;
	v[28] = CLAMP(p_in.intensity, 0.0f, 1.0f); // (RENDER-PLAN-1: the drawing controller fades them in and out)
	rd->buffer_update(reflections_ubo, 0, sizeof(data), data);

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID mipmapped = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const bool refl_query = !use_opaque_intersector() && reflections_query_pipeline.is_valid();
	RID shader_rd = reflections_shader.version_get_shader(reflections_version, refl_query ? 1 : 0);
	RID trace_out = half_size ? p_in.trace_color : p_in.output;
	// (full size: the aux image is not written; any rg32f image of ours stands in)
	RID trace_aux = half_size ? p_in.trace_aux : p_in.dummy_aux;
	RID scene_ubo = p_in.scene_data_ubo;
	ERR_FAIL_COND_MSG(scene_ubo.is_null(), "Traced reflections need the scene's data buffer.");
	RID radiance = p_in.radiance;
	if (radiance.is_null()) {
		TextureStorage *texture_storage = TextureStorage::get_singleton();
		radiance = texture_storage->texture_rd_get_default(sky_array ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
	}
	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_in.depth }));
	RD::Uniform u_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_in.normal_roughness }));
	RD::Uniform u_last(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ mipmapped, p_in.last_frame }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 4, trace_out);
	RD::Uniform u_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, reflections_ubo);
	RD::Uniform u_albedo(RD::UNIFORM_TYPE_STORAGE_BUFFER, 6, instance_albedo_buffer);
	RD::Uniform u_averages(RD::UNIFORM_TYPE_STORAGE_BUFFER, 7, material_average_buffer);
	RD::Uniform u_scene(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 8, scene_ubo);
	RD::Uniform u_radiance(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 9, Vector<RID>({ mipmapped, radiance }));
	RD::Uniform u_aux(RD::UNIFORM_TYPE_IMAGE, 10, trace_aux);

	RD::TextureFormat trace_tf = rd->texture_get_format(trace_out);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, refl_query ? reflections_query_pipeline : reflections_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(shader_rd, 0, u_tlas, u_depth, u_normal, u_last, u_out, u_data, u_albedo, u_averages, u_scene, u_radiance, u_aux), 0);
	rd->compute_list_dispatch_threads(cl, trace_tf.width, trace_tf.height, 1);
	rd->compute_list_end();
	if (!half_size) {
		return;
	}

	// Temporal: last frame's accumulation (history_in) onto this frame's rays, into history_out.
	{
		RID sh = reflections_shader.version_get_shader(reflections_version, 2);
		RD::Uniform t_cur(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_in.trace_color }));
		RD::Uniform t_cur_aux(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_in.trace_aux }));
		RD::Uniform t_hist(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ linear, p_in.history_color_in }));
		RD::Uniform t_hist_aux(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, p_in.history_aux_in }));
		RD::Uniform t_out(RD::UNIFORM_TYPE_IMAGE, 4, p_in.history_color_out);
		RD::Uniform t_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, reflections_ubo);
		RD::Uniform t_out_aux(RD::UNIFORM_TYPE_IMAGE, 6, p_in.history_aux_out);
		RD::Uniform t_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 7, Vector<RID>({ nearest, p_in.depth }));
		RD::Uniform t_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 8, Vector<RID>({ nearest, p_in.normal_roughness }));
		cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, reflections_temporal_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(sh, 0, t_cur, t_cur_aux, t_hist, t_hist_aux, t_out, t_data, t_out_aux, t_depth, t_normal), 0);
		rd->compute_list_dispatch_threads(cl, trace_tf.width, trace_tf.height, 1);
		rd->compute_list_end();
	}
	// Resolve: up to full size into SSR's output.
	{
		RID sh = reflections_shader.version_get_shader(reflections_version, 3);
		RD::Uniform r_acc(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ nearest, p_in.history_color_out }));
		RD::Uniform r_acc_aux(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_in.history_aux_out }));
		RD::Uniform r_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ nearest, p_in.depth }));
		RD::Uniform r_normal(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, p_in.normal_roughness }));
		RD::Uniform r_out(RD::UNIFORM_TYPE_IMAGE, 4, p_in.output);
		RD::Uniform r_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, reflections_ubo);
		cl = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(cl, reflections_resolve_pipeline);
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(sh, 0, r_acc, r_acc_aux, r_depth, r_normal, r_out, r_data), 0);
		rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
		rd->compute_list_end();
	}
}

// RT-VOL: volumes.

void RTSunShadow::begin_volumes() {
	volume_instances.clear();
	puff_data.clear();
	volume_count = 0;
}

void RTSunShadow::add_volume(const Vector3 &p_center, float p_radius, float p_opacity) {
	if (volume_blas.is_null() || p_radius <= 0.0f || p_opacity <= 0.0f || volume_count >= 4096) {
		return;
	}
	RD::AccelerationStructureInstance inst;
	inst.transform = Transform3D(Basis().scaled(Vector3(p_radius, p_radius, p_radius)), p_center);
	inst.blas = volume_blas;
	inst.id = volume_count;
	inst.mask = 0xFF;
	inst.flags = RD::ACCELERATION_STRUCTURE_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT;
	volume_instances.push_back(inst);
	// Density at the centre such that a ray through the centre keeps 1 - opacity of the light: the integral of
	// 1 - (r / R)^2 along a diameter is 4R/3.
	// (GODOT_RT_VOLUME_GAIN: a debug factor on the density, to see where the shadows fall)
	static const float gain = OS::get_singleton()->has_environment("GODOT_RT_VOLUME_GAIN") ? OS::get_singleton()->get_environment("GODOT_RT_VOLUME_GAIN").to_float() : 1.0f;
	const float sigma = gain * -Math::log(1.0f - MIN(p_opacity, 0.98f)) / (p_radius * 4.0f / 3.0f);
	const float puff[8] = { p_center.x, p_center.y, p_center.z, p_radius, sigma, 0.0f, 0.0f, 0.0f };
	for (float x : puff) {
		puff_data.push_back(x);
	}
	volume_count++;
}

bool RTSunShadow::end_volumes() {
	if (volume_count == 0 || volume_blas.is_null()) {
		volume_count = 0;
		return false;
	}
	RenderingDevice *rd = RD::get_singleton();
	if (volume_count > puff_capacity || puff_buffer.is_null()) {
		if (puff_buffer.is_valid()) {
			rd->free_rid(puff_buffer);
		}
		puff_capacity = MAX(Math::next_power_of_2(volume_count), 256u);
		puff_buffer = rd->storage_buffer_create(puff_capacity * 8 * sizeof(float));
	}
	rd->buffer_update(puff_buffer, 0, volume_count * 8 * sizeof(float), puff_data.ptr());
	volume_grid = is_volume_grid() && volume_grid_pipeline.is_valid();
	if (volume_grid) {
		return true; // (the grid is built at the trace, where the sun's direction is known)
	}
	if (volume_count > volume_tlas_capacity || volume_tlas.is_null()) {
		if (volume_tlas.is_valid()) {
			rd->free_rid(volume_tlas);
		}
		volume_tlas_capacity = MAX(Math::next_power_of_2(volume_count), 256u);
		volume_tlas = rd->tlas_create(volume_tlas_capacity, RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		ERR_FAIL_COND_V(volume_tlas.is_null(), false);
		rd->tlas_set_ray_queries_only(volume_tlas);
	}
	// The puffs move, grow and fade every frame: built each frame (a few hundred instances, as cheap as a refit).
	if (rd->tlas_build(volume_tlas, Span<RD::AccelerationStructureInstance>(volume_instances.ptr(), volume_instances.size())) != OK) {
		volume_count = 0;
		return false;
	}
	return true;
}

// RT-VOL: the puffs sorted into a grid across the sun's rays (the plane facing the sun): a pixel's ray toward the sun
// passes only puffs whose disc in that plane covers its cell. Counted, then filled (a counting sort).
void RTSunShadow::_build_volume_grid(const Vector3 &p_to_light) {
	const Vector3 l = p_to_light.normalized();
	const Vector3 side = Math::abs(l.y) < 0.99f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
	const Vector3 u = l.cross(side).normalized();
	const Vector3 v = l.cross(u);
	float min_u = 1e30f, max_u = -1e30f, min_v = 1e30f, max_v = -1e30f;
	for (uint32_t i = 0; i < volume_count; i++) {
		const float *p = &puff_data[i * 8];
		const Vector3 c(p[0], p[1], p[2]);
		const float r = p[3];
		const float pu = u.dot(c), pv = v.dot(c);
		min_u = MIN(min_u, pu - r);
		max_u = MAX(max_u, pu + r);
		min_v = MIN(min_v, pv - r);
		max_v = MAX(max_v, pv + r);
	}
	// About two cells a puff across the busier side, at most 128 a side.
	const float extent = MAX(MAX(max_u - min_u, max_v - min_v), 1.0f);
	const float cells_across = CLAMP(Math::ceil(Math::sqrt(float(volume_count)) * 2.0f), 4.0f, 128.0f);
	const float cell = extent / cells_across;
	const uint32_t nu = CLAMP(uint32_t(Math::ceil((max_u - min_u) / cell)), 1u, 128u);
	const uint32_t nv = CLAMP(uint32_t(Math::ceil((max_v - min_v) / cell)), 1u, 128u);
	const uint32_t cell_count = nu * nv;
	const float inv = 1.0f / cell;
	const uint32_t header = 12;
	grid_data.resize(header + cell_count + 1);
	uint32_t *g = grid_data.ptr();
	memset(g + header, 0, (cell_count + 1) * sizeof(uint32_t));
	auto range = [&](uint32_t i, uint32_t &r_u0, uint32_t &r_u1, uint32_t &r_v0, uint32_t &r_v1) {
		const float *p = &puff_data[i * 8];
		const Vector3 c(p[0], p[1], p[2]);
		const float r = p[3];
		const float pu = u.dot(c) - min_u, pv = v.dot(c) - min_v;
		r_u0 = MIN(uint32_t(MAX((pu - r) * inv, 0.0f)), nu - 1);
		r_u1 = MIN(uint32_t(MAX((pu + r) * inv, 0.0f)), nu - 1);
		r_v0 = MIN(uint32_t(MAX((pv - r) * inv, 0.0f)), nv - 1);
		r_v1 = MIN(uint32_t(MAX((pv + r) * inv, 0.0f)), nv - 1);
	};
	uint32_t *counts = g + header;
	for (uint32_t i = 0; i < volume_count; i++) {
		uint32_t u0, u1, v0, v1;
		range(i, u0, u1, v0, v1);
		for (uint32_t cv = v0; cv <= v1; cv++) {
			for (uint32_t cu = u0; cu <= u1; cu++) {
				counts[cv * nu + cu + 1]++;
			}
		}
	}
	for (uint32_t k = 1; k <= cell_count; k++) {
		counts[k] += counts[k - 1];
	}
	const uint32_t entries = counts[cell_count];
	grid_data.resize(header + cell_count + 1 + entries);
	g = grid_data.ptr();
	counts = g + header;
	thread_local LocalVector<uint32_t> fill;
	fill.resize(cell_count);
	memcpy(fill.ptr(), counts, cell_count * sizeof(uint32_t));
	uint32_t *list = counts + cell_count + 1;
	for (uint32_t i = 0; i < volume_count; i++) {
		uint32_t u0, u1, v0, v1;
		range(i, u0, u1, v0, v1);
		for (uint32_t cv = v0; cv <= v1; cv++) {
			for (uint32_t cu = u0; cu <= u1; cu++) {
				list[fill[cv * nu + cu]++] = i;
			}
		}
	}
	const float head[12] = { u.x, u.y, u.z, min_u, v.x, v.y, v.z, min_v, inv, float(nu), float(nv), 0.0f };
	memcpy(g, head, sizeof(head));
	RenderingDevice *rd = RD::get_singleton();
	const uint32_t needed = grid_data.size();
	if (needed > grid_capacity || grid_buffer.is_null()) {
		if (grid_buffer.is_valid()) {
			rd->free_rid(grid_buffer);
		}
		grid_capacity = MAX(Math::next_power_of_2(needed), 4096u);
		grid_buffer = rd->storage_buffer_create(grid_capacity * sizeof(uint32_t));
	}
	rd->buffer_update(grid_buffer, 0, needed * sizeof(uint32_t), g);
}

// RT-VOL: water.

void RTSunShadow::_water_data(float *r_data, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, Size2i p_size, const WaterParams &p_water, bool p_tiles_mode) const {
	Projection correction;
	correction.set_depth_correction(true);
	Projection proj = correction * p_projection;
	Projection inv = proj.inverse();
	const float c2w = inv.columns[2][3];
	Projection world_to_clip = proj * Projection(p_camera.affine_inverse());
	float *d = r_data;
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			*d++ = world_to_clip.columns[c][r];
		}
	}
	const float vec[] = {
		1.0f / proj.columns[0][0], 1.0f / proj.columns[1][1], proj.columns[2][0], proj.columns[2][1],
		Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f, Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f, float(p_size.x), float(p_size.y)
	};
	for (float x : vec) {
		*d++ = x;
	}
	for (int r = 0; r < 3; r++) {
		*d++ = p_camera.basis.rows[r][0];
		*d++ = p_camera.basis.rows[r][1];
		*d++ = p_camera.basis.rows[r][2];
		*d++ = p_camera.origin[r];
	}
	*d++ = p_water.level;
	*d++ = p_water.time;
	*d++ = p_water.gravity;
	*d++ = p_water.water ? float(MIN(p_water.band_count, 8)) : 0.0f;
	*d++ = p_water.ior;
	*d++ = p_water.caustic_strength;
	*d++ = p_water.ripple_layers;
	*d++ = float(MIN(p_water.lens_count, MAX_LENSES));
	*d++ = p_to_light_world.x;
	*d++ = p_to_light_world.y;
	*d++ = p_to_light_world.z;
	*d++ = p_to_light_world.y > 0.02f ? 1.0f : 0.0f;
	*d++ = p_water.deep.r;
	*d++ = p_water.deep.g;
	*d++ = p_water.deep.b;
	*d++ = MAX(p_water.lens_ior, 1.0f);
	*d++ = p_water.water ? CLAMP(p_water.refraction, 0.0f, 1.0f) : 0.0f;
	*d++ = p_tiles_mode ? 1.0f : 0.0f;
	*d++ = p_water.reflects ? 1.0f : 0.0f;
	*d++ = p_water.refracts ? 0.0f : 1.0f;
	for (int i = 0; i < 8; i++) {
		*d++ = p_water.bands[i].x;
		*d++ = p_water.bands[i].y;
		*d++ = p_water.bands[i].z;
		*d++ = p_water.bands[i].w;
	}
	for (int i = 0; i < MAX_LENSES; i++) {
		*d++ = p_water.lenses[i].x;
		*d++ = p_water.lenses[i].y;
		*d++ = p_water.lenses[i].z;
		*d++ = p_water.lenses[i].w;
	}
	const Color colors[] = { p_water.sun, p_water.ambient };
	for (int i = 0; i < 2; i++) {
		*d++ = colors[i].r;
		*d++ = colors[i].g;
		*d++ = colors[i].b;
		*d++ = i == 0 ? (hits_supported && wants_hits() ? 1.0f : 0.0f) : (p_water.sky.is_valid() ? 1.0f : 0.0f);
	}
	const float sky_w[3] = { p_water.sky_border, p_water.sky_exposure, 0.0f };
	for (int r = 0; r < 3; r++) {
		*d++ = p_water.to_sky.rows[r].x;
		*d++ = p_water.to_sky.rows[r].y;
		*d++ = p_water.to_sky.rows[r].z;
		*d++ = sky_w[r];
	}
	*d++ = p_water.background.r;
	*d++ = p_water.background.g;
	*d++ = p_water.background.b;
	*d++ = 1.0f;
	*d++ = p_water.reflects ? (p_water.reflection < 0.0f ? p_water.refraction : p_water.reflection) : 0.0f;
	*d++ = p_water.mirror.is_valid() ? 1.0f : 0.0f;
	*d++ = 0.0f;
	*d++ = 0.0f;
	DEV_ASSERT(d - r_data == WATER_DATA_FLOATS);
}

void RTSunShadow::caustics(RID p_depth_texture, RID p_shadow, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, const WaterParams &p_water) {
	ERR_FAIL_COND(!is_water_ready());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	RD::TextureFormat tf = rd->texture_get_format(p_output);
	float data[WATER_DATA_FLOATS];
	_water_data(data, p_projection, p_camera, p_to_light_world, Size2i(tf.width, tf.height), p_water);
	rd->buffer_update(water_ubo[1], 0, sizeof(data), data);

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID repeat = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_detail(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ repeat, p_water.detail }));
	RD::Uniform u_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ nearest, p_shadow }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 4, p_output);
	RD::Uniform u_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, water_ubo[1]);
	RID shader_rd = water_shader.version_get_shader(water_version, 1);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, water_caustics_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(shader_rd, 0, u_depth, u_detail, u_in, u_out, u_data), 0);
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
}

void RTSunShadow::refract(RID p_depth_texture, RID p_color_copy, RID p_color, const Projection &p_projection, const Transform3D &p_camera, const WaterParams &p_water, const LocalVector<uint32_t> *p_tiles) {
	ERR_FAIL_COND(!is_water_ready() || tlas.is_null());
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	RD::TextureFormat tf = rd->texture_get_format(p_color);
	const bool tiles = p_tiles != nullptr;
	if (tiles && p_tiles->is_empty()) {
		return;
	}
	float data[WATER_DATA_FLOATS];
	_water_data(data, p_projection, p_camera, p_water.to_light, Size2i(tf.width, tf.height), p_water, tiles);
	rd->buffer_update(water_ubo[0], 0, sizeof(data), data);
	// The tile list (bound in both modes: the full pass leaves it unread).
	const uint32_t needed = tiles ? p_tiles->size() : 1;
	if (lens_tiles.is_null() || lens_tiles_size < needed) {
		if (lens_tiles.is_valid()) {
			rd->free_rid(lens_tiles);
		}
		lens_tiles_size = MAX(needed, 1024u);
		lens_tiles = rd->storage_buffer_create(sizeof(uint32_t) * lens_tiles_size);
	}
	if (tiles) {
		rd->buffer_update(lens_tiles, 0, sizeof(uint32_t) * p_tiles->size(), p_tiles->ptr());
	}

	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID repeat = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED);
	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_detail(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ repeat, p_water.detail }));
	RD::Uniform u_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ linear, p_color_copy }));
	RD::Uniform u_out(RD::UNIFORM_TYPE_IMAGE, 4, p_color);
	RD::Uniform u_data(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, water_ubo[0]);
	RD::Uniform u_tiles(RD::UNIFORM_TYPE_STORAGE_BUFFER, 6, lens_tiles);
	RID shader_rd = water_shader.version_get_shader(water_version, 0);
	LocalVector<RD::Uniform> uniforms = _hit_uniforms(p_water);
	if (no_mirror.is_null()) {
		RD::TextureFormat nf;
		nf.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
		nf.width = nf.height = 1;
		nf.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT;
		no_mirror = rd->texture_create(nf, RD::TextureView());
	}
	RD::Uniform u_mirror(RD::UNIFORM_TYPE_IMAGE, 14, p_water.mirror.is_valid() ? p_water.mirror : no_mirror);
	for (const RD::Uniform &u : { u_tlas, u_depth, u_detail, u_in, u_out, u_data, u_tiles, u_mirror }) {
		uniforms.push_back(u);
	}
	RID textures = _hits_set(shader_rd);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, water_refract_pipeline);
	rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache_vec(shader_rd, 0, uniforms), 0);
	rd->compute_list_bind_uniform_set(cl, textures, 1);
	if (tiles) {
		rd->compute_list_dispatch(cl, p_tiles->size(), 1, 1); // (a workgroup a tile)
	} else {
		rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	}
	rd->compute_list_end();
}

void RTSunShadow::_prune() {
	RenderingDevice *rd = RD::get_singleton();
	LocalVector<RID> gone;
	for (const KeyValue<RID, DeformedEntry> &e : deformed_cache) {
		if (frame - e.value.last_used > 600 || !rd->acceleration_structure_is_valid(e.value.blas)) {
			gone.push_back(e.key);
		}
	}
	for (const RID &k : gone) {
		structures_changed = true;
		RID blas = deformed_cache[k].blas;
		if (rd->acceleration_structure_is_valid(blas)) {
			rd->free_rid(blas);
		}
		deformed_cache.erase(k);
	}
	LocalVector<void *> old;
	for (const KeyValue<void *, BLASEntry> &e : blas_cache) {
		if (frame - e.value.last_used > 600) {
			old.push_back(e.key);
		}
	}
	for (void *k : old) {
		structures_changed = true;
		RID blas = blas_cache[k].blas;
		if (rd->acceleration_structure_is_valid(blas)) {
			rd->free_rid(blas);
		}
		blas_cache.erase(k);
	}
}

Color RTSunShadow::material_albedo(RID p_material, bool p_coverage) {
	const Color fallback(0.5, 0.5, 0.5, -1.0);
	if (p_material.is_null() || !initialized) {
		return fallback;
	}
	// (Off: a hit shows its colour alone, as it always did, though its texture was meant to count.)
	const bool textured = GLOBAL_GET_CACHED(bool, "rendering/environment/screen_space_reflection/ray_traced_hit_textures");
	MaterialEntry *e = materials.getptr(p_material);
	if (e && e->textured == textured && frame - e->checked < 240) {
		return Color(e->color.r, e->color.g, e->color.b, float(e->slot));
	}
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	MaterialStorage::ShaderData *sd = material_storage->material_get_shader_data(p_material);
	MaterialEntry entry;
	entry.checked = frame;
	entry.textured = textured;
	entry.color = Color(1, 1, 1);
	bool has_color = false;
	if (sd) {
		// The first source_color colour and the first source_color texture (by declaration order).
		const ShaderLanguage::ShaderNode::Uniform *color_u = nullptr;
		const ShaderLanguage::ShaderNode::Uniform *texture_u = nullptr;
		const ShaderLanguage::ShaderNode::Uniform *hit_u = nullptr; // The texture traced rays read at their hits.
		StringName color_name;
		StringName texture_name;
		StringName hit_name;
		for (const KeyValue<StringName, ShaderLanguage::ShaderNode::Uniform> &kv : sd->uniforms) {
			const ShaderLanguage::ShaderNode::Uniform &u = kv.value;
			if (u.scope != ShaderLanguage::ShaderNode::Uniform::SCOPE_LOCAL) {
				continue;
			}
			// (A texture's source_color is `use_color`: its hint says only what stands in for a missing one.)
			if (textured && u.type == ShaderLanguage::TYPE_SAMPLER2D && u.use_color && (texture_u == nullptr || u.order < texture_u->order)) {
				texture_u = &u;
				texture_name = kv.key;
			}
			if (u.type == ShaderLanguage::TYPE_SAMPLER2D && u.use_color && (hit_u == nullptr || u.order < hit_u->order)) {
				hit_u = &u;
				hit_name = kv.key;
			}
			if (u.hint != ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR) {
				continue;
			}
			if ((u.type == ShaderLanguage::TYPE_VEC3 || u.type == ShaderLanguage::TYPE_VEC4) && (color_u == nullptr || u.order < color_u->order)) {
				color_u = &u;
				color_name = kv.key;
			}
		}
		if (color_u) {
			Variant v = material_storage->material_get_param(p_material, color_name);
			if (v.get_type() == Variant::NIL) {
				v = sd->get_default_parameter(color_name);
			}
			if (v.get_type() == Variant::COLOR) {
				entry.color = Color(v).srgb_to_linear();
				has_color = true;
			}
		}
		// The probe's average (texture_u) and the hits' own lookup (hit_u) find their texture the same way.
		const auto find_texture = [&](const StringName &p_name) -> RID {
			Variant v = material_storage->material_get_param(p_material, p_name);
			RID tex;
			if (v.get_type() == Variant::RID) {
				tex = v;
			} else if (v.get_type() == Variant::OBJECT) {
				Object *o = v;
				if (o) {
					tex = o->call(SNAME("get_rid"));
				}
			}
			if (tex.is_null() && sd->default_texture_params.has(p_name) && sd->default_texture_params[p_name].has(0)) {
				tex = sd->default_texture_params[p_name][0];
			}
			RID rd_tex;
			if (tex.is_valid()) {
				TextureStorage *texture_storage = TextureStorage::get_singleton();
				rd_tex = texture_storage->texture_get_rd_texture(tex, true);
				if (rd_tex.is_null()) {
					rd_tex = texture_storage->texture_get_rd_texture(tex, false);
				}
			}
			return rd_tex;
		};
		if (hit_u) {
			entry.texture = find_texture(hit_name);
		}
		if (texture_u) {
			const RID rd_tex = find_texture(texture_name);
			{
				if (rd_tex.is_valid()) {
					// (a cut-out material's average is by coverage: its empty texels are not black leaves)
					const Pair<RID, bool> key(rd_tex, p_coverage);
					int *slot = texture_slots.getptr(key);
					if (slot) {
						entry.slot = *slot;
					} else if (next_material_slot < MAX_MATERIAL_SLOTS && probe_pipeline.is_valid()) {
						entry.slot = int(next_material_slot++);
						texture_slots.insert(key, entry.slot);
						pending_probes.push_back(Probe{ entry.slot, rd_tex, p_coverage });
					}
				}
			}
		}
	}
	if (!has_color && entry.slot < 0) {
		entry.color = Color(0.5, 0.5, 0.5); // Nothing known: a mid grey.
	}
	if (e) {
		entry.index = e->index; // (GODOT-28: the albedo index a TLAS instance names stays)
	}
	materials[p_material] = entry;
	return Color(entry.color.r, entry.color.g, entry.color.b, float(entry.slot));
}

uint32_t RTSunShadow::material_albedo_index(RID p_material, bool p_coverage) {
	if (p_material.is_null() || !initialized) {
		return 0;
	}
	const Color c = material_albedo(p_material, p_coverage);
	MaterialEntry *e = materials.getptr(p_material);
	if (e == nullptr) {
		return 0;
	}
	if (albedo_table.is_empty()) {
		// Index 0: no material known, a mid grey without a texture average.
		albedo_table.push_back(0.5f);
		albedo_table.push_back(0.5f);
		albedo_table.push_back(0.5f);
		albedo_table.push_back(-1.0f);
	}
	if (e->index == 0) {
		if (albedo_table.size() / 4 >= MAX_ALBEDO_INDEX) {
			return 0;
		}
		e->index = albedo_table.size() / 4;
		albedo_table.resize(albedo_table.size() + 4);
	}
	float *d = albedo_table.ptr() + e->index * 4;
	d[0] = c.r;
	d[1] = c.g;
	d[2] = c.b;
	d[3] = c.a;
	return e->index;
}

void RTSunShadow::_run_probes() {
	if (pending_probes.is_empty() || probe_pipeline.is_null()) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED);
	RID shader_rd = probe_shader.version_get_shader(probe_version, 0);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, probe_pipeline);
	// A few each frame, so a new map does not stall one.
	uint32_t done = 0;
	while (!pending_probes.is_empty() && done < 64) {
		Probe p = pending_probes[pending_probes.size() - 1];
		pending_probes.resize(pending_probes.size() - 1);
		if (!rd->texture_is_valid(p.texture)) {
			continue;
		}
		RD::TextureFormat tf = rd->texture_get_format(p.texture);
		if (tf.texture_type != RD::TEXTURE_TYPE_2D) {
			continue;
		}
		RD::Uniform u_tex(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ linear, p.texture }));
		RD::Uniform u_out(RD::UNIFORM_TYPE_STORAGE_BUFFER, 1, material_average_buffer);
		uint32_t pc[4] = { uint32_t(p.slot), p.coverage ? 1u : 0u, 0, 0 };
		rd->compute_list_bind_uniform_set(cl, uniform_set_cache->get_cache(shader_rd, 0, u_tex, u_out), 0);
		rd->compute_list_set_push_constant(cl, pc, sizeof(pc));
		rd->compute_list_dispatch(cl, 1, 1, 1);
		rd->compute_list_add_barrier(cl);
		done++;
	}
	rd->compute_list_end();
}

// Command R-0466 #3: the smoke as drawn.

void RTSunShadow::begin_smoke(RID p_sheets) {
	smoke_quads.clear();
	smoke_count = 0;
	smoke_sheets = p_sheets;
}

void RTSunShadow::add_smoke(const SmokeQuad &p_quad) {
	if (smoke_blas.is_null() || smoke_count >= MAX_SMOKE || p_quad.width <= 0.0f || p_quad.height <= 0.0f || p_quad.tint[3] <= 0.0f) {
		return;
	}
	smoke_quads.push_back(p_quad);
	smoke_count++;
}

bool RTSunShadow::_smoke_build(const Vector3 &p_to_light) {
	RenderingDevice *rd = RD::get_singleton();
	if (smoke_blas.is_null() || smoke_pipeline.is_null()) {
		return false;
	}
	if (smoke_count == 0) {
		return _instances_build(smoke_tlas, smoke_tlas_capacity, thin_instances); // (thin casters alone)
	}
	// The quads face the sun: across it, "up" is the world's up as the sun sees it.
	const Vector3 l = p_to_light.normalized();
	Vector3 up = Vector3(0, 1, 0) - l * l.y;
	if (up.length_squared() < 1e-4f) {
		up = Vector3(0, 0, 1) - l * l.z; // (the sun overhead)
	}
	up.normalize();
	const Vector3 across = up.cross(l).normalized();
	smoke_corner_data.resize(MAX_SMOKE * 6 * 3);
	memset(smoke_corner_data.ptr(), 0, smoke_corner_data.size() * sizeof(float));
	smoke_quad_data.resize(MAX(smoke_count, 1u) * 16);
	static const float corners[6][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
	for (uint32_t q = 0; q < smoke_count; q++) {
		const SmokeQuad &quad = smoke_quads[q];
		const float c = Math::cos(quad.turn), s = Math::sin(quad.turn);
		float *w = smoke_corner_data.ptr() + q * 18;
		for (int k = 0; k < 6; k++) {
			// As the sprite shader turns its corners: r = rotate(corner, turn) * size, across stretched by the aspect.
			const float x = (corners[k][0] * c - corners[k][1] * s) * quad.width;
			const float y = (corners[k][0] * s + corners[k][1] * c) * quad.height;
			const Vector3 p = quad.center + across * x + up * y;
			w[k * 3 + 0] = p.x;
			w[k * 3 + 1] = p.y;
			w[k * 3 + 2] = p.z;
		}
		float *d = smoke_quad_data.ptr() + q * 16;
		memcpy(d, quad.cell, 4 * sizeof(float));
		memcpy(d + 4, quad.frames, 4 * sizeof(float));
		memcpy(d + 8, quad.tint, 4 * sizeof(float));
		memcpy(d + 12, quad.shape, 4 * sizeof(float));
	}
	rd->buffer_update(smoke_vertices, 0, smoke_corner_data.size() * sizeof(float), smoke_corner_data.ptr());
	rd->buffer_update(smoke_buffer, 0, smoke_count * 16 * sizeof(float), smoke_quad_data.ptr());
	if (rd->blas_build(smoke_blas) != OK) {
		return false;
	}
	RD::AccelerationStructureInstance inst;
	inst.blas = smoke_blas;
	inst.id = 0;
	thin_instances.push_back(inst);
	const bool built = _instances_build(smoke_tlas, smoke_tlas_capacity, thin_instances);
	thin_instances.resize(thin_instances.size() - 1);
	return built;
}

void RTSunShadow::_camera_constants(PushConstant &r_pc, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world) {
	Projection correction;
	correction.set_depth_correction(true);
	const Projection proj = correction * p_projection;
	const Projection inv = proj.inverse();
	// z_lin = A / (depth + B) for a perspective projection (reverse-Z, corrected).
	const float c2w = inv.columns[2][3];
	r_pc.proj[0] = 1.0f / proj.columns[0][0];
	r_pc.proj[1] = 1.0f / proj.columns[1][1];
	r_pc.proj[2] = proj.columns[2][0];
	r_pc.proj[3] = proj.columns[2][1];
	r_pc.depth_sun[0] = Math::abs(c2w) > 1e-12f ? Math::abs(inv.columns[3][2] / c2w) : 1.0f;
	r_pc.depth_sun[1] = Math::abs(c2w) > 1e-12f ? inv.columns[3][3] / c2w : 0.0f;
	float *rows[3] = { r_pc.cam_row0, r_pc.cam_row1, r_pc.cam_row2 };
	for (int r = 0; r < 3; r++) {
		rows[r][0] = p_camera.basis.rows[r][0];
		rows[r][1] = p_camera.basis.rows[r][1];
		rows[r][2] = p_camera.basis.rows[r][2];
		rows[r][3] = p_camera.origin[r];
		r_pc.light_dir_bias[r] = p_to_light_world[r];
	}
}

bool RTSunShadow::smoke_shadow(RID p_depth_texture, RID p_traced, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, bool p_apart) {
	if (!has_see_through() || smoke_tint.is_null() || !_smoke_build(p_to_light_world)) {
		return false;
	}
	_floats_upload(thin_buffer, thin_capacity, thin_data);
	_alpha_upload();
	RENDER_TIMESTAMP("RT Smoke Shadow");
	RenderingDevice *rd = RD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	PushConstant pc = {};
	_camera_constants(pc, p_projection, p_camera, p_to_light_world);
	pc.depth_sun[2] = GLOBAL_GET_CACHED(float, "rendering/raytracing/volume_shadows_floor");
	pc.depth_sun[3] = p_apart ? 1.0f : 0.0f;
	pc.light_dir_bias[3] = GLOBAL_GET_CACHED(float, "rendering/raytracing/volume_shadows_scatter");
	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RD::Uniform u_tlas(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, smoke_tlas);
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture }));
	RD::Uniform u_traced(RD::UNIFORM_TYPE_IMAGE, 2, p_traced);
	RD::Uniform u_quads(RD::UNIFORM_TYPE_STORAGE_BUFFER, 3, smoke_buffer);
	RD::Uniform u_sheets(RD::UNIFORM_TYPE_TEXTURE, 4, smoke_sheets.is_valid() ? smoke_sheets : TextureStorage::get_singleton()->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE));
	RD::Uniform u_sampler(RD::UNIFORM_TYPE_SAMPLER, 5, material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED));
	RD::Uniform u_tint(RD::UNIFORM_TYPE_IMAGE, 6, smoke_tint);
	RD::Uniform u_thin(RD::UNIFORM_TYPE_STORAGE_BUFFER, 7, thin_buffer);
	RD::Uniform u_records(RD::UNIFORM_TYPE_STORAGE_BUFFER, 8, alpha_records_buffer);
	RD::Uniform u_geometry(RD::UNIFORM_TYPE_STORAGE_BUFFER, 9, alpha_geometry_buffer);
	RD::Uniform u_textures = _alpha_textures_uniform(10);
	RD::Uniform u_alpha_sampler(RD::UNIFORM_TYPE_SAMPLER, 11, material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED));
	RD::TextureFormat tf = rd->texture_get_format(p_traced);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, smoke_pipeline);
	rd->compute_list_bind_uniform_set(cl, UniformSetCacheRD::get_singleton()->get_cache(smoke_shader.version_get_shader(smoke_version, 0), 0, u_tlas, u_depth, u_traced, u_quads, u_sheets, u_sampler, u_tint, u_thin, u_records, u_geometry, u_textures, u_alpha_sampler), 0);
	rd->compute_list_set_push_constant(cl, &pc, sizeof(PushConstant));
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
	RENDER_TIMESTAMP("RT Smoke Shadow end");
	return true;
}

// Command R-0466 #4, #6: casters light passes, and glass.

static RD::AccelerationStructureInstance _see_through_instance(RID p_blas, const Transform3D &p_transform, uint32_t p_id) {
	RD::AccelerationStructureInstance inst;
	inst.blas = p_blas;
	inst.transform = p_transform;
	inst.id = p_id;
	inst.flags = RD::ACCELERATION_STRUCTURE_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT;
	return inst;
}

void RTSunShadow::begin_see_through() {
	thin_instances.clear();
	thin_data.clear();
	glass_instances.clear();
	glass_data.clear();
}

void RTSunShadow::add_thin(RID p_blas, const Transform3D &p_transform, const Color &p_passes, int p_alpha_record) {
	thin_instances.push_back(_see_through_instance(p_blas, p_transform, thin_instances.size() + 1));
	for (float x : { p_passes.r, p_passes.g, p_passes.b, float(p_alpha_record) }) {
		thin_data.push_back(x);
	}
}

void RTSunShadow::add_glass(RID p_blas, const Transform3D &p_transform, const Color &p_color, float p_ior, uint32_t p_surface) {
	glass_instances.push_back(_see_through_instance(p_blas, p_transform, glass_instances.size()));
	for (float x : { p_color.r, p_color.g, p_color.b, p_ior, float(p_surface), 0.0f, 0.0f, 0.0f }) {
		glass_data.push_back(x);
	}
}

bool RTSunShadow::_instances_build(RID &r_tlas, uint32_t &r_tlas_capacity, const LocalVector<RD::AccelerationStructureInstance> &p_instances) {
	RenderingDevice *rd = RD::get_singleton();
	if (p_instances.size() > r_tlas_capacity || r_tlas.is_null()) {
		if (r_tlas.is_valid()) {
			rd->free_rid(r_tlas);
		}
		r_tlas_capacity = MAX(Math::next_power_of_2(p_instances.size()), 16u);
		r_tlas = rd->tlas_create(r_tlas_capacity, RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT);
		ERR_FAIL_COND_V(r_tlas.is_null(), false);
	}
	return rd->tlas_build(r_tlas, Span<RD::AccelerationStructureInstance>(p_instances.ptr(), p_instances.size())) == OK;
}

void RTSunShadow::_floats_upload(RID &r_buffer, uint32_t &r_capacity, const LocalVector<float> &p_data) {
	RenderingDevice *rd = RD::get_singleton();
	if (p_data.size() > r_capacity || r_buffer.is_null()) {
		if (r_buffer.is_valid()) {
			rd->free_rid(r_buffer);
		}
		r_capacity = MAX(Math::next_power_of_2(p_data.size()), 64u);
		r_buffer = rd->storage_buffer_create(r_capacity * sizeof(float));
	}
	if (!p_data.is_empty()) {
		rd->buffer_update(r_buffer, 0, p_data.size() * sizeof(float), p_data.ptr());
	}
}

// The alpha-cut casters' cut-out textures, white where none.
RD::Uniform RTSunShadow::_alpha_textures_uniform(int p_binding) const {
	TextureStorage *texture_storage = TextureStorage::get_singleton();
	RD::Uniform u;
	u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
	u.binding = p_binding;
	const RID white = texture_storage->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
	for (uint32_t i = 0; i < 16; i++) {
		RID t = i < alpha_textures.size() ? texture_storage->texture_get_rd_texture(alpha_textures[i]) : RID();
		u.append_id(t.is_valid() ? t : white);
	}
	return u;
}

void RTSunShadow::glass(RID p_depth_texture, RID p_color_copy, RID p_color, const Projection &p_projection, const Transform3D &p_camera, const WaterParams &p_water) {
	ERR_FAIL_COND(tlas.is_null());
	if (glass_pipeline.is_null() || !has_glass() || !_instances_build(glass_tlas, glass_tlas_capacity, glass_instances)) {
		return;
	}
	RenderingDevice *rd = RD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	_floats_upload(glass_buffer, glass_capacity, glass_data);
	RD::TextureFormat tf = rd->texture_get_format(p_color);
	float data[WATER_DATA_FLOATS];
	_water_data(data, p_projection, p_camera, p_water.to_light, Size2i(tf.width, tf.height), p_water);
	if (glass_ubo.is_null()) {
		glass_ubo = rd->uniform_buffer_create(sizeof(data));
	}
	rd->buffer_update(glass_ubo, 0, sizeof(data), data);
	RID nearest = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID linear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	RID shader_rd = water_shader.version_get_shader(water_version, 2);
	LocalVector<RD::Uniform> uniforms = _hit_uniforms(p_water);
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ nearest, p_depth_texture })));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ linear, p_water.detail })));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ linear, p_color_copy })));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 4, p_color));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 5, glass_ubo));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 7, glass_tlas));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 8, glass_buffer));
	RID textures = _hits_set(shader_rd);
	RD::ComputeListID cl = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(cl, glass_pipeline);
	rd->compute_list_bind_uniform_set(cl, UniformSetCacheRD::get_singleton()->get_cache_vec(shader_rd, 0, uniforms), 0);
	rd->compute_list_bind_uniform_set(cl, textures, 1);
	rd->compute_list_dispatch_threads(cl, tf.width, tf.height, 1);
	rd->compute_list_end();
}

// R-0478: hits shaded where they are.

static uint64_t hits_used_frame = 0;

void RTSunShadow::hits_used() {
	hits_used_frame = RSG::rasterizer->get_frame_number();
}

bool RTSunShadow::wants_hits() {
	return hits_used_frame != 0 && RSG::rasterizer->get_frame_number() <= hits_used_frame + 2 && (GLOBAL_GET_CACHED(bool, "rendering/raytracing/water_refraction") || GLOBAL_GET_CACHED(bool, "rendering/raytracing/water_reflection") || is_glass_enabled());
}

uint32_t RTSunShadow::hit_surface(void *p_surface, RID p_material, bool p_unshaded) {
	if (!hits_supported) {
		return 0;
	}
	MeshStorage::RTSurfaceGeometry g;
	if (!MeshStorage::get_singleton()->mesh_surface_get_rt_geometry(p_surface, g)) {
		return 0;
	}
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	const uint64_t key = _mix64(uint64_t(uintptr_t(p_surface))) ^ (p_material.get_id() * 0x9E3779B97F4A7C15ull);
	const uint64_t version = p_material.is_valid() ? material_storage->material_get_rt_invalidation_counter(p_material) : 0;
	HitEntry *e = hit_entries.getptr(key);
	if (e && e->vertex_buffer == g.vertex_buffer && e->material_version == version && e->checked >= hits_redo_before && frame - e->checked < 600) {
		return e->index;
	}
	RendererSceneRenderImplementation::RT_GeometryData geometry;
	if (!RendererSceneRenderImplementation::rt_surface_hit_geometry(p_surface, geometry)) {
		return 0;
	}
	if (hit_table.is_empty()) {
		HitSurfaceGPU unknown = {}; // (no address: a mid grey, facing the ray)
		unknown.albedo[0] = unknown.albedo[1] = unknown.albedo[2] = 0.5f;
		hit_table.push_back(unknown);
	}
	if (e == nullptr) {
		HitEntry entry;
		entry.index = hit_table.size();
		hit_table.push_back(HitSurfaceGPU());
		e = &hit_entries.insert(key, entry)->value;
	}
	e->vertex_buffer = g.vertex_buffer;
	e->material_version = version;
	e->checked = frame;
	HitSurfaceGPU h = {};
	static_assert(sizeof(h.geometry) == sizeof(geometry));
	memcpy(h.geometry, &geometry, sizeof(geometry));
	h.uv[0] = h.uv[1] = 1.0f;
	const Color albedo = material_albedo(p_material);
	h.albedo[0] = albedo.r;
	h.albedo[1] = albedo.g;
	h.albedo[2] = albedo.b;
	h.albedo[3] = p_unshaded ? 1.0f : 0.0f;
	if (const MaterialEntry *me = materials.getptr(p_material); me && me->texture.is_valid()) {
		h.textures[0] = hit_textures.add_texture(me->texture) + 1; // (0: none)
	}
	if (p_material.is_valid()) {
		Variant glow = material_storage->material_get_param(p_material, "emission");
		Variant energy = material_storage->material_get_param(p_material, "emission_energy");
		const float times = energy.is_num() ? float(energy) : 1.0f;
		if (glow.get_type() == Variant::COLOR) {
			const Color c = Color(glow).srgb_to_linear() * times;
			h.emission[0] = c.r;
			h.emission[1] = c.g;
			h.emission[2] = c.b;
		}
		Variant scale = material_storage->material_get_param(p_material, "uv1_scale");
		Variant offset = material_storage->material_get_param(p_material, "uv1_offset");
		if (scale.get_type() == Variant::VECTOR3) {
			h.uv[0] = Vector3(scale).x;
			h.uv[1] = Vector3(scale).y;
		}
		if (offset.get_type() == Variant::VECTOR3) {
			h.uv[2] = Vector3(offset).x;
			h.uv[3] = Vector3(offset).y;
		}
	}
	hit_table[e->index] = h;
	hit_table_dirty = true;
	return e->index;
}

static bool _grow_buffer(RID &r_buffer, uint32_t &r_capacity, uint32_t p_bytes) {
	if (r_buffer.is_valid() && p_bytes <= r_capacity) {
		return false;
	}
	RenderingDevice *rd = RD::get_singleton();
	if (r_buffer.is_valid()) {
		rd->free_rid(r_buffer);
	}
	r_capacity = MAX(Math::next_power_of_2(p_bytes), 16384u);
	r_buffer = rd->storage_buffer_create(r_capacity);
	return true;
}

// What rt_hit_inc.glsl and the sky's radiance take in set 0 (uploaded where it changed).
LocalVector<RD::Uniform> RTSunShadow::_hit_uniforms(const WaterParams &p_water) {
	RenderingDevice *rd = RD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	if (hit_table.is_empty()) {
		HitSurfaceGPU unknown = {};
		unknown.albedo[0] = unknown.albedo[1] = unknown.albedo[2] = 0.5f;
		hit_table.push_back(unknown);
		hit_table_dirty = true;
	}
	if (_grow_buffer(hit_table_buffer, hit_table_capacity, hit_table.size() * sizeof(HitSurfaceGPU)) || hit_table_dirty) {
		rd->buffer_update(hit_table_buffer, 0, hit_table.size() * sizeof(HitSurfaceGPU), hit_table.ptr());
		hit_table_dirty = false;
	}
	if (_grow_buffer(hit_instance_buffer, hit_instance_capacity, MAX(hit_of_instance.size(), 1u) * sizeof(uint32_t)) || hit_instances_dirty) {
		if (!hit_of_instance.is_empty()) {
			rd->buffer_update(hit_instance_buffer, 0, hit_of_instance.size() * sizeof(uint32_t), hit_of_instance.ptr());
		}
		hit_instances_dirty = false;
	}
	RID sky = p_water.sky.is_valid() ? p_water.sky : TextureStorage::get_singleton()->texture_rd_get_default(sky_array ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
	LocalVector<RD::Uniform> uniforms;
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_TEXTURE, 9, sky));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER, 10, material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED)));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 11, hit_table_buffer));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 12, hit_instance_buffer));
	uniforms.push_back(RD::Uniform(RD::UNIFORM_TYPE_SAMPLER, 13, material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED)));
	return uniforms;
}

// The hits' textures, set 1 (the two modes' sets are laid out alike).
RID RTSunShadow::_hits_set(RID p_shader) {
	// (the first frame that shades hits: begin_scene() did not look for freed textures)
	const uint64_t before = hit_textures.get_version();
	hit_textures.begin_frame();
	if (hit_textures.get_version() != before) {
		hits_redo_before = frame + 1;
	}
	hit_textures.finalize(p_shader, 1);
	return hit_textures.get_uniform_set();
}
