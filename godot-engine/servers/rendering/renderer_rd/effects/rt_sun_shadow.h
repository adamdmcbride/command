/**************************************************************************/
/*  rt_sun_shadow.h                                                       */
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

#include "core/config/project_settings.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/renderer_rd/bindless_block.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_albedo_probe.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_ao.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_local_shadow.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_reflections.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_sun_shadow.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_sun_shadow_filter.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_smoke_shadow.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_volume_shadow.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_water.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/rt_sun_shadow_temporal.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/mesh_storage.h"
#include "servers/rendering/rendering_device.h"

namespace RendererRD {

// Ray-traced shadow of the sun (one directional light) for Forward+, on devices with
// hardware ray queries. Keeps one BLAS per mesh surface (built once, then compacted), builds the TLAS
// of the light's shadow casters when they change (RT-FAST: an unchanged frame keeps last frame's TLAS),
// and traces one shadow ray per pixel after the depth pre-pass.
class RTSunShadow {
public:
	struct Stats {
		uint32_t instances = 0;
		uint32_t blas_live = 0;
		uint32_t blas_built = 0;
		uint32_t skipped_surfaces = 0;
		uint32_t blas_compacted = 0; // This frame.
		bool tlas_refit = false; // This frame's TLAS was refit, not built.
		bool tlas_kept = false; // RT-FAST: nothing changed, last frame's TLAS was kept.
	};
	// RT-FAST: what changed in the caster instances against the last frame, counted since the last call
	// (kept: nothing, in any order; moved: transforms only, same order; reordered: the same instances in another order,
	// transforms changed too; changed: the set).
	struct ChangeCounts {
		uint32_t kept = 0;
		uint32_t moved = 0;
		uint32_t reordered = 0;
		uint32_t changed = 0;
	};
	void take_change_counts(ChangeCounts &r_counts) {
		r_counts = change_counts;
		change_counts = ChangeCounts();
	}
	void set_change_diagnostics(bool p_enable) { change_diagnostics = p_enable; }
	// Bytes of GPU memory in the BLAS cache: structures and the scratch buffers they keep.
	void get_blas_memory(uint64_t &r_structures, uint64_t &r_scratch, uint32_t &r_compacted) const;
	// TLAS refits and full builds since the last call.
	void take_tlas_counts(uint32_t &r_refits, uint32_t &r_builds) {
		r_refits = tlas_refit_count;
		r_builds = tlas_build_count;
		tlas_refit_count = 0;
		tlas_build_count = 0;
	}

	static bool is_supported();

	// Instance masks (RT-FAST): rays skip instances by mask, in traversal, not by any-hit work. Only shadow
	// casters reach the TLAS; shadows-only casters (cast_shadow = SHADOWS_ONLY) block the sun but are not
	// seen in traced AO or reflections. The shaders use the same values (rt_*.glsl).
	enum {
		MASK_VISIBLE_CASTER = 0x01,
		MASK_SHADOWS_ONLY_CASTER = 0x02,
		// Alpha-cut casters (leaves): sun rays test their cut-out in a second, non-opaque query; AO and reflection
		// rays see the visible ones whole, as before.
		MASK_ALPHA_CASTER = 0x04,
		MASK_ALPHA_VISIBLE = 0x08,
		MASK_THIN_CASTER = 0x10, // Light passes it (Command R-0466 #6): not in the sun's own queries.
		// In no shadow list (off screen, its shadow falling nowhere on it; or shadows off): only for what refracted and
		// reflected rays hit (rt_water.glsl) and, with the first, the shadow rays from there (rt_hit_inc.glsl).
		MASK_HIT_CASTER = 0x20,
		MASK_HIT_SHADOWLESS = 0x40,
		MASK_HIT_DRAWN = 0x80, // A caster above that is drawn as it casts.
		MASK_HIT_RAYS = MASK_HIT_CASTER | MASK_HIT_SHADOWLESS | MASK_HIT_DRAWN, // 0xE0
		MASK_HIT_SHADOW_RAYS = MASK_VISIBLE_CASTER | MASK_SHADOWS_ONLY_CASTER | MASK_ALPHA_CASTER | MASK_THIN_CASTER | MASK_HIT_CASTER, // 0x37
		MASK_SUN_SHADOW_RAYS = MASK_VISIBLE_CASTER | MASK_SHADOWS_ONLY_CASTER,
		MASK_AO_AND_REFLECTION_RAYS = MASK_VISIBLE_CASTER | MASK_ALPHA_VISIBLE,
	};

	RTSunShadow(bool p_sky_array = false); // p_sky_array: the sky's radiance is a texture array.
	~RTSunShadow();

	void begin_scene(uint64_t p_frame);
	// Returns the BLAS of a surface (built on first use) and the transform that decodes its stored positions.
	RID get_surface_blas(void *p_surface, Transform3D &r_decompress);
	// Likewise of one deformed (skinned or blend-shape) instance's surface: p_vertex_buffer holds its posed vertices, last
	// written in frame p_change. Kept per buffer and refit when its pose changes (a full build now and then); the builds
	// and refits are recorded together in end_scene().
	RID get_deformed_blas(void *p_surface, RID p_vertex_buffer, uint64_t p_change);
	// p_alpha_record: an alpha-cut caster's record (get_alpha_record()), or -1 for an opaque one.
	// p_albedo_index: the caster's material for shading reflection hits (material_albedo_index(); 0: none).
	void add_instance(RID p_blas, const Transform3D &p_transform, uint32_t p_mask = MASK_VISIBLE_CASTER, int p_alpha_record = -1, uint32_t p_albedo_index = 0);
	// RT-FAST alpha cut (rendering/raytracing/alpha_cut_shadows): the record of an alpha-cut surface, its UVs and indices
	// copied once (read back from the GPU without a wait; -1 until they arrive, and for surfaces that cannot be).
	// p_texture: the cut-out texture (a texture RID of the texture storage); alpha below p_threshold is cut.
	int get_alpha_record(void *p_surface, RID p_texture, float p_threshold, const Vector2 &p_uv_mul, const Vector2 &p_uv_add);
	static bool use_alpha_cut() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/alpha_cut_shadows"); }
	// RT-FAST: stable TLAS slots (rendering/raytracing/tlas_stable_slots, Metal). Each caster surface (a mesh
	// instance's, or a multimesh's elements) keeps its TLAS slots from frame to frame, so a frame whose casters move,
	// appear or vanish refits the TLAS (a Metal refit costs about 0.1 ms at any instance count; a build 0.3 to 0.6 ms
	// and more with the count) instead of building it. A full build every 30 frames, or once many slots were handed
	// out anew, keeps the tree tight. A slot nothing wrote this frame is emptied (mask 0, no size).
	bool use_slots() const { return slots_enabled; }
	// The slots of p_count elements of p_key (one instance's surface), valid until the next call.
	const uint32_t *get_slots(uint64_t p_key, uint32_t p_count);
	void set_slot(uint32_t p_slot, RID p_blas, const Transform3D &p_transform, uint32_t p_mask, int p_alpha_record = -1, uint32_t p_albedo_index = 0);
	void clear_slot(uint32_t p_slot); // An element hidden this frame.
	// A material's colour for shading reflection hits: its first source_color colour parameter in
	// rgb, and in a the slot of its first source_color texture's average (made on the GPU once;
	// -1 without one). Kept per material and looked at again every few seconds.
	// p_coverage: the material cuts out (alpha scissor or discard): its texture is averaged by alpha (R-0434).
	Color material_albedo(RID p_material, bool p_coverage = false);
	// The index of that colour in the table reflection hits read (the TLAS instance's custom index, bits 12-23;
	// GODOT-28). 0: no material, mid grey.
	uint32_t material_albedo_index(RID p_material, bool p_coverage = false);
	// The custom index's fields: an alpha-cut record plus one in bits 0-11, the albedo index in bits 12-23.
	static constexpr uint32_t MAX_ALPHA_RECORD_ID = 4095;
	static constexpr uint32_t MAX_ALBEDO_INDEX = 4096;
	// Builds the TLAS. False when there is nothing to trace.
	bool end_scene();
	// RT-REVISIT-B: with stable slots, a storage buffer of 3 vec4 rows per TLAS instance (by slot): this frame's
	// world to the last frame's, for the casters that moved; identity for the rest; zero where unknown (a slot
	// new this frame or holding another caster). RID() without slots. Uploaded when called, once a frame.
	RID get_instance_motion();

	// Traces into p_traced (RG16F: visibility, hit distance), then filters into p_output (R8).
	// p_sun_angle is the sun's angular diameter in radians (0: hard shadows, no filter).
	// p_filter = false leaves p_output to another pass (the denoiser, RTShadowDenoiser). p_rays_per_pixel_divisor
	// 2 or 4 (with the denoiser): rays for half or a quarter of the pixels a frame, in turn; p_traced keeps the rest.
	void trace(RID p_depth_texture, RID p_traced, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, float p_normal_offset, float p_sun_angle, uint32_t p_frame, bool p_filter = true, int p_rays_per_pixel_divisor = 1);
	// The filtered visibility accumulated over frames (ray_traced_temporal): p_filtered and p_history_prev (RG16F:
	// visibility, linear depth) into p_history and p_output (R8). p_blend: this frame's share.
	bool is_temporal_ready() const { return temporal_pipeline.is_valid(); }
	void accumulate(RID p_depth_texture, RID p_filtered, RID p_history_prev, RID p_history, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Projection &p_prev_projection, const Transform3D &p_prev_camera, bool p_history_valid, float p_blend);
	// The TLAS (always valid once supported: an empty scene is one far-away triangle).
	RID get_tlas() const { return tlas; }

	// Ambient occlusion traced against the same TLAS, in place of SSAO: into p_traced (RG16F, half
	// resolution), then blurred into p_output (R8, full resolution; SSAO's texture).
	// p_radius in world units; p_intensity and p_power as SSAO's.
	// R-0434: rays per half-size pixel; with history_out, they turn each frame and are accumulated
	// (history_in: last frame's, valid when history_valid; reproject: this frame's view to last frame's clip).
	struct AOInputs {
		RID depth;
		RID traced;
		RID output;
		Projection projection;
		Transform3D camera;
		float radius = 1.0;
		float intensity = 2.0;
		float power = 1.5;
		uint32_t frame = 0;
		uint32_t rays = 4;
		uint32_t max_frames = 8;
		RID history_in;
		RID history_out;
		bool history_valid = false;
		Projection reproject;
	};
	void trace_ao(const AOInputs &p_inputs);
	bool is_ao_ready() const { return ao_initialized; }

	// Reflections traced against the same TLAS, in place of SSR; writes SSR's output (RGBA16F, full size).
	// Full size (trace_color invalid; rt-2, R-0408): one mirror ray a pixel, colour from last_frame (SSR's
	// last-frame buffer, mipmapped) where the reflected point was on screen.
	// Half size (R-0434): one ray per 2x2 pixels from the surface's GGX lobe into trace_color/trace_aux, then a
	// temporal pass (history_*_in: last frame's, history_*_out: this frame's) and a depth- and normal-aware
	// upsample into output. Only pixels rougher than roughness_cutoff are left out (the material mask).
	// shade_hits: where the reflected point was not on the last frame's screen (off screen or hidden),
	// shade the hit itself, as Apple's hybrid renderer does: the instance's albedo lit by the sun (a
	// shadow ray from the hit) and the scene's ambient light (scene_data_ubo and radiance: the sky's light
	// as the scene shader takes it; else ambient). to_light, sun_color, ambient: linear, world.
	struct ReflectionInputs {
		RID depth;
		RID normal_roughness;
		RID last_frame;
		RID output;
		Projection projection;
		Transform3D camera;
		Projection world_to_last_clip;
		float max_distance = 1000.0;
		uint32_t frame = 0;
		bool shade_hits = false;
		Vector3 to_light = Vector3(0, 1, 0);
		Color sun_color;
		Color ambient;
		RID scene_data_ubo;
		RID radiance;
		float max_roughness_lod = 4.0;
		float roughness_cutoff = 0.7;
		float min_history_weight = 0.05;
		RID trace_color; // Half size; invalid for the full-size path.
		RID trace_aux;
		RID dummy_aux;
		RID history_color_in;
		RID history_aux_in;
		RID history_color_out;
		RID history_aux_out;
		bool history_valid = false;
		bool camera_cut = false;
		float intensity = 1.0f; // RENDER-PLAN-1: the drawing controller fades them in and out (0 to 1).
	};
	void trace_reflections(const ReflectionInputs &p_inputs);
	bool is_reflections_ready() const { return reflections_pipeline.is_valid(); }

	// Shadows of the local (omni and spot) lights, traced against the same TLAS: the share of their
	// unshadowed light that reaches each pixel, into p_traced (RG16F, half resolution), then filtered
	// into p_output (R8, full resolution), which the scene shader multiplies their light by.
	// p_omni_lights / p_spot_lights: the light storage's buffers (view-space LightData).
	void trace_local_shadows(RID p_depth_texture, RID p_traced, RID p_output, RID p_omni_lights, RID p_spot_lights, uint32_t p_omni_count, uint32_t p_spot_count, const Projection &p_projection, const Transform3D &p_camera, uint32_t p_rays, uint32_t p_frame, float p_strength = 1.0f);
	bool is_local_shadows_ready() const { return local_trace_pipeline.is_valid() && local_filter_pipeline.is_valid(); }
	// RT-VOL: shadows of see-through volumes (smoke, dust, explosion clouds: the game's proxies, one sphere a puff).
	// Gathered each frame between begin_scene() and end_scene() into a TLAS of their own (the casters' TLAS keeps its
	// kept/refit frames); trace() then takes the light through them between its trace and its filter.
	void begin_volumes();
	// A puff: its centre, radius, and how much of the light a ray through its centre loses (0..1).
	void add_volume(const Vector3 &p_center, float p_radius, float p_opacity);
	// Builds the volumes' TLAS and uploads the puffs; false when there are none.
	bool end_volumes();
	uint32_t get_volume_count() const { return volume_count; }
	// Command R-0466 #3: the smoke as drawn (rendering/raytracing/volume_shadows_traced): each puff a quad facing the
	// sun with its sprite sheet's cover and colour, all in one acceleration structure rebuilt each frame (the quads
	// past the frame's count collapse to nothing, so its size never changes). Gathered with the volumes.
	static constexpr uint32_t MAX_SMOKE = 1024;
	struct SmokeQuad {
		Vector3 center;
		float width = 0.0f; // The drawn sprite's size (times its aspect across).
		float height = 0.0f;
		float turn = 0.0f; // Its turn in its own plane.
		float cell[4]; // Sheet layer, mix of the two frames, 1 / columns, 1 / rows.
		float frames[4]; // First frame's column and row, second's.
		float tint[4]; // The smoke's colour, and its cover's scale.
		float shape[4]; // x: 1 where the cell's edge is rounded off.
	};
	static bool is_smoke_traced() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/volume_shadows_traced"); }
	void begin_smoke(RID p_sheets);
	void add_smoke(const SmokeQuad &p_quad);
	uint32_t get_smoke_count() const { return smoke_count; }
	// The tint image (RGBA8, the traced visibility's size) the smoke pass writes this frame; null: no smoke pass.
	void set_smoke_tint(RID p_tint) { smoke_tint = p_tint; }
	// Command R-0466 #6: casters that let light through, coloured; they leave the sun's own queries (their mask in the
	// casters' TLAS) for the see-through pass's structure. p_alpha_record: as add_instance()'s.
	static bool is_thin_enabled() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/thin_transmission"); }
	void begin_see_through();
	void add_thin(RID p_blas, const Transform3D &p_transform, const Color &p_passes, int p_alpha_record = -1);
	bool has_see_through() const { return smoke_count > 0 || !thin_instances.is_empty(); }
	// Command R-0466 #4: glass meshes, for glass() (their colour, linear, and index of refraction).
	static bool is_glass_enabled() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/glass_refraction"); }
	void add_glass(RID p_blas, const Transform3D &p_transform, const Color &p_color, float p_ior, uint32_t p_surface);
	// R-0478: what refracted and reflected rays shade where they hit (rt_hit_inc.glsl): a mesh surface's layout and
	// its material, kept per pair; 0: unknown. set_hit_surface(): that of the instances given next.
	// Only while water or glass is traced: a pass that shades hits ran within the last frames (hits_used()).
	static bool wants_hits();
	static void hits_used();
	uint32_t hit_surface(void *p_surface, RID p_material, bool p_unshaded);
	void set_hit_surface(uint32_t p_index) { next_hit_surface = p_index; }
	bool has_glass() const { return !glass_instances.is_empty(); }
	bool is_smoke_drawn() const { return smoke_drawn; }
	// The pass on its own (rt_smoke_shadow.glsl says what it takes and gives): p_traced (RG16F, one texel a pixel) is
	// read and written, the tint image written. False where there is no smoke, or no tint image to write.
	// p_apart: p_traced is left alone (its texels are not pixels); the tint then holds all of the light's loss.
	bool smoke_shadow(RID p_depth_texture, RID p_traced, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, bool p_apart = false);
	static bool is_volume_shadows_enabled() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/volume_shadows"); }
	// RT-VOL: the puffs found through a grid across the sun's rays (built on the CPU; the default: same picture, a
	// fifteenth of the cost) instead of a TLAS of puff hulls rebuilt each frame.
	static bool is_volume_grid() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/volume_shadows_grid"); }
	static bool is_translucency_enabled() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/translucency"); }

	// RT-VOL: the water's and the refractive spheres' state, from the game's global shader parameters (rt_water*,
	// rt_lens*; see the forward renderer's _rt_water_params()).
	static constexpr int MAX_LENSES = 64; // Refractive spheres (shields) a frame: rt_water.glsl's Data.lenses.
	struct WaterParams {
		bool water = false; // A water plane with waves (band_count > 0).
		float level = 0.0f;
		float time = 0.0f;
		float gravity = 36.0f;
		int band_count = 0;
		float ior = 1.333f;
		float caustic_strength = 0.0f;
		float ripple_layers = 2.0f;
		bool refracts = true;
		bool reflects = false;
		float refraction = 1.0f; // How much of the bent picture is shown (the game fades it with the camera's height).
		Vector4 bands[8];
		Color deep;
		RID detail; // RD texture of the ripples' normal map (the default normal texture without one).
		int lens_count = 0;
		float lens_ior = 1.0f;
		Vector4 lenses[MAX_LENSES];
		float reflection = -1.0f; // rt_water_over: how much of the reflection is shown. Below 0: as much as the refraction.
		RID mirror; // rt_water_mirror: an RD texture the reflection goes into (and not into the colour), or none.
		// For hits that are not on screen.
		Vector3 to_light = Vector3(0, 1, 0);
		Color sun;
		Color ambient;
		Basis to_sky; // World to sky.
		RID sky; // Its radiance (RD texture); null: the background's colour.
		float sky_border = 0.0f;
		float sky_exposure = 1.0f;
		Color background;
	};
	// Sun caustics under the water: p_shadow (the filtered visibility) times the caustic into p_output (R16F).
	void caustics(RID p_depth_texture, RID p_shadow, RID p_output, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, const WaterParams &p_water);
	// Refraction through the water and the lenses: reads p_color_copy (this frame's opaque colour), writes the bent
	// pixels into p_color (the same picture, RGBA16F). p_tiles: without the water (R-0448, shields alone), the 8x8
	// tiles the lenses cover on screen (x | y << 16); only those are dispatched. Null: every pixel (the water).
	void refract(RID p_depth_texture, RID p_color_copy, RID p_color, const Projection &p_projection, const Transform3D &p_camera, const WaterParams &p_water, const LocalVector<uint32_t> *p_tiles = nullptr);
	// What is behind the glass meshes, bent by them: as refract(), in place.
	void glass(RID p_depth_texture, RID p_color_copy, RID p_color, const Projection &p_projection, const Transform3D &p_camera, const WaterParams &p_water);
	bool is_water_ready() const { return water_refract_pipeline.is_valid() && water_caustics_pipeline.is_valid(); }

	const Stats &get_stats() const { return stats; }
	// RT-FAST: rendering/raytracing/opaque_intersector (default on). Off traces the same rays through the
	// RT_QUERY_LOOP variants, which Metal compiles to intersection_query (A/B and fallback; Vulkan: the same).
	static bool use_opaque_intersector() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/opaque_intersector"); }
	static bool is_heatmap_enabled() { return GLOBAL_GET_CACHED(bool, "rendering/raytracing/debug_traversal_heatmap"); }

private:
	struct PushConstant {
		float proj[4];
		float depth_sun[4];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float light_dir_bias[4];
	};
	static_assert(sizeof(PushConstant) == 96);

	// The sun's trace: PushConstant and the cloud shadow (world x, z of the texture's corner, 1 / its x and z size;
	// strength, then unused).
	struct TracePushConstant {
		PushConstant base;
		float cloud_rect[4];
		float cloud_strength[4];
	};
	static_assert(sizeof(TracePushConstant) == 128);
	struct TemporalPushConstant {
		float proj[4];
		float prev_proj[4];
		float reproject_row0[4];
		float reproject_row1[4];
		float reproject_row2[4];
		float depth_blend[4];
	};

	struct AOPushConstant {
		float proj[4];
		float depth_sun[4];
		float cam_row0[4];
		float cam_row1[4];
		float cam_row2[4];
		float light_dir_bias[4];
		float rays[4];
	};
	static_assert(sizeof(AOPushConstant) == 112);
	struct AOTemporalPushConstant {
		float reproject[16];
		float proj[4];
		float depth_ab[4];
		float shape[4];
	};
	static_assert(sizeof(AOTemporalPushConstant) == 112);

	struct FilterPushConstant {
		float projection_info[4];
		float screen_size[2];
		float frame;
		float max_radius_px;
		float trust_penumbra_px; // Penumbras under this many pixels keep the ray as it is (0: blurred, as before).
		float pad[3];
	};

	struct BLASEntry {
		RID blas;
		RID vertex_buffer;
		Transform3D decompress;
		uint64_t last_used = 0;
		bool compact_pending = false;
		bool compacted = false;
	};

	struct DeformedEntry {
		RID blas;
		uint64_t change = 0; // The frame of the pose it holds.
		uint64_t last_used = 0;
		uint32_t refits = 0; // Since its last full build.
	};
	static constexpr uint32_t DEFORMED_REFITS = 120;
	HashMap<RID, DeformedEntry> deformed_cache; // By the posed vertex buffer (an instance with motion vectors has two).
	LocalVector<RID> deformed_builds;
	LocalVector<RID> deformed_refits;
	void _deformed_build();

	RtSunShadowShaderRD shader;
	RID shader_version;
	RID pipeline;
	RID pipeline_query; // RT_QUERY_LOOP: intersection_query on Metal (A/B, fallback).
	RID pipeline_heatmap; // RT_HEATMAP: debug traversal heatmap.
	RID sparse_pipelines[2]; // One ray for 2 or 4 pixels a frame (opaque rays).
	RtSunShadowFilterShaderRD filter_shader;
	RID filter_version;
	RID filter_pipeline;
	RtSunShadowTemporalShaderRD temporal_shader;
	RID temporal_version;
	RID temporal_pipeline;
	RtAoShaderRD ao_shader;
	RID ao_version;
	RID ao_trace_pipeline;
	RID ao_trace_query_pipeline;
	RID ao_filter_pipeline;
	RID ao_temporal_pipeline;
	bool ao_initialized = false;
	RtLocalShadowShaderRD local_shader;
	RID local_version;
	RID local_trace_pipeline;
	RID local_filter_pipeline;
	RtReflectionsShaderRD reflections_shader;
	RID reflections_version;
	RID reflections_pipeline;
	RID reflections_query_pipeline;
	RID reflections_temporal_pipeline;
	RID reflections_resolve_pipeline;
	RID reflections_ubo;
	static constexpr uint32_t REFLECTIONS_UBO_FLOATS = 16 * 3 + 4 * 8; // (the last vec4: the intensity)

	// Reflection hit shading: an albedo per TLAS instance (its custom index), and texture averages.
	struct MaterialEntry {
		Color color;
		int slot = -1;
		RID texture;
		uint64_t checked = 0;
		uint32_t index = 0; // In albedo_table (0: not given one yet).
		bool textured = false; // Its texture was looked for (ray_traced_hit_textures).
	};
	static constexpr uint32_t MAX_MATERIAL_SLOTS = 4096;
	HashMap<RID, MaterialEntry> materials;
	struct ProbeKeyHasher {
		static _FORCE_INLINE_ uint32_t hash(const Pair<RID, bool> &p_key) { return hash_murmur3_one_64(p_key.first.get_id() * 2 + (p_key.second ? 1 : 0)); }
	};
	HashMap<Pair<RID, bool>, int, ProbeKeyHasher> texture_slots;
	struct Probe {
		int slot = -1;
		RID texture;
		bool coverage = false;
	};
	uint32_t next_material_slot = 0;
	LocalVector<Probe> pending_probes;
	LocalVector<float> albedo_table; // 4 floats per material index (GODOT-28; was one per instance).
	RID instance_albedo_buffer;
	uint32_t instance_albedo_capacity = 0;
	RID material_average_buffer;
	RtAlbedoProbeShaderRD probe_shader;
	RID probe_version;
	RID probe_pipeline;
	void _run_probes();
	// RT-VOL
	RtVolumeShadowShaderRD volume_shader;
	RID volume_version;
	RID volume_pipeline;
	RID volume_grid_pipeline;
	RID grid_buffer;
	uint32_t grid_capacity = 0; // In uints.
	LocalVector<uint32_t> grid_data;
	bool volume_grid = false; // This frame's puffs are found by the grid.
	void _build_volume_grid(const Vector3 &p_to_light);
	RID volume_vertices; // The puffs' hull: an icosahedron round the unit sphere (frees volume_blas with it).
	RID volume_blas;
	RID volume_tlas;
	uint32_t volume_tlas_capacity = 0;
	RID puff_buffer;
	uint32_t puff_capacity = 0;
	LocalVector<RD::AccelerationStructureInstance> volume_instances;
	LocalVector<float> puff_data;
	uint32_t volume_count = 0;
	// Command R-0466 #3: the smoke as drawn.
	RtSmokeShadowShaderRD smoke_shader;
	RID smoke_version;
	RID smoke_pipeline;
	RID smoke_vertices; // MAX_SMOKE quads, two triangles (six corners) each.
	RID smoke_blas;
	RID smoke_tlas;
	RID smoke_buffer; // A Quad (rt_volume_shadow.glsl) each.
	RID smoke_sheets; // The sprites' sheets (a texture array, RD).
	// R-0478: hit surfaces. Matches rt_hit_inc.glsl's HitSurface.
	struct alignas(16) HitSurfaceGPU {
		uint64_t geometry[19]; // RT_GeometryData.
		uint64_t pad;
		float albedo[4];
		float emission[4];
		float uv[4];
		uint32_t textures[4];
	};
	static_assert(sizeof(HitSurfaceGPU) == 224);
	struct HitEntry {
		uint32_t index = 0;
		RID vertex_buffer;
		uint64_t checked = 0;
		uint64_t material_version = 0;
	};
	HashMap<uint64_t, HitEntry> hit_entries;
	LocalVector<HitSurfaceGPU> hit_table;
	LocalVector<uint32_t> hit_of_instance; // By place in the TLAS.
	uint32_t next_hit_surface = 0;
	bool hit_table_dirty = true;
	bool hit_instances_dirty = true;
	uint64_t hits_redo_before = 0; // Entries looked at before this frame are looked at again.
	RID hit_table_buffer;
	uint32_t hit_table_capacity = 0;
	RID hit_instance_buffer;
	uint32_t hit_instance_capacity = 0;
	BindlessBlock hit_textures;
	RID no_mirror; // Bound where the game gives no texture for the water's reflection.
	bool hits_supported = false;
	bool sky_array = false;
	RID _hits_set(RID p_shader);
	LocalVector<RD::Uniform> _hit_uniforms(const WaterParams &p_water);
	RID smoke_tint;
	uint32_t smoke_tlas_capacity = 0;
	LocalVector<RD::AccelerationStructureInstance> thin_instances;
	LocalVector<float> thin_data;
	RID thin_buffer;
	uint32_t thin_capacity = 0;
	RID glass_pipeline;
	LocalVector<RD::AccelerationStructureInstance> glass_instances;
	LocalVector<float> glass_data;
	RID glass_tlas;
	uint32_t glass_tlas_capacity = 0;
	RID glass_buffer;
	uint32_t glass_capacity = 0;
	RID glass_ubo;
	bool _instances_build(RID &r_tlas, uint32_t &r_tlas_capacity, const LocalVector<RD::AccelerationStructureInstance> &p_instances);
	void _floats_upload(RID &r_buffer, uint32_t &r_capacity, const LocalVector<float> &p_data);
	RD::Uniform _alpha_textures_uniform(int p_binding) const;
	LocalVector<SmokeQuad> smoke_quads;
	LocalVector<float> smoke_corner_data;
	LocalVector<float> smoke_quad_data;
	uint32_t smoke_count = 0;
	bool smoke_drawn = false;
	bool _smoke_build(const Vector3 &p_to_light);
	static void _camera_constants(PushConstant &r_pc, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world);
	RtWaterShaderRD water_shader;
	RID water_version;
	RID water_refract_pipeline;
	RID water_caustics_pipeline;
	static constexpr int WATER_DATA_FLOATS = 16 + 10 * 4 + 8 * 4 + MAX_LENSES * 4 + 7 * 4; // rt_water.glsl's Data.
	RID water_ubo[2]; // Refraction's, caustics' (both written in one frame).
	RID lens_tiles; // The lens-only pass's tile list (storage, grown as needed).
	uint32_t lens_tiles_size = 0;
	void _water_data(float *r_data, const Projection &p_projection, const Transform3D &p_camera, const Vector3 &p_to_light_world, Size2i p_size, const WaterParams &p_water, bool p_tiles_mode = false) const;
	bool initialized = false;
	static bool build_refused; // The card refused the first structure: as one without ray queries.
	RID empty_vertices;
	RID empty_blas;

	HashMap<void *, BLASEntry> blas_cache;
	LocalVector<RD::AccelerationStructureInstance> instances;
	RID tlas;
	uint32_t tlas_capacity = 0;
	uint64_t frame = 0;
	Stats stats;
	// RT-3 settings (rendering/raytracing/*), read once per frame. A change rebuilds the BLAS cache.
	BitField<RD::AccelerationStructureFlagBits> blas_flags = RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT;
	bool compaction = false;
	uint32_t blas_lod = 0; // RT-REVISIT-B: rendering/raytracing/blas_lod.
	bool tlas_refit = false;
	int tlas_build_preference = 0;
	uint32_t tlas_refits_in_row = 0;
	uint32_t tlas_refit_count = 0;
	uint32_t tlas_build_count = 0;
	// RT-FAST: last built TLAS's instances (hashes) and whether any BLAS was built, compacted or freed since.
	uint64_t last_set_hash = 0;
	uint64_t last_any_order_set = 0;
	uint64_t last_any_order_full = 0;
	bool structures_changed = true;
	bool change_diagnostics = false;
	ChangeCounts change_counts;
	LocalVector<void *> compact_queue;

	// Alpha cut: per surface, its record once its UVs and indices arrived.
	struct AlphaEntry {
		int record = -1;
		RID vertex_buffer;
		bool failed = false;
		bool requested = false;
		Vector<uint8_t> attributes;
		Vector<uint8_t> indices;
		uint32_t arrived = 0; // 1 attributes, 2 indices.
		uint64_t format = 0;
		uint32_t vertex_count = 0;
		uint32_t index_count = 0;
		Vector4 uv_scale;
		RID texture;
		float threshold = 0.5;
		Vector2 uv_mul = Vector2(1, 1);
		Vector2 uv_add;
	};
	struct AlphaRecordGPU {
		uint32_t uv_base;
		uint32_t index_base;
		uint32_t texture_index;
		float threshold;
		float uv_mul[2];
		float uv_add[2];
	};
	HashMap<void *, AlphaEntry> alpha_entries;
	LocalVector<AlphaRecordGPU> alpha_records;
	LocalVector<uint32_t> alpha_geometry;
	LocalVector<RID> alpha_textures; // Texture storage RIDs, at most 16 (the shader's array).
	RID alpha_records_buffer;
	RID alpha_geometry_buffer;
	uint32_t alpha_records_capacity = 0;
	uint32_t alpha_geometry_capacity = 0;
	bool alpha_dirty = true;
	uint64_t alpha_generation = 1; // Readbacks of an older generation (the cache was cleared) are dropped.
	static RTSunShadow *alpha_singleton;
	static void _alpha_readback(const Vector<uint8_t> &p_data, int64_t p_surface, int p_kind, int64_t p_generation);
	void _alpha_finish(void *p_surface, AlphaEntry &p_entry);
	void _alpha_upload();
	void _alpha_clear();

	struct SlotGroup {
		LocalVector<uint32_t> slots;
		uint64_t frame = 0;
	};
	HashMap<uint64_t, SlotGroup> slot_groups;
	LocalVector<RD::AccelerationStructureInstance> slot_instances; // The TLAS's instances, by slot.
	LocalVector<uint32_t> free_slots;
	bool slots_enabled = false;
	LocalVector<Transform3D> slot_motion; // RT-REVISIT-B: last frame's transform times this frame's inverse.
	LocalVector<uint64_t> slot_motion_frame; // The frame slot_motion is for.
	LocalVector<uint64_t> slot_unknown_frame; // The frame the slot started holding another caster.
	LocalVector<float> motion_rows;
	RID motion_buffer;
	uint32_t motion_buffer_size = 0;
	uint64_t motion_uploaded_frame = UINT64_MAX;
	bool slots_dirty = false; // A slot changed since the last TLAS build or refit.
	uint32_t slots_live = 0;
	uint32_t slots_handed_out = 0; // Since the last full build.
	uint32_t slots_built_count = 0; // Slots in the last full build.
	RD::AccelerationStructureInstance _empty_slot(const Vector3 &p_at) const;
	void _release_slot(uint32_t p_slot);
	void _clear_slots();
	bool _end_scene_slots();
	void _clear_blas_cache();

	void _prune();
};

} // namespace RendererRD
