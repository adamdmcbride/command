/**************************************************************************/
/*  render_forward_clustered_rt.cpp                                       */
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

// Forward+ ray-traced sun shadow: chooses the light, gathers its shadow casters into
// the ray-tracing structures and traces the visibility the scene shader reads.

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "core/io/image.h"
#include "core/os/os.h"
#include "servers/rendering/renderer_rd/storage_rd/light_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/rendering_server_globals.h"

using namespace RendererSceneRenderImplementation;

bool RenderForwardClustered::_rt_sun_shadow_wanted(const RenderDataRD *p_render_data) const {
	if (rt_sun_shadow == nullptr || !RendererRD::RTSunShadow::is_supported()) {
		return false;
	}
	if (!GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced")) {
		return false;
	}
	// Without ray-tracing hardware (M1, M2) only where the game measured it pays off.
	if (!RD::get_singleton()->has_feature(RD::SUPPORTS_RAY_QUERY_HARDWARE) && !GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_without_hardware")) {
		return false;
	}
	return get_debug_draw_mode() != RSE::VIEWPORT_DEBUG_DRAW_UNSHADED && p_render_data->render_shadow_count > 0;
}

bool RenderForwardClustered::_rt_sun_from_maps() {
	return GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_sun_from_maps");
}

RID RenderForwardClustered::_rt_sun_shadow_pick_light(const RenderDataRD *p_render_data) const {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	// The first directional light that casts shadows this frame.
	for (int i = 0; i < p_render_data->render_shadow_count; i++) {
		RID li = p_render_data->render_shadows[i].light;
		if (light_storage->light_get_type(light_storage->light_instance_get_base_light(li)) == RSE::LIGHT_DIRECTIONAL) {
			return li;
		}
	}
	return RID();
}

// RT-FAST alpha cut: the record of a surface whose material cuts out, or -1 (traced whole). The cut-out texture is
// the material's rt_alpha_cut_texture (alpha below rt_alpha_cut_threshold, default 0.5, is cut), or for an alpha
// scissor material BaseMaterial3D's texture_albedo, alpha_scissor_threshold, uv1_scale and uv1_offset.
int RenderForwardClustered::_rt_alpha_record(RID p_material, void *p_surface, bool p_alpha_scissor) {
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	Variant texture = material_storage->material_get_param(p_material, "rt_alpha_cut_texture");
	float threshold = 0.5f;
	Vector2 uv_mul(1, 1);
	Vector2 uv_add;
	if (texture.get_type() == Variant::OBJECT || texture.get_type() == Variant::RID) {
		Variant t = material_storage->material_get_param(p_material, "rt_alpha_cut_threshold");
		if (t.get_type() == Variant::FLOAT || t.get_type() == Variant::INT) {
			threshold = t;
		}
	} else if (p_alpha_scissor) {
		texture = material_storage->material_get_param(p_material, "texture_albedo");
		Variant t = material_storage->material_get_param(p_material, "alpha_scissor_threshold");
		if (t.get_type() == Variant::FLOAT) {
			threshold = t;
		}
		Variant scale = material_storage->material_get_param(p_material, "uv1_scale");
		Variant offset = material_storage->material_get_param(p_material, "uv1_offset");
		if (scale.get_type() == Variant::VECTOR3) {
			uv_mul = Vector2(Vector3(scale).x, Vector3(scale).y);
		}
		if (offset.get_type() == Variant::VECTOR3) {
			uv_add = Vector2(Vector3(offset).x, Vector3(offset).y);
		}
	} else {
		return -1;
	}
	if (texture.get_type() != Variant::OBJECT && texture.get_type() != Variant::RID) {
		return -1;
	}
	RID texture_rid = texture;
	return texture_rid.is_valid() ? rt_sun_shadow->get_alpha_record(p_surface, texture_rid, threshold, uv_mul, uv_add) : -1;
}

// Whether the rays would miss where this caster is drawn: the ray scene has no particles, no multimeshes whose transforms
// are not known here, and no vertex shaders. A shader that moves vertices a little (a tree in the wind) is traced as it
// stands; one that carries them away (a crowd posed by a texture, terrain raised by a height map) has to be given bounds
// by its author, or it would be culled wrongly, and that is how it is told apart.
bool RenderForwardClustered::_rt_sun_shadow_misses(const GeometryInstanceForwardClustered *p_instance) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	const RSE::InstanceType type = p_instance->data->base_type;
	if (type == RSE::INSTANCE_PARTICLES) {
		return true;
	}
	if (type != RSE::INSTANCE_MESH && type != RSE::INSTANCE_MULTIMESH) {
		return false;
	}
	if (type == RSE::INSTANCE_MULTIMESH) {
		uint32_t count = 0;
		uint32_t stride = 0;
		void **pieces = nullptr;
		if (mesh_storage->multimesh_get_ray_pieces(p_instance->data->base, pieces, stride, count) != nullptr) {
			return false; // (Its author says where the rays meet it.)
		}
		if (mesh_storage->multimesh_get_rt_transforms(p_instance->data->base, count, stride) == nullptr) {
			return true;
		}
	}
	bool moved = false;
	for (const GeometryInstanceSurfaceDataCache *sc = p_instance->surface_caches; sc != nullptr && !moved; sc = sc->next) {
		const SceneShaderForwardClustered::ShaderData *shader = sc->shader_shadow ? sc->shader_shadow : sc->shader;
		moved = (sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW) && shader != nullptr && (shader->uses_vertex || shader->uses_position);
	}
	if (!moved) {
		return false;
	}
	const RID mesh = type == RSE::INSTANCE_MULTIMESH ? mesh_storage->multimesh_get_mesh(p_instance->data->base) : p_instance->data->base;
	if (type == RSE::INSTANCE_MESH) {
		// Of plain meshes only a flat sheet that is given depth: terrain whose vertices already have their heights (which
		// its shader may keep up to date) is traced, or it would be drawn into every cascade and missed by traced AO,
		// reflections and refraction.
		const Vector3 size = mesh_storage->mesh_get_aabb(mesh).size;
		if (MIN(size.x, MIN(size.y, size.z)) > 0.001f * MAX(size.x, MAX(size.y, size.z))) {
			return false;
		}
	}
	if (mesh_storage->mesh_get_custom_aabb(mesh) != AABB()) {
		return true;
	}
	if (type == RSE::INSTANCE_MULTIMESH) {
		return mesh_storage->multimesh_get_custom_aabb(p_instance->data->base) != AABB() || !p_instance->data->aabb.is_equal_approx(mesh_storage->multimesh_get_aabb(p_instance->data->base));
	}
	return p_instance->mesh_instance.is_null() && !p_instance->data->aabb.is_equal_approx(mesh_storage->mesh_get_aabb(mesh));
}

// Which skinned and blend-shape casters are traced this frame: the nearest, up to so many triangles to refit. The others,
// and those the rays would miss, (rt_mapped) are drawn into the traced light's cascades, with nothing else in them (rt_mapped_casters, one a cascade),
// and the scene shader takes the darker of the two.
void RenderForwardClustered::_rt_sun_shadow_choose_casters(const RenderDataRD *p_render_data, const LocalVector<int> &p_rt_shadows) {
	rt_mapped.clear();
	for (PagedArray<RenderGeometryInstance *> &casters : rt_mapped_casters) {
		casters.clear();
	}
	struct Caster {
		RenderGeometryInstance *instance;
		float distance;
		bool operator<(const Caster &p_other) const { return distance < p_other.distance; }
	};
	thread_local LocalVector<Caster> deformed;
	thread_local HashSet<RenderGeometryInstance *> found;
	deformed.clear();
	found.clear();
	const Vector3 eye = p_render_data->scene_data->cam_transform.origin;
	const bool moved_mapped = GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_moved_vertices_mapped");
	const uint32_t volume_layer = 1u << CLAMP(GLOBAL_GET_CACHED(int, "rendering/raytracing/volume_proxy_layer") - 1, 0, 19);
	for (int idx : p_rt_shadows) {
		const PagedArray<RenderGeometryInstance *> &list = p_render_data->render_shadows[idx].instances;
		for (uint32_t j = 0; j < list.size(); j++) {
			const GeometryInstanceForwardClustered *inst = static_cast<const GeometryInstanceForwardClustered *>(list[j]);
			if (inst->data == nullptr || found.has(list[j])) {
				continue;
			}
			found.insert(list[j]);
			if ((inst->layer_mask & volume_layer) == 0 && moved_mapped && _rt_sun_shadow_misses(inst)) {
				rt_mapped.insert(list[j]);
			} else if (inst->mesh_instance.is_valid() && inst->data->base_type == RSE::INSTANCE_MESH) {
				deformed.push_back({ list[j], inst->transformed_aabb.get_center().distance_squared_to(eye) });
			}
		}
	}
	if (deformed.is_empty() && rt_mapped.is_empty()) {
		return;
	}
	deformed.sort();
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint64_t left = GLOBAL_GET_CACHED(uint64_t, "rendering/lights_and_shadows/directional_shadow/ray_traced_skinned_triangles");
	for (const Caster &c : deformed) {
		uint64_t triangles = 0;
		bool traceable = true;
		for (GeometryInstanceSurfaceDataCache *sc = static_cast<GeometryInstanceForwardClustered *>(c.instance)->surface_caches; sc != nullptr; sc = sc->next) {
			RendererRD::MeshStorage::RTSurfaceGeometry g;
			if (!(sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) {
				continue;
			}
			if (!mesh_storage->mesh_surface_get_rt_geometry(sc->surface, g)) {
				traceable = false; // (No triangle list, for one.)
				break;
			}
			triangles += (g.index_count ? g.index_count : g.vertex_count) / 3;
		}
		if (!traceable) {
			rt_mapped.insert(c.instance);
		} else if (triangles > left) {
			left = 0; // (the farther ones too: which are traced goes by distance alone)
			rt_mapped.insert(c.instance);
		} else {
			left -= triangles;
		}
	}
	if (rt_mapped.is_empty()) {
		return;
	}
	for (uint32_t k = 0; k < MIN(p_rt_shadows.size(), uint32_t(RT_MAX_CASCADES)); k++) {
		const PagedArray<RenderGeometryInstance *> &list = p_render_data->render_shadows[p_rt_shadows[k]].instances;
		for (uint32_t j = 0; j < list.size(); j++) {
			if (rt_mapped.has(list[j])) {
				rt_mapped_casters[k].push_back(list[j]);
			}
		}
	}
}

// Where a caster stands: an instance's transform, or each of its multimesh's elements that has a size.
template <typename I, typename F>
static void _rt_each_place(const I *p_instance, const float *p_mm, uint32_t p_count, uint32_t p_stride, F p_do) {
	if (p_mm == nullptr) {
		p_do(p_instance->transform);
		return;
	}
	for (uint32_t k = 0; k < p_count; k++) {
		const float *f = p_mm + k * p_stride;
		const Transform3D place(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10], f[3], f[7], f[11]);
		if (place.basis.determinant() != 0) {
			p_do(p_instance->transform * place);
		}
	}
}

// Command R-0466 #6: whether a material lets light through, and what colour of it (linear): its parameter
// rt_transmittance, or BaseMaterial3D's backlight (black: none).
bool RenderForwardClustered::_rt_passes_light(RID p_material, Color &r_passes) {
	if (p_material.is_null()) {
		return false;
	}
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	for (const char *name : { "rt_transmittance", "backlight" }) {
		Variant v = material_storage->material_get_param(p_material, name);
		if (v.get_type() == Variant::COLOR) {
			const Color c = Color(v).srgb_to_linear();
			if (MAX(c.r, MAX(c.g, c.b)) > 0.0005f) {
				r_passes = Color(MIN(c.r, 1.0f), MIN(c.g, 1.0f), MIN(c.b, 1.0f));
				return true;
			}
		}
	}
	return false;
}

void RenderForwardClustered::_rt_sun_shadow_process(RenderDataRD *p_render_data, const LocalVector<int> &p_rt_shadows) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	RENDER_TIMESTAMP("RT Sun Shadow: Structures");
	RD::get_singleton()->draw_command_begin_label("RT Sun Shadow");

	mesh_storage->rt_keep_multimesh_transforms = true;
	static const bool print_stats = OS::get_singleton()->get_environment("GODOT_RT_SUN_STATS") == "1";
	rt_sun_shadow->set_change_diagnostics(print_stats);
	// (GODOT_RT_SUN_STATS: the CPU time of gathering the casters and of building, means over the printed window)
	static uint64_t gather_usec = 0, build_usec = 0, timed_frames = 0;
	const uint64_t gather_from = OS::get_singleton()->get_ticks_usec();
	rt_sun_shadow->begin_scene(RSG::rasterizer->get_frame_number());
	const bool slots = rt_sun_shadow->use_slots();
	// RT-VOL: casters on the volume proxy layer are puffs of smoke, dust and cloud, never solid casters.
	const uint32_t volume_layer = 1u << CLAMP(GLOBAL_GET_CACHED(int, "rendering/raytracing/volume_proxy_layer") - 1, 0, 19);
	const bool volumes = RendererRD::RTSunShadow::is_volume_shadows_enabled();
	rt_sun_shadow->begin_volumes();
	rt_sun_shadow->begin_see_through();
	const bool thin_on = RendererRD::RTSunShadow::is_thin_enabled();
	const bool hits_on = RendererRD::RTSunShadow::wants_hits();
	const bool alpha_cut = RendererRD::RTSunShadow::use_alpha_cut();

	const bool shade_hits = GLOBAL_GET_CACHED(bool, "rendering/environment/screen_space_reflection/ray_traced") && GLOBAL_GET_CACHED(bool, "rendering/environment/screen_space_reflection/ray_traced_hit_shading");

	// Casters appear once per cascade; take each once.
	thread_local HashSet<RenderGeometryInstance *> seen;
	seen.clear();
	for (int idx : p_rt_shadows) {
		const PagedArray<RenderGeometryInstance *> &list = p_render_data->render_shadows[idx].instances;
		for (uint32_t j = 0; j < list.size(); j++) {
			RenderGeometryInstance *gi = list[j];
			if (seen.has(gi)) {
				continue;
			}
			seen.insert(gi);
			GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>(gi);
			if (inst->data == nullptr || rt_mapped.has(gi)) {
				continue; // (Those are in the shadow maps instead.)
			}
			const RSE::InstanceType type = inst->data->base_type;
			if (type != RSE::INSTANCE_MESH && type != RSE::INSTANCE_MULTIMESH) {
				continue;
			}
			if (inst->layer_mask & volume_layer) {
				if (volumes && type == RSE::INSTANCE_MULTIMESH) {
					// Each element a puff: its origin the centre, its scale the radius, its colour's alpha the opacity.
					uint32_t count = 0;
					uint32_t stride = 0;
					const float *f = mesh_storage->multimesh_get_rt_transforms(inst->data->base, count, stride);
					const bool colors = mesh_storage->multimesh_uses_colors(inst->data->base);
					if (f != nullptr && colors && stride >= 16) {
						const float scale = inst->transform.basis.get_scale_abs().x;
						for (uint32_t k = 0; k < count; k++, f += stride) {
							const float radius = Vector3(f[0], f[4], f[8]).length() * scale;
							const float opacity = f[15];
							if (radius > 0.0f && opacity > 0.004f) {
								rt_sun_shadow->add_volume(inst->transform.xform(Vector3(f[3], f[7], f[11])), radius, opacity);
							}
						}
					}
				}
				continue;
			}

			if (type == RSE::INSTANCE_MULTIMESH) {
				// Posed in its vertex shader, which rays do not run: in its place the rigid pieces its author gave,
				// each where it is now (multimesh_set_ray_pieces()).
				void **pieces = nullptr;
				uint32_t piece_count = 0;
				uint32_t of_each = 0;
				const float *f = mesh_storage->multimesh_get_ray_pieces(inst->data->base, pieces, piece_count, of_each);
				if (f != nullptr) {
					const GeometryInstanceSurfaceDataCache *look = inst->surface_caches;
					while (look != nullptr && !(look->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) {
						look = look->next;
					}
					if (look == nullptr || of_each == 0) {
						continue;
					}
					const uint32_t piece_mask = inst->rt_shadows_only ? RendererRD::RTSunShadow::MASK_SHADOWS_ONLY_CASTER : RendererRD::RTSunShadow::MASK_VISIBLE_CASTER;
					const uint32_t piece_albedo = shade_hits ? rt_sun_shadow->material_albedo_index(look->material ? look->material->get_self() : RID()) : 0;
					for (uint32_t piece = 0; piece < piece_count; piece++, f += of_each * 12) {
						Transform3D decompress;
						const RID blas = rt_sun_shadow->get_surface_blas(pieces[piece], decompress);
						if (blas.is_null()) {
							continue;
						}
						// (Keyed by the batch and the piece: no other key points inside the instance.)
						const uint32_t *slot = slots ? rt_sun_shadow->get_slots(uint64_t(uintptr_t(inst)) + (uint64_t(piece + 1) << 48), of_each) : nullptr;
						for (uint32_t k = 0; k < of_each; k++) {
							const float *t = f + k * 12;
							const Transform3D xf(t[0], t[1], t[2], t[4], t[5], t[6], t[8], t[9], t[10], t[3], t[7], t[11]);
							const bool hidden = xf.basis.determinant() == 0;
							if (slot && hidden) {
								rt_sun_shadow->clear_slot(slot[k]);
							} else if (slot) {
								rt_sun_shadow->set_slot(slot[k], blas, inst->transform * xf * decompress, piece_mask, -1, piece_albedo);
							} else if (!hidden) {
								rt_sun_shadow->add_instance(blas, inst->transform * xf * decompress, piece_mask, -1, piece_albedo);
							}
						}
					}
					continue;
				}
			}

			const float *mm = nullptr;
			uint32_t mm_count = 0;
			uint32_t mm_stride = 0;
			if (type == RSE::INSTANCE_MULTIMESH) {
				mm = mesh_storage->multimesh_get_rt_transforms(inst->data->base, mm_count, mm_stride);
				if (mm == nullptr || mm_count == 0) {
					continue;
				}
			}

			// Shadows-only casters block the sun but stay out of traced AO and reflections (by mask).
			const uint32_t mask = inst->rt_shadows_only ? RendererRD::RTSunShadow::MASK_SHADOWS_ONLY_CASTER : RendererRD::RTSunShadow::MASK_VISIBLE_CASTER;
			for (GeometryInstanceSurfaceDataCache *sc = inst->surface_caches; sc != nullptr; sc = sc->next) {
				if (!(sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) {
					// Command R-0466 #6: blended, so no shadow of Godot's; it may colour the light.
					Color passes;
					Transform3D decompress;
					RID blas;
					if (thin_on && _rt_passes_light(sc->rt_material, passes) && (blas = rt_sun_shadow->get_surface_blas(sc->surface, decompress)).is_valid()) {
						_rt_each_place(inst, mm, mm_count, mm_stride, [&](const Transform3D &p_place) {
							rt_sun_shadow->add_thin(blas, p_place * decompress, passes);
						});
					}
					continue;
				}
				void *surface = sc->surface_shadow ? sc->surface_shadow : sc->surface;
				Transform3D decompress;
				// A deformed surface is traced as it is posed: the vertices its skeleton or blend shapes wrote this frame.
				const RID posed = inst->mesh_instance.is_valid() ? mesh_storage->mesh_instance_get_vertex_buffer(inst->mesh_instance, sc->surface_index) : RID();
				RID blas = posed.is_valid() ? rt_sun_shadow->get_deformed_blas(sc->surface, posed, mesh_storage->mesh_instance_get_last_change(inst->mesh_instance, sc->surface_index)) : rt_sun_shadow->get_surface_blas(surface, decompress);
				if (blas.is_null()) {
					continue;
				}
				// What a traced reflection that hits it shows (R-0427): its material's albedo index (GODOT-28: in the
				// custom index beside the alpha-cut record).
				// (R-0434: a cut-out material's texture is averaged by coverage)
				const bool coverage = sc->shader && (sc->shader->uses_alpha_clip || sc->shader->uses_discard);
				const uint32_t albedo_index = shade_hits ? rt_sun_shadow->material_albedo_index(sc->material ? sc->material->get_self() : RID(), coverage) : 0;
				// RT-FAST alpha cut: a material that cuts out (alpha scissor or discard) and names its cut-out texture
				// (rt_alpha_cut_texture, or BaseMaterial3D's albedo texture) is traced with its holes.
				int alpha_record = -1;
				uint32_t surface_mask = mask;
				const SceneShaderForwardClustered::ShaderData *cut_shader = sc->shader_shadow ? sc->shader_shadow : sc->shader;
				if (alpha_cut && cut_shader && (cut_shader->uses_alpha_clip || cut_shader->uses_discard) && sc->rt_material.is_valid()) {
					alpha_record = _rt_alpha_record(sc->rt_material, surface, cut_shader->uses_alpha_clip);
					if (alpha_record >= 0) {
						surface_mask = inst->rt_shadows_only ? RendererRD::RTSunShadow::MASK_ALPHA_CASTER : (RendererRD::RTSunShadow::MASK_ALPHA_CASTER | RendererRD::RTSunShadow::MASK_ALPHA_VISIBLE);
					}
				}
				// Command R-0466 #6: a caster light passes leaves the sun's queries for the see-through pass (it stays in
				// the other rays', which take it as solid).
				Color passes;
				const bool thin = thin_on && _rt_passes_light(sc->rt_material, passes);
				if (thin) {
					surface_mask = RendererRD::RTSunShadow::MASK_THIN_CASTER | (inst->rt_shadows_only ? 0 : RendererRD::RTSunShadow::MASK_ALPHA_VISIBLE);
					_rt_each_place(inst, mm, mm_count, mm_stride, [&](const Transform3D &p_place) {
						rt_sun_shadow->add_thin(blas, p_place * decompress, passes, alpha_record);
					});
				}
				// What refracted and reflected rays hit is the surface as drawn: a shadow mesh of its own (simpler, or
				// throwing no shadow at all) stays the sun's alone, and the drawn one goes in beside it, shadowless.
				if (hits_on && surface != sc->surface) {
					if (!inst->rt_shadows_only) {
						Transform3D drawn_decompress;
						const RID drawn = rt_sun_shadow->get_surface_blas(sc->surface, drawn_decompress);
						if (drawn.is_valid()) {
							rt_sun_shadow->set_hit_surface(rt_sun_shadow->hit_surface(sc->surface, sc->rt_material, sc->shader && sc->shader->unshaded));
							const uint32_t count = mm ? mm_count : 1;
							const uint32_t *slot = slots ? rt_sun_shadow->get_slots(uint64_t(uintptr_t(sc)) + 1, count) : nullptr;
							for (uint32_t k = 0; k < count; k++) {
								Transform3D place = inst->transform;
								if (mm) {
									const float *f = mm + k * mm_stride;
									place = place * Transform3D(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10], f[3], f[7], f[11]);
									if (place.basis.determinant() == 0) {
										if (slots) {
											rt_sun_shadow->clear_slot(slot[k]);
										}
										continue;
									}
								}
								if (slots) {
									rt_sun_shadow->set_slot(slot[k], drawn, place * drawn_decompress, RendererRD::RTSunShadow::MASK_HIT_SHADOWLESS, -1, 0);
								} else {
									rt_sun_shadow->add_instance(drawn, place * drawn_decompress, RendererRD::RTSunShadow::MASK_HIT_SHADOWLESS, -1, 0);
								}
							}
						}
					}
					rt_sun_shadow->set_hit_surface(0);
				} else if (hits_on) {
					if (!inst->rt_shadows_only) {
						surface_mask |= RendererRD::RTSunShadow::MASK_HIT_DRAWN;
					}
					rt_sun_shadow->set_hit_surface(rt_sun_shadow->hit_surface(surface, sc->rt_material, sc->shader && sc->shader->unshaded));
				}
				if (slots) {
					// RT-FAST: each surface keeps its TLAS slots (keyed by its cache entry), so moving casters refit.
					const uint32_t *slot = rt_sun_shadow->get_slots(uint64_t(uintptr_t(sc)), mm ? mm_count : 1);
					if (!mm) {
						rt_sun_shadow->set_slot(slot[0], blas, inst->transform * decompress, surface_mask, alpha_record, albedo_index);
						continue;
					}
					for (uint32_t k = 0; k < mm_count; k++) {
						const float *f = mm + k * mm_stride;
						Transform3D xf(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10], f[3], f[7], f[11]);
						if (xf.basis.determinant() == 0) {
							rt_sun_shadow->clear_slot(slot[k]); // Hidden by a zero scale.
							continue;
						}
						rt_sun_shadow->set_slot(slot[k], blas, inst->transform * xf * decompress, surface_mask, alpha_record, albedo_index);
					}
				} else if (mm) {
					for (uint32_t k = 0; k < mm_count; k++) {
						const float *f = mm + k * mm_stride;
						Transform3D xf(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10], f[3], f[7], f[11]);
						if (xf.basis.determinant() == 0) {
							continue; // Hidden by a zero scale.
						}
						rt_sun_shadow->add_instance(blas, inst->transform * xf * decompress, surface_mask, alpha_record, albedo_index);
					}
				} else {
					rt_sun_shadow->add_instance(blas, inst->transform * decompress, surface_mask, alpha_record, albedo_index);
				}
			}
		}
	}

	// R-0478: what is in no shadow list but refracted and reflected rays can hit: things off screen (round the camera, as
	// far as it sees) whose shadows fall off screen too, and things that cast none. At most HITS_MOST instances more
	// (a multimesh that does not fit, grass say, is left out).
	if (hits_on && p_render_data->rt_instances != nullptr) {
		const uint32_t HITS_MOST = 16384;
		uint32_t hits = 0;
		for (uint64_t j = 0; j < p_render_data->rt_instances->size(); j++) {
			GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>((*p_render_data->rt_instances)[j]);
			if (seen.has(inst) || inst->data == nullptr || inst->mesh_instance.is_valid() || inst->rt_shadows_only || (inst->layer_mask & volume_layer)) {
				continue;
			}
			const float *mm = nullptr;
			uint32_t mm_count = 0;
			uint32_t mm_stride = 0;
			if (inst->data->base_type == RSE::INSTANCE_MULTIMESH) {
				mm = mesh_storage->multimesh_get_rt_transforms(inst->data->base, mm_count, mm_stride);
				if (mm == nullptr || mm_count == 0) {
					continue;
				}
			} else if (inst->data->base_type != RSE::INSTANCE_MESH) {
				continue;
			}
			const uint32_t mask = inst->rt_casts_shadows ? RendererRD::RTSunShadow::MASK_HIT_CASTER : RendererRD::RTSunShadow::MASK_HIT_SHADOWLESS;
			for (GeometryInstanceSurfaceDataCache *sc = inst->surface_caches; sc != nullptr; sc = sc->next) {
				if (!(sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE)) {
					continue;
				}
				const uint32_t count = mm ? mm_count : 1;
				if (hits + count > HITS_MOST) {
					continue;
				}
				Transform3D decompress;
				RID blas = rt_sun_shadow->get_surface_blas(sc->surface, decompress);
				if (blas.is_null()) {
					continue;
				}
				hits += count;
				rt_sun_shadow->set_hit_surface(rt_sun_shadow->hit_surface(sc->surface, sc->rt_material, sc->shader && sc->shader->unshaded));
				const uint32_t *slot = slots ? rt_sun_shadow->get_slots(uint64_t(uintptr_t(sc)), count) : nullptr;
				for (uint32_t k = 0; k < count; k++) {
					Transform3D place = inst->transform;
					if (mm) {
						const float *f = mm + k * mm_stride;
						place = place * Transform3D(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10], f[3], f[7], f[11]);
						if (place.basis.determinant() == 0) {
							if (slots) {
								rt_sun_shadow->clear_slot(slot[k]);
							}
							continue;
						}
					}
					if (slots) {
						rt_sun_shadow->set_slot(slot[k], blas, place * decompress, mask, -1, 0);
					} else {
						rt_sun_shadow->add_instance(blas, place * decompress, mask, -1, 0);
					}
				}
			}
		}
		rt_sun_shadow->set_hit_surface(0);
	}

	// Command R-0466 #4, #6: the glass in view, and what is blended and in no shadow list (it colours the sun only
	// while it is in view).
	const bool glass_on = RendererRD::RTSunShadow::is_glass_enabled();
	if ((glass_on || thin_on) && p_render_data->instances != nullptr) {
		const PagedArray<RenderGeometryInstance *> &list = *p_render_data->instances;
		for (uint32_t j = 0; j < list.size(); j++) {
			GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>(list[j]);
			if (inst->data == nullptr || inst->mesh_instance.is_valid() || (inst->data->base_type != RSE::INSTANCE_MESH && inst->data->base_type != RSE::INSTANCE_MULTIMESH)) {
				continue;
			}
			const float *mm = nullptr;
			uint32_t mm_count = 0;
			uint32_t mm_stride = 0;
			for (GeometryInstanceSurfaceDataCache *sc = inst->surface_caches; sc != nullptr; sc = sc->next) {
				const bool blended = thin_on && !seen.has(inst) && !(sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW);
				Variant ior = glass_on && sc->rt_material.is_valid() ? RendererRD::MaterialStorage::get_singleton()->material_get_param(sc->rt_material, "rt_glass_ior") : Variant();
				const bool glass = ior.is_num() && float(ior) > 1.0f;
				if (!blended && !glass) {
					continue;
				}
				Color passes(1, 1, 1);
				const bool coloured = _rt_passes_light(sc->rt_material, passes);
				if (!glass && !coloured) {
					continue;
				}
				if (inst->data->base_type == RSE::INSTANCE_MULTIMESH && mm == nullptr && (mm = mesh_storage->multimesh_get_rt_transforms(inst->data->base, mm_count, mm_stride)) == nullptr) {
					break;
				}
				Transform3D decompress;
				RID blas = rt_sun_shadow->get_surface_blas(sc->surface, decompress);
				if (blas.is_null()) {
					continue;
				}
				const uint32_t hit = glass ? rt_sun_shadow->hit_surface(sc->surface, sc->rt_material, false) : 0;
				_rt_each_place(inst, mm, mm_count, mm_stride, [&](const Transform3D &p_place) {
					if (glass) {
						rt_sun_shadow->add_glass(blas, p_place * decompress, passes, ior, hit);
					}
					if (blended && coloured) {
						rt_sun_shadow->add_thin(blas, p_place * decompress, passes);
					}
				});
			}
		}
	}

	const bool smoke_traced = RendererRD::RTSunShadow::is_smoke_traced();
	rt_sun_shadow->begin_smoke(RID());
	if (volumes || smoke_traced) {
		_rt_volume_sources(p_render_data, volumes, smoke_traced);
	}

	const uint64_t build_from = OS::get_singleton()->get_ticks_usec();
	bool traced = rt_sun_shadow->end_scene();
	rt_sun_traced = traced;
	rt_sun_shadow->end_volumes(); // (RT-VOL; nothing without puffs)
	const uint64_t build_to = OS::get_singleton()->get_ticks_usec();
	gather_usec += build_from - gather_from;
	build_usec += build_to - build_from;
	timed_frames++;

	static const int stats_every = MAX(1, OS::get_singleton()->get_environment("GODOT_RT_SUN_STATS_EVERY").to_int());
	if (print_stats && RSG::rasterizer->get_frame_number() % (OS::get_singleton()->has_environment("GODOT_RT_SUN_STATS_EVERY") ? stats_every : 300) == 0) {
		const RendererRD::RTSunShadow::Stats &st = rt_sun_shadow->get_stats();
		uint64_t blas_bytes = 0, scratch_bytes = 0;
		uint32_t compacted = 0;
		rt_sun_shadow->get_blas_memory(blas_bytes, scratch_bytes, compacted);
		uint32_t refits = 0, builds = 0;
		rt_sun_shadow->take_tlas_counts(refits, builds);
		RendererRD::RTSunShadow::ChangeCounts changes;
		rt_sun_shadow->take_change_counts(changes);
		print_line(vformat("RT_SUN_STATS instances=%d blas=%d built=%d skipped=%d casters=%d blas_mb=%.2f scratch_mb=%.2f compacted=%d tlas_refits=%d tlas_builds=%d", st.instances, st.blas_live, st.blas_built, st.skipped_surfaces, seen.size(), blas_bytes / 1048576.0, scratch_bytes / 1048576.0, compacted, refits, builds));
		print_line(vformat("RT_SUN_CHANGES kept=%d moved=%d reordered=%d changed=%d", changes.kept, changes.moved, changes.reordered, changes.changed));
		print_line(vformat("RT_SUN_VOLUMES puffs=%d grid=%s", rt_sun_shadow->get_volume_count(), RendererRD::RTSunShadow::is_volume_grid() ? "yes" : "no"));
		print_line(vformat("RT_SUN_CPU gather_us=%.1f build_call_us=%.1f frames=%d", gather_usec / double(MAX(timed_frames, (uint64_t)1)), build_usec / double(MAX(timed_frames, (uint64_t)1)), timed_frames));
		gather_usec = 0;
		build_usec = 0;
		timed_frames = 0;
		// The largest casters and what their shadow shaders do (vertex changes and discards are not traced as drawn).
		struct Row {
			float size;
			String text;
		};
		LocalVector<Row> rows;
		for (RenderGeometryInstance *gi : seen) {
			GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>(gi);
			for (GeometryInstanceSurfaceDataCache *sc = inst->surface_caches; sc != nullptr; sc = sc->next) {
				if (!(sc->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) {
					continue;
				}
				SceneShaderForwardClustered::ShaderData *sh = sc->shader_shadow ? sc->shader_shadow : sc->shader;
				AABB a = mesh_storage->mesh_surface_get_aabb(sc->surface_shadow ? sc->surface_shadow : sc->surface);
				float size = inst->transformed_aabb.size.length();
				rows.push_back({ size, vformat("type=%d mesh_aabb=%s world=%s vertex=%d discard=%d clip=%d world_coords=%d mm=%d", int(inst->data->base_type), a.size, inst->transformed_aabb.size, sh ? sh->uses_vertex : -1, sh ? sh->uses_discard : -1, sh ? sh->uses_alpha_clip : -1, sh ? sh->uses_world_coordinates : -1, inst->data->base_type == RSE::INSTANCE_MULTIMESH ? int(mesh_storage->multimesh_get_instances_to_draw(inst->data->base)) : 0) });
			}
		}
		struct RowGreater {
			_FORCE_INLINE_ bool operator()(const Row &p_a, const Row &p_b) const { return p_a.size > p_b.size; }
		};
		rows.sort_custom<RowGreater>();
		for (uint32_t r = 0; r < MIN(rows.size(), 12u); r++) {
			print_line("RT_SUN_CASTER " + rows[r].text);
		}
	}

	Size2i size = rb->get_internal_size();
	RID output;
	RID traced_tex;
	if (rb->has_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_SHADOW)) {
		output = rb->get_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_SHADOW);
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(output);
		if (int(tf.width) != size.x || int(tf.height) != size.y || !rb->has_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_TRACED)) {
			rb->clear_context(RB_SCOPE_RT_SUN_SHADOW);
			output = RID();
		} else {
			traced_tex = rb->get_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_TRACED);
		}
	}
	if (output.is_null()) {
		output = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_SHADOW, RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT, RD::TEXTURE_SAMPLES_1, size);
		traced_tex = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_TRACED, RD::DATA_FORMAT_R16G16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT, RD::TEXTURE_SAMPLES_1, size); // (copy from: ray_traced_debug_dump_source 1)
	}

	RENDER_TIMESTAMP("RT Sun Shadow: Trace");
	if (traced && !_rt_sun_from_maps()) {
		Vector3 to_light = light_storage->light_instance_get_base_transform(rt_sun_light).basis.xform(Vector3(0, 0, 1)).normalized();
		float offset = GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_normal_offset");
		if (GLOBAL_GET_CACHED(bool, "rendering/raytracing/sun_ray_start_legacy")) {
			offset = -MAX(offset, 1e-6f); // (the shader's sign for the old ray start, for comparisons)
		}
		// The light's angular size, at least the real sun's (0.53 degrees): soft edges that widen with the
		// distance to the caster. ray_traced_soft = false traces hard shadows (for comparisons).
		const bool hard = !GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_soft");
		float angle_deg = MAX(light_storage->light_get_param(light_storage->light_instance_get_base_light(rt_sun_light), RSE::LIGHT_PARAM_SIZE), 0.53f);
		// ray_traced_sun_angle (degrees, across): the sun's disc as the sky draws it, for a project whose light is not
		// told its size (the light's own size also widens its highlights and the shadow maps' penumbras). 0: the light's.
		const float sky_angle = GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_sun_angle");
		if (sky_angle > 0.0f) {
			angle_deg = CLAMP(sky_angle, 0.1f, 5.0f);
		}
		float angle = hard ? 0.0f : Math::deg_to_rad(angle_deg);
		// ray_traced_denoiser: AMD's shadow denoiser (temporal, a-trous) in place of the one-frame penumbra blur.
		const bool denoise = rt_shadow_denoiser != nullptr && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser") && !RendererRD::RTSunShadow::is_heatmap_enabled(); // (RT-FAST's heatmap writes the output itself)
		const int divisor = denoise ? GLOBAL_GET_CACHED(int, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_ray_divisor") : 1;
		// Command R-0466 #3: the smoke's tint image (the light's colour through it, / 2), the traced visibility's size.
		RID smoke_tint;
		if (rt_sun_shadow->has_see_through()) {
			if (rb->has_texture(RB_SCOPE_RT_SUN_SHADOW, SNAME("smoke_tint"))) {
				smoke_tint = rb->get_texture(RB_SCOPE_RT_SUN_SHADOW, SNAME("smoke_tint"));
			} else {
				smoke_tint = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, SNAME("smoke_tint"), RD::DATA_FORMAT_R8G8B8A8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
			}
		}
		rt_sun_shadow->set_smoke_tint(smoke_tint);
		// ray_traced_temporal: the one-frame blur kept from frame to frame (RENDER-PLAN-1, R-0466 #2).
		const float blend = GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/directional_shadow/ray_traced_temporal_blend");
		const bool temporal = !mfx_denoise && !denoise && !hard && blend < 1.0f && rt_sun_shadow->is_temporal_ready() && !RendererRD::RTSunShadow::is_heatmap_enabled() && rb->has_custom_data(RB_SCOPE_FORWARD_CLUSTERED) && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_temporal");
		RID filtered = output;
		if (temporal) {
			filtered = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_FILTERED, RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
		}
		rt_sun_shadow->trace(rb->get_depth_texture(), traced_tex, filtered, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, to_light, offset, angle, RSG::rasterizer->get_frame_number(), !denoise, divisor);
		Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
		if (temporal && rb_data.is_valid()) {
			const uint64_t frame = RSG::rasterizer->get_frame_number();
			// (not the frame just before, or another size: nothing kept is believed)
			const bool valid = rb_data->rt_sun_history_valid && rb_data->rt_sun_history_frame + 1 == frame && rb->has_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_HISTORY0);
			RID history[2];
			history[0] = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_HISTORY0, RD::DATA_FORMAT_R16G16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
			history[1] = rb->create_texture(RB_SCOPE_RT_SUN_SHADOW, RB_RT_SUN_HISTORY1, RD::DATA_FORMAT_R16G16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
			const uint32_t last = rb_data->rt_sun_parity;
			rb_data->rt_sun_parity = 1 - last;
			const Projection &projection = p_render_data->scene_data->cam_projection;
			const Transform3D &camera = p_render_data->scene_data->cam_transform;
			rt_sun_shadow->accumulate(rb->get_depth_texture(), filtered, history[last], history[1 - last], output, projection, camera,
					valid ? rb_data->rt_sun_last_projection : projection, valid ? rb_data->rt_sun_last_camera : camera, valid, CLAMP(blend, 0.01f, 1.0f));
			rb_data->rt_sun_last_projection = projection;
			rb_data->rt_sun_last_camera = camera;
			rb_data->rt_sun_history_frame = frame;
			rb_data->rt_sun_history_valid = true;
		}
		if (denoise) {
			RENDER_TIMESTAMP("RT Sun Shadow: Denoise");
			// RT-REVISIT-B: moving casters' last transforms (stable slots) keep their history; the divisor tells
			// the denoiser which pixels have this frame's rays.
			// With a ray for every pixel every frame the history is renewed fast enough without it (no trails measured
			// at divisor 1), and it cost about 1.3 ms on the M5 Max: object motion only with fewer rays.
			const bool object_motion = divisor > 1 && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_object_motion");
			RID instance_motion = object_motion ? rt_sun_shadow->get_instance_motion() : RID();
			rt_shadow_denoiser->denoise(rb, rb->get_depth_texture(), traced_tex, output, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, angle, RSG::rasterizer->get_frame_number(), divisor, rt_sun_shadow->get_tlas(), instance_motion);
		}
		RENDER_TIMESTAMP("RT Sun Shadow: Trace end"); // (RT-FAST: the frame profile's areas then hold the trace and filter, and the denoiser, alone)
		// Debug (measuring the shadow alone, RT-DENOISE): ray_traced_debug_dump_frames > 0 saves that many frames
		// of the visibility as grey PNGs, <ray_traced_debug_dump_path>NN.png, counting down. Stalls the GPU.
		const int dump = GLOBAL_GET(SNAME("rendering/lights_and_shadows/directional_shadow/ray_traced_debug_dump_frames"));
		if (dump > 0) {
			const String path = GLOBAL_GET(SNAME("rendering/lights_and_shadows/directional_shadow/ray_traced_debug_dump_path"));
			const int total = GLOBAL_GET(SNAME("rendering/lights_and_shadows/directional_shadow/ray_traced_debug_dump_total"));
			// ray_traced_debug_dump_source 1: the rays themselves (visibility of this frame's trace, RT-REVISIT-B:
			// averaged over many still frames it is the reference penumbra).
			const bool rays = int(GLOBAL_GET(SNAME("rendering/lights_and_shadows/directional_shadow/ray_traced_debug_dump_source"))) == 1;
			Vector<uint8_t> data = RD::get_singleton()->texture_get_data(rays ? traced_tex : output, 0);
			if (rays && data.size() >= size.x * size.y * 4) {
				Vector<uint8_t> grey;
				grey.resize(size.x * size.y);
				const uint16_t *half = reinterpret_cast<const uint16_t *>(data.ptr());
				for (int i = 0; i < size.x * size.y; i++) {
					grey.write[i] = uint8_t(CLAMP(Math::half_to_float(half[i * 2]), 0.0f, 1.0f) * 255.0f + 0.5f);
				}
				data = grey;
			}
			Ref<Image> image = data.size() == size.x * size.y ? Image::create_from_data(size.x, size.y, false, Image::FORMAT_L8, data) : Ref<Image>();
			if (image.is_valid()) {
				image->save_png(path + vformat("%02d.png", MAX(total - dump, 0)));
			}
			ProjectSettings::get_singleton()->set_setting("rendering/lights_and_shadows/directional_shadow/ray_traced_debug_dump_frames", dump - 1);
		}
	} else {
		RD::get_singleton()->texture_clear(output, Color(1, 1, 1, 1), 0, 1, 0, 1);
	}

	// RT-VOL: sun caustics under the water, multiplied into the visibility the scene shader reads.
	rt_caustic_active = false;
	RendererRD::RTSunShadow::WaterParams water;
	if (traced && GLOBAL_GET_CACHED(bool, "rendering/raytracing/water_caustics") && rt_sun_shadow->is_water_ready() && _rt_water_params(water) && water.water && water.caustic_strength > 0.0f) {
		RENDER_TIMESTAMP("RT Water: Caustics");
		RID caustic;
		if (rb->has_texture(RB_SCOPE_RT_CAUSTIC, RB_RT_SUN_CAUSTIC)) {
			caustic = rb->get_texture(RB_SCOPE_RT_CAUSTIC, RB_RT_SUN_CAUSTIC);
			RD::TextureFormat tf = RD::get_singleton()->texture_get_format(caustic);
			if (int(tf.width) != size.x || int(tf.height) != size.y) {
				rb->clear_context(RB_SCOPE_RT_CAUSTIC);
				caustic = RID();
			}
		}
		if (caustic.is_null()) {
			caustic = rb->create_texture(RB_SCOPE_RT_CAUSTIC, RB_RT_SUN_CAUSTIC, RD::DATA_FORMAT_R16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
		}
		Vector3 to_light = light_storage->light_instance_get_base_transform(rt_sun_light).basis.xform(Vector3(0, 0, 1)).normalized();
		rt_sun_shadow->caustics(rb->get_depth_texture(), output, caustic, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, to_light, water);
		rt_caustic_active = true;
		RENDER_TIMESTAMP("RT Water: Caustics end");
	}

	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_rt_ao_process(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	RENDER_TIMESTAMP("RT AO");
	RD::get_singleton()->draw_command_begin_label("RT AO");
	Size2i size = rb->get_internal_size();
	Size2i half = Size2i((size.x + 1) / 2, (size.y + 1) / 2);
	// SSAO's output, which the scene shader reads.
	rb->create_texture(RB_SCOPE_SSAO, RB_FINAL, RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1);
	RID output = rb->get_texture_slice(RB_SCOPE_SSAO, RB_FINAL, 0, 0);
	if (rb->has_texture(SNAME("rt_ao"), SNAME("ao_traced"))) {
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(rb->get_texture(SNAME("rt_ao"), SNAME("ao_traced")));
		if (int(tf.width) != half.x || int(tf.height) != half.y) {
			rb->clear_context(SNAME("rt_ao"));
		}
	}
	RID traced = rb->create_texture(SNAME("rt_ao"), SNAME("ao_traced"), RD::DATA_FORMAT_R16G16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, half);
	RendererRD::RTSunShadow::AOInputs in;
	in.depth = rb->get_depth_texture();
	in.traced = traced;
	in.output = output;
	in.projection = p_render_data->scene_data->cam_projection;
	in.camera = p_render_data->scene_data->cam_transform;
	in.radius = environment_get_ssao_radius(p_render_data->environment);
	in.intensity = environment_get_ssao_intensity(p_render_data->environment);
	in.power = environment_get_ssao_power(p_render_data->environment);
	in.frame = RSG::rasterizer->get_frame_number();
	// R-0434: fewer rays a frame, turned each frame and accumulated (rendering/environment/ssao/ray_traced_rays,
	// ray_traced_temporal); without the accumulation, four still rays as RT-2.
	const bool temporal = GLOBAL_GET_CACHED(bool, "rendering/environment/ssao/ray_traced_temporal");
	in.rays = temporal ? uint32_t(CLAMP(int(GLOBAL_GET_CACHED(int, "rendering/environment/ssao/ray_traced_rays")), 1, 8)) : 4u;
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	Projection correction;
	correction.set_depth_correction(true);
	const Projection world_to_clip = correction * p_render_data->scene_data->cam_projection * Projection(p_render_data->scene_data->cam_transform.affine_inverse());
	if (temporal && rb_data.is_valid()) {
		const uint64_t frame = RSG::rasterizer->get_frame_number();
		const bool fresh = !rb->has_texture(SNAME("rt_ao"), SNAME("history0"));
		RID h[2] = { rb->create_texture(SNAME("rt_ao"), SNAME("history0"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, half), rb->create_texture(SNAME("rt_ao"), SNAME("history1"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, half) };
		const uint32_t out_index = uint32_t(frame & 1);
		in.history_out = h[out_index];
		in.history_in = h[out_index ^ 1];
		in.history_valid = !fresh && rb_data->rt_ao_last_frame + 1 == frame;
		in.reproject = rb_data->rt_ao_last_world_to_clip * Projection(p_render_data->scene_data->cam_transform);
		// Enough frames that N rays add up to about 32, at most 12 (ghosting).
		in.max_frames = CLAMP(32u / MAX(in.rays, 1u), 4u, 12u);
		rb_data->rt_ao_last_frame = frame;
	}
	if (rb_data.is_valid()) {
		rb_data->rt_ao_last_world_to_clip = world_to_clip;
	}
	rt_sun_shadow->trace_ao(in);
	RENDER_TIMESTAMP("RT AO end");
	RD::get_singleton()->draw_command_end_label();
}

bool RenderForwardClustered::_rt_sky_wanted(const RenderDataRD *p_render_data) {
	if (!GLOBAL_GET_CACHED(bool, "rendering/environment/sky_occlusion/ray_traced") || p_render_data->render_buffers.is_null() || p_render_data->render_buffers->get_view_count() != 1) {
		return false;
	}
	if (rt_sky_occlusion == nullptr) {
		rt_sky_occlusion = memnew(RendererRD::RTSkyOcclusion);
	}
	return rt_sky_occlusion->is_ready();
}

void RenderForwardClustered::_rt_sky_process(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());
	RENDER_TIMESTAMP("RT Sky Occlusion");
	RD::get_singleton()->draw_command_begin_label("RT Sky Occlusion");
	const Size2i size = rb->get_internal_size();
	const Size2i half = Size2i((size.x + 1) / 2, (size.y + 1) / 2);
	if (rb->has_texture(RB_SCOPE_RT_SKY, SNAME("sky"))) {
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(rb->get_texture(RB_SCOPE_RT_SKY, SNAME("sky")));
		if (int(tf.width) != size.x || int(tf.height) != size.y) {
			rb->clear_context(RB_SCOPE_RT_SKY);
		}
	}
	const uint64_t frame = RSG::rasterizer->get_frame_number();
	const bool valid = rb_data->rt_sky_history_valid && rb_data->rt_sky_history_frame + 1 == frame && rb->has_texture(RB_SCOPE_RT_SKY, SNAME("sky"));
	const uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	RID output = rb->create_texture(RB_SCOPE_RT_SKY, SNAME("sky"), RD::DATA_FORMAT_R8_UNORM, usage, RD::TEXTURE_SAMPLES_1, size);
	RID traced = rb->create_texture(RB_SCOPE_RT_SKY, SNAME("traced"), RD::DATA_FORMAT_R16G16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half);
	RID kept[2] = {
		rb->create_texture(RB_SCOPE_RT_SKY, SNAME("kept0"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half),
		rb->create_texture(RB_SCOPE_RT_SKY, SNAME("kept1"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half),
	};
	const uint32_t last = rb_data->rt_sky_parity;
	const RID history[2] = { kept[last], kept[1 - last] };
	rb_data->rt_sky_parity = 1 - last;
	RendererRD::RTSkyOcclusion::Settings settings;
	settings.rays = CLAMP(int(GLOBAL_GET_CACHED(int, "rendering/environment/sky_occlusion/ray_traced_rays")), 1, 64);
	settings.frames = GLOBAL_GET_CACHED(int, "rendering/environment/sky_occlusion/ray_traced_frames");
	settings.distance = GLOBAL_GET_CACHED(float, "rendering/environment/sky_occlusion/ray_traced_distance");
	settings.ground_light = GLOBAL_GET_CACHED(float, "rendering/environment/sky_occlusion/ground_light");
	settings.floor_light = GLOBAL_GET_CACHED(float, "rendering/environment/sky_occlusion/floor_light");
	const RendererRD::RTSkyOcclusion::Camera camera = { p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform };
	rt_sky_occlusion->process(rt_sun_shadow->get_tlas(), rb->get_depth_texture(), traced, history, output, camera, valid ? rb_data->rt_sky_last_camera : camera, valid, settings, frame);
	rb_data->rt_sky_last_camera = camera;
	rb_data->rt_sky_history_frame = frame;
	rb_data->rt_sky_history_valid = true;
	rt_sky_texture = output;
	RENDER_TIMESTAMP("RT Sky Occlusion end");
	RD::get_singleton()->draw_command_end_label();
}

bool RenderForwardClustered::_rt_local_shadow_process(RenderDataRD *p_render_data) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	const uint32_t omni_count = light_storage->get_omni_light_count();
	const uint32_t spot_count = light_storage->get_spot_light_count();
	if (omni_count + spot_count == 0) {
		return false;
	}
	// A game fades the shadows in and out with this (Command: by camera distance), instead of switching them.
	const float local_strength = CLAMP(float(GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/positional_shadow/ray_traced_local_strength")), 0.0f, 1.0f);
	if (local_strength <= 0.0f) {
		return false;
	}
	RENDER_TIMESTAMP("RT Local Shadows");
	RD::get_singleton()->draw_command_begin_label("RT Local Shadows");
	Size2i size = rb->get_internal_size();
	Size2i half = Size2i((size.x + 1) / 2, (size.y + 1) / 2);
	if (rb->has_texture(RB_SCOPE_RT_LOCAL_SHADOW, RB_RT_LOCAL_TRACED)) {
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(rb->get_texture(RB_SCOPE_RT_LOCAL_SHADOW, RB_RT_LOCAL_TRACED));
		if (int(tf.width) != half.x || int(tf.height) != half.y) {
			rb->clear_context(RB_SCOPE_RT_LOCAL_SHADOW);
		}
	}
	RID output = rb->create_texture(RB_SCOPE_RT_LOCAL_SHADOW, RB_RT_LOCAL_SHADOW, RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
	RID traced = rb->create_texture(RB_SCOPE_RT_LOCAL_SHADOW, RB_RT_LOCAL_TRACED, RD::DATA_FORMAT_R16G16_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, half);
	// RT-RESTIR: the light for each pixel's ray drawn by spatiotemporal reservoir resampling from its cluster.
	// (In its one view: the others, as Command's little views, take the per-light pass below. GODOT-28.)
	if (restir_view_now && GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/positional_shadow/ray_traced_local_restir")) {
		const bool done = _restir_di_process(p_render_data, output);
		RENDER_TIMESTAMP("RT Local Shadows end");
		RD::get_singleton()->draw_command_end_label();
		return done;
	}
	const uint32_t rays = uint32_t(MAX(1, int(GLOBAL_GET_CACHED(int, "rendering/lights_and_shadows/positional_shadow/ray_traced_local_rays"))));
	rt_sun_shadow->trace_local_shadows(rb->get_depth_texture(), traced, output, light_storage->get_omni_light_buffer(), light_storage->get_spot_light_buffer(), omni_count, spot_count,
			p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, rays, RSG::rasterizer->get_frame_number(), local_strength);
	RENDER_TIMESTAMP("RT Local Shadows end");
	RD::get_singleton()->draw_command_end_label();
	return true;
}

bool RenderForwardClustered::_rt_reflections_process(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), false);
	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND_V(rb_data.is_null(), false);
	ss_effects->ssr_allocate_buffers(rb, rb_data->ss_effects_data.ssr, rb->get_base_data_format());
	// At half size the scene shader reads the full-size output without resolving it: write that.
	if (!rb_data->ss_effects_data.ssr.half_size || !rb->has_texture(RB_SCOPE_SSR, RB_FINAL) || !rb->has_texture(RB_SCOPE_SSLF, RB_LAST_FRAME)) {
		return false;
	}
	RENDER_TIMESTAMP("RT Reflections");
	RD::get_singleton()->draw_command_begin_label("RT Reflections");
	Projection correction;
	correction.set_depth_correction(true);
	// The last frame's camera, as SSR keeps it (and keeps it current here, for when SSR returns).
	Projection world_to_last_clip = rb_data->ss_effects_data.ssr_last_frame_projections[0] * Projection(rb_data->ss_effects_data.ssr_last_frame_transform.affine_inverse());
	rb_data->ss_effects_data.ssr_last_frame_projections[0] = correction * p_render_data->scene_data->view_projection[0];
	rb_data->ss_effects_data.ssr_last_frame_transform = p_render_data->scene_data->cam_transform;
	RendererRD::RTSunShadow::ReflectionInputs in;
	in.depth = rb->get_depth_texture();
	in.normal_roughness = p_normal_roughness;
	in.last_frame = rb->get_texture(RB_SCOPE_SSLF, RB_LAST_FRAME);
	in.output = rb->get_texture_slice(RB_SCOPE_SSR, RB_FINAL, 0, 0);
	in.projection = p_render_data->scene_data->cam_projection;
	in.camera = p_render_data->scene_data->cam_transform;
	in.world_to_last_clip = world_to_last_clip;
	in.max_distance = p_render_data->scene_data->z_far;
	in.frame = RSG::rasterizer->get_frame_number();
	in.roughness_cutoff = CLAMP(float(GLOBAL_GET_CACHED(float, "rendering/environment/screen_space_reflection/ray_traced_roughness_cutoff")), 0.05f, 0.7f);
	// Hits off the last frame's screen shaded where they are (R-0427): the sun and the scene's ambient light.
	in.shade_hits = GLOBAL_GET_CACHED(bool, "rendering/environment/screen_space_reflection/ray_traced_hit_shading");
	in.intensity = GLOBAL_GET_CACHED(float, "rendering/environment/screen_space_reflection/ray_traced_intensity");
	if (in.shade_hits) {
		_rt_hit_light(p_render_data, in.to_light, in.sun_color, in.ambient);
		RID env = p_render_data->environment;
		// R-0434: the scene's ambient light as the scene shader takes it (its scene data and the sky's radiance).
		RID sky_rid = environment_get_sky(env);
		RID radiance = sky_rid.is_valid() ? sky.sky_get_radiance_texture_rd(sky_rid) : RID();
		if (radiance.is_valid() && RD::get_singleton()->texture_is_valid(radiance)) {
			in.radiance = radiance;
			in.max_roughness_lod = float(MAX(get_roughness_layers() - 1, 0));
		}
	}
	// (bound whether or not hits are shaded: the shader's scene-data block must always be backed by a buffer its size)
	in.scene_data_ubo = p_render_data->scene_data->get_uniform_buffer();
	// R-0434: half size, roughness-aware, accumulated over frames (rendering/environment/screen_space_reflection/
	// ray_traced_half_size, default on); off: the full-size mirror rays of R-0408.
	const StringName scope = SNAME("rt_refl");
	if (GLOBAL_GET_CACHED(bool, "rendering/environment/screen_space_reflection/ray_traced_half_size")) {
		Size2i size = rb->get_internal_size();
		Size2i half = Size2i((size.x + 1) / 2, (size.y + 1) / 2);
		bool fresh = false;
		if (rb->has_texture(scope, SNAME("trace"))) {
			RD::TextureFormat tf = RD::get_singleton()->texture_get_format(rb->get_texture(scope, SNAME("trace")));
			if (int(tf.width) != half.x || int(tf.height) != half.y) {
				rb->clear_context(scope);
			}
		}
		if (!rb->has_texture(scope, SNAME("trace"))) {
			fresh = true;
		}
		const BitField<RD::TextureUsageBits> usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
		in.trace_color = rb->create_texture(scope, SNAME("trace"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half);
		in.trace_aux = rb->create_texture(scope, SNAME("trace_aux"), RD::DATA_FORMAT_R32G32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half);
		RID hc[2] = { rb->create_texture(scope, SNAME("history0"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half), rb->create_texture(scope, SNAME("history1"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half) };
		RID ha[2] = { rb->create_texture(scope, SNAME("history_aux0"), RD::DATA_FORMAT_R32G32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half), rb->create_texture(scope, SNAME("history_aux1"), RD::DATA_FORMAT_R32G32_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, half) };
		const uint64_t frame = RSG::rasterizer->get_frame_number();
		// Last frame's accumulation is valid when it was made the frame before (not after a pause in tracing).
		in.history_valid = !fresh && rb_data->rt_refl_last_frame + 1 == frame;
		const uint32_t out_index = uint32_t(frame & 1);
		in.history_color_in = hc[out_index ^ 1];
		in.history_aux_in = ha[out_index ^ 1];
		in.history_color_out = hc[out_index];
		in.history_aux_out = ha[out_index];
		rb_data->rt_refl_last_frame = frame;
		// (a cut, first person or a jump on the minimap, fails the temporal pass's depth test and starts anew)
		in.min_history_weight = 0.04f;
	} else {
		if (rb->has_texture(scope, SNAME("trace"))) {
			rb->clear_context(scope);
		}
		in.dummy_aux = rb->create_texture(scope, SNAME("dummy_aux"), RD::DATA_FORMAT_R32G32_SFLOAT, RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, Size2i(1, 1));
	}
	rt_sun_shadow->trace_reflections(in);
	RENDER_TIMESTAMP("RT Reflections end");
	RD::get_singleton()->draw_command_end_label();
	return true;
}

void RenderForwardClustered::_xegtao_process(RenderDataRD *p_render_data, RID p_normal_roughness) {
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	RENDER_TIMESTAMP("XeGTAO");
	RD::get_singleton()->draw_command_begin_label("XeGTAO");
	Size2i size = rb->get_internal_size();
	const StringName scope = SNAME("xegtao");
	if (rb->has_texture(scope, SNAME("working_ao"))) {
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(rb->get_texture(scope, SNAME("working_ao")));
		if (int(tf.width) != size.x || int(tf.height) != size.y) {
			rb->clear_context(scope);
		}
	}
	// SSAO's output, which the scene shader reads.
	rb->create_texture(RB_SCOPE_SSAO, RB_FINAL, RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1);
	RID output = rb->get_texture_slice(RB_SCOPE_SSAO, RB_FINAL, 0, 0);
	RID mips = rb->create_texture(scope, SNAME("depth_mips"), RD::DATA_FORMAT_R32_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size, 0, 5);
	RID mip_slices[5];
	for (uint32_t m = 0; m < 5; m++) {
		mip_slices[m] = rb->get_texture_slice(scope, SNAME("depth_mips"), 0, m);
	}
	// R-0434: with the specular occlusion, AO and it in two channels (the scene shader reads both from final_so).
	const bool so = GLOBAL_GET_CACHED(bool, "rendering/environment/ssao/xegtao_specular_occlusion");
	if (rb->has_texture(scope, SNAME("working_ao")) && (RD::get_singleton()->texture_get_format(rb->get_texture(scope, SNAME("working_ao"))).format == RD::DATA_FORMAT_R8G8_UNORM) != so) {
		rb->clear_context(scope);
		mips = rb->create_texture(scope, SNAME("depth_mips"), RD::DATA_FORMAT_R32_SFLOAT, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size, 0, 5);
		for (uint32_t m = 0; m < 5; m++) {
			mip_slices[m] = rb->get_texture_slice(scope, SNAME("depth_mips"), 0, m);
		}
	}
	RID working_ao = rb->create_texture(scope, SNAME("working_ao"), so ? RD::DATA_FORMAT_R8G8_UNORM : RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
	RID final_so = so ? rb->create_texture(scope, SNAME("final_so"), RD::DATA_FORMAT_R8G8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size) : RID();
	xegtao_so_texture = final_so;
	// R-0412/R-0439 item 11: the blur's in-between (rendering/environment/ssao/xegtao_blur, half-width in pixels).
	const int blur = CLAMP(int(GLOBAL_GET_CACHED(int, "rendering/environment/ssao/xegtao_blur")), 0, 8);
	RID working_blur = blur > 0 ? rb->create_texture(scope, SNAME("working_blur"), so ? RD::DATA_FORMAT_R8G8_UNORM : RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size) : RID();
	RID working_edges = rb->create_texture(scope, SNAME("working_edges"), RD::DATA_FORMAT_R8_UNORM, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);

	RendererRD::XeGTAO::Settings settings;
	settings.radius = environment_get_ssao_radius(p_render_data->environment);
	// Intel's final power (2.2) at SSAO's default intensity (2.0), scaled with it.
	settings.final_value_power = 2.2f * environment_get_ssao_intensity(p_render_data->environment) / 2.0f;
	settings.fade_from = ss_effects->ssao_get_fadeout_from();
	settings.fade_to = ss_effects->ssao_get_fadeout_to();
	settings.bitmask = GLOBAL_GET_CACHED(bool, "rendering/environment/ssao/xegtao_bitmask");
	settings.thickness = settings.radius * float(GLOBAL_GET_CACHED(float, "rendering/environment/ssao/xegtao_bitmask_thickness"));
	settings.blur = blur;
	switch (ss_effects->ssao_get_quality()) {
		case RSE::ENV_SSAO_QUALITY_VERY_LOW:
		case RSE::ENV_SSAO_QUALITY_LOW:
			settings.slices = 1;
			settings.steps = 2;
			break;
		case RSE::ENV_SSAO_QUALITY_MEDIUM:
			settings.slices = 2;
			settings.steps = 2;
			break;
		case RSE::ENV_SSAO_QUALITY_HIGH:
			settings.slices = 3;
			settings.steps = 3;
			break;
		default:
			settings.slices = 9;
			settings.steps = 3;
			break;
	}
	// A still pattern without TAA (a moving one would shimmer); turning with TAA's jitter otherwise.
	const uint32_t noise = rb->get_use_taa() ? uint32_t(p_render_data->scene_data->taa_frame_count) : 0u;
	xegtao->process(rb->get_depth_texture(), p_normal_roughness, mip_slices, mips, working_ao, working_edges, output, p_render_data->scene_data->cam_projection, p_render_data->scene_data->z_far, settings, noise, final_so, working_blur);
	RENDER_TIMESTAMP("XeGTAO end");
	RD::get_singleton()->draw_command_end_label();
}

// RT-VOL: what the game says of its water and refractive spheres, in global shader parameters it adds when it
// wants these effects (Command: command_rt_transmission_v1.gd):
//   rt_water        vec4: water level, time (s), gravity, wave band count (0: no water)
//   rt_water_look   vec4: index of refraction, caustic strength (0: none), ripple layers (1 or 2), refraction shown (0..1)
//   rt_water_deep   vec4: deep water colour (rgb)
//   rt_water_over   vec4: reflection shown (0..1; not given: as the refraction)
//   rt_water_mirror sampler2D, a Texture2DRD (RGBA16F, storage, sampling, can copy to; as large as the 3D picture or
//                   larger): the reflection goes here and not into the picture, for the game's own water shader (its
//                   RADIANCE): the colour of what stands between the water and the sky, alpha 0 where nothing does
//   rt_water_band0..7 vec4: Gerstner band: k * direction (xy), height, steepness q * height
//   rt_water_detail sampler2D: the ripples' normal map
//   rt_lens         vec4: sphere count (up to 64), index of refraction (1: not refracted), shadow share
//   rt_lens_0..63   vec4: centre, radius
// RT-VOL: the puffs of a MultiMesh of sprites the game names (global parameter rt_volume_source: its RID's two
// halves), each moved as the game's sprite shader moves it (Command's blast layer, command_blast_fx_v1.gd), and the
// shields (rt_lens_*). Reading the sprites where they already are leaves the game no work a frame.
//   transform rows: (size, velocity.x, drag, at.x), (growth, velocity.y, opacity, at.y), (aspect, velocity.z, gravity, at.z)
//   custom data: (start seconds, life seconds, turn, layer)
//   rt_volume: (now seconds, radius share of the size, most puffs, farthest from the camera)
//   rt_volume_kinds / rt_volume_shares: up to four layers that cast, and the share of the light each takes.
void RenderForwardClustered::_rt_volume_sources(const RenderDataRD *p_render_data, bool p_spheres, bool p_smoke) {
	const RendererRD::MaterialStorage *ms = RendererRD::MaterialStorage::get_singleton();
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	static const StringName source_name = "rt_volume_source";
	static const StringName volume_name = "rt_volume";
	static const StringName kinds_name = "rt_volume_kinds";
	static const StringName shares_name = "rt_volume_shares";
	static const StringName lens_name = "rt_lens";
	static StringName lens_names[RendererRD::RTSunShadow::MAX_LENSES];
	if (lens_names[0].is_empty()) {
		for (int i = 0; i < RendererRD::RTSunShadow::MAX_LENSES; i++) {
			lens_names[i] = vformat("rt_lens_%d", i);
		}
	}
	auto vec4 = [&](const StringName &p_name, Vector4 &r_v) -> bool {
		Variant v = ms->global_shader_parameter_get_value(p_name);
		if (v.get_type() == Variant::VECTOR4) {
			r_v = v;
			return true;
		}
		if (v.get_type() == Variant::PLANE) {
			Plane pl = v;
			r_v = Vector4(pl.normal.x, pl.normal.y, pl.normal.z, pl.d);
			return true;
		}
		return false;
	};
	const Vector3 camera = p_render_data->scene_data->cam_transform.origin;

	struct Puff {
		float distance2;
		Vector3 center;
		float radius;
		float opacity;
		bool operator<(const Puff &p_other) const { return distance2 < p_other.distance2; }
	};
	thread_local LocalVector<Puff> puffs;
	puffs.clear();
	struct Smoke {
		float distance2;
		RendererRD::RTSunShadow::SmokeQuad quad;
		bool operator<(const Smoke &p_other) const { return distance2 < p_other.distance2; }
	};
	thread_local LocalVector<Smoke> smoke_quads;
	smoke_quads.clear();
	Vector4 volume;
	Variant source = ms->global_shader_parameter_get_value(source_name);
	if (source.get_type() == Variant::VECTOR2I && vec4(volume_name, volume)) {
		Vector2i halves = source;
		RID multimesh = RID::from_uint64((uint64_t(uint32_t(halves.y)) << 32) | uint64_t(uint32_t(halves.x)));
		Vector4 kinds(-1, -1, -1, -1);
		Vector4 shares;
		vec4(kinds_name, kinds);
		vec4(shares_name, shares);
		uint32_t count = 0;
		uint32_t stride = 0;
		const float *f = (halves.x != 0 || halves.y != 0) && mesh_storage->owns_multimesh(multimesh) ? mesh_storage->multimesh_get_rt_transforms(multimesh, count, stride) : nullptr;
		// Command R-0466 #3: the smoke as drawn needs the sprites' sheets (the drawn material's "sheets", a texture
		// array) and each sheet's grid ("grids": columns, rows, frames, loop seconds).
		RID sheets_rd;
		Vector4 grids[16];
		int grid_count = 0;
		if (p_smoke && f != nullptr) {
			RID mesh = mesh_storage->multimesh_get_mesh(multimesh);
			RID material = mesh.is_valid() && mesh_storage->mesh_get_surface_count(mesh) > 0 ? mesh_storage->mesh_surface_get_material(mesh, 0) : RID();
			if (material.is_valid()) {
				static const StringName sheets_name = "sheets";
				static const StringName grids_name = "grids";
				Variant sv = ms->material_get_param(material, sheets_name);
				RID sheets;
				if (sv.get_type() == Variant::RID) {
					sheets = sv;
				} else if (sv.get_type() == Variant::OBJECT) {
					Ref<Resource> res = sv;
					if (res.is_valid()) {
						sheets = res->get_rid();
					}
				}
				if (sheets.is_valid()) {
					sheets_rd = RendererRD::TextureStorage::get_singleton()->texture_get_rd_texture(sheets);
				}
				Variant gv = ms->material_get_param(material, grids_name);
				if (gv.get_type() == Variant::PACKED_VECTOR4_ARRAY) {
					PackedVector4Array g = gv;
					grid_count = MIN(g.size(), 16);
					for (int i = 0; i < grid_count; i++) {
						grids[i] = g[i];
					}
				} else if (gv.get_type() == Variant::ARRAY) {
					Array g = gv;
					grid_count = MIN(g.size(), 16);
					for (int i = 0; i < grid_count; i++) {
						grids[i] = g[i];
					}
				}
			}
			rt_sun_shadow->begin_smoke(sheets_rd);
		}
		const bool smoke = p_smoke && sheets_rd.is_valid() && grid_count > 0;
		const float smoke_strength = GLOBAL_GET_CACHED(float, "rendering/raytracing/volume_shadows_strength");
		if (f != nullptr && stride >= 20) { // (transform, colour, custom data)
			const float now = volume.x;
			const float radius_share = volume.y;
			const float far2 = volume.w * volume.w;
			for (uint32_t k = 0; k < count; k++, f += stride) {
				const float layer = f[19];
				float share = 0.0f;
				for (int i = 0; i < 4; i++) {
					if (layer == kinds[i]) {
						share = shares[i];
					}
				}
				const float life = f[17];
				const float age = now - f[16];
				if (share <= 0.0f || life <= 0.0f || age < 0.0f || age > life) {
					continue;
				}
				const float t = age / life;
				const float fade = Math::smoothstep(0.0f, 0.04f, t) * (1.0f - Math::smoothstep(0.75f, 1.0f, t)) * f[6] * share;
				if (fade <= 0.004f) {
					continue;
				}
				const float drag = f[2];
				const float travel = drag > 0.001f ? (1.0f - Math::exp(-drag * age)) / drag : age;
				const Vector3 center(f[3] + f[1] * travel, f[7] + f[5] * travel - 0.5f * f[10] * age * age, f[11] + f[9] * travel);
				const float distance2 = center.distance_squared_to(camera);
				if (distance2 > far2) {
					continue;
				}
				const float size = f[0] * (1.0f + f[4] * (1.0f - Math::exp(-4.0f * t)));
				if (smoke) {
					// As blast_fx.gdshader draws it: the frame from its age, its sheet's grid, its tint and turn.
					const int sheet = int(layer + 0.5f);
					const Vector4 grid = sheet >= 0 && sheet < grid_count ? grids[sheet] : Vector4(1, 1, 1, 0);
					const float frames = MAX(grid.z, 1.0f);
					const float frame = grid.w > 0.0f ? Math::fract(age / grid.w) * (frames - 1.0f) : t * (frames - 1.0f);
					const float first = Math::floor(frame);
					const float second = MIN(first + 1.0f, frames - 1.0f);
					const float columns = MAX(grid.x, 1.0f);
					RendererRD::RTSunShadow::SmokeQuad q;
					q.center = center;
					const float aspect = (f[8] > 0.0f && !(layer > 12.5f && layer < 13.5f)) ? f[8] : 1.0f;
					q.width = size * aspect;
					q.height = size;
					q.turn = f[18];
					q.cell[0] = float(sheet);
					q.cell[1] = frame - first;
					q.cell[2] = 1.0f / columns;
					q.cell[3] = 1.0f / MAX(grid.y, 1.0f);
					q.frames[0] = Math::fmod(first, columns);
					q.frames[1] = Math::floor(first / columns);
					q.frames[2] = Math::fmod(second, columns);
					q.frames[3] = Math::floor(second / columns);
					q.tint[0] = f[12];
					q.tint[1] = f[13];
					q.tint[2] = f[14];
					q.tint[3] = MIN(fade * smoke_strength, 1.0f);
					q.shape[0] = (grid.z > 1.5f && layer < 4.5f) ? 1.0f : 0.0f;
					q.shape[1] = q.shape[2] = q.shape[3] = 0.0f;
					smoke_quads.push_back({ distance2, q });
				}
				if (p_spheres) {
					puffs.push_back({ distance2, center, size * radius_share, fade });
				}
			}
			const uint32_t most = uint32_t(MAX(volume.z, 0.0f));
			if (puffs.size() > most) {
				// The nearest `most`.
				SortArray<Puff> sorter;
				sorter.nth_element(0, puffs.size(), most, puffs.ptr());
				puffs.resize(most);
			}
			const uint32_t most_smoke = MIN(most, RendererRD::RTSunShadow::MAX_SMOKE);
			if (smoke_quads.size() > most_smoke) {
				SortArray<Smoke> smoke_sorter;
				smoke_sorter.nth_element(0, smoke_quads.size(), most_smoke, smoke_quads.ptr());
				smoke_quads.resize(most_smoke);
			}
			for (const Smoke &sq : smoke_quads) {
				rt_sun_shadow->add_smoke(sq.quad);
			}
		}
	}
	Vector4 lens;
	if (p_spheres && vec4(lens_name, lens) && lens.x >= 1.0f && lens.z > 0.0f) {
		const int lens_count = MIN(int(lens.x), RendererRD::RTSunShadow::MAX_LENSES);
		for (int i = 0; i < lens_count; i++) {
			Vector4 sphere;
			if (vec4(lens_names[i], sphere) && sphere.w > 0.0f) {
				puffs.push_back({ 0.0f, Vector3(sphere.x, sphere.y, sphere.z), sphere.w, lens.z });
			}
		}
	}
	for (const Puff &puff : puffs) {
		rt_sun_shadow->add_volume(puff.center, puff.radius, puff.opacity);
	}
}

// What lights a traced hit that is shaded where it is: the traced sun and the ambient light (linear).
bool RenderForwardClustered::traced_hits_wanted() const {
	return RendererRD::RTSunShadow::wants_hits();
}

void RenderForwardClustered::_rt_hit_light(RenderDataRD *p_render_data, Vector3 &to_light, Color &sun_color, Color &ambient) {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	RID base = light_storage->light_instance_get_base_light(rt_sun_light);
	to_light = light_storage->light_instance_get_base_transform(rt_sun_light).basis.xform(Vector3(0, 0, 1)).normalized();
	sun_color = light_storage->light_get_color(base).srgb_to_linear() * light_storage->light_get_param(base, RSE::LIGHT_PARAM_ENERGY);
	RID env = p_render_data->environment;
	const float energy = environment_get_ambient_light_energy(env);
	const Color ambient_color = environment_get_ambient_light(env).srgb_to_linear() * energy;
	const RSE::EnvironmentAmbientSource source = environment_get_ambient_source(env);
	if (source == RSE::ENV_AMBIENT_SOURCE_COLOR) {
		ambient = ambient_color;
	} else if (source == RSE::ENV_AMBIENT_SOURCE_DISABLED) {
		ambient = Color(0, 0, 0);
	} else if (source == RSE::ENV_AMBIENT_SOURCE_BG && environment_get_background(env) == RSE::ENV_BG_COLOR) {
		ambient = environment_get_bg_color(env).srgb_to_linear() * environment_get_bg_energy_multiplier(env);
	} else if (source == RSE::ENV_AMBIENT_SOURCE_BG && environment_get_background(env) == RSE::ENV_BG_CLEAR_COLOR) {
		ambient = RSG::texture_storage->get_default_clear_color().srgb_to_linear();
	} else {
		// The sky's light is not read here: a pale sky blue at the sky's share, the colour at the rest.
		const float sky = (source == RSE::ENV_AMBIENT_SOURCE_SKY) ? 1.0f : environment_get_ambient_sky_contribution(env);
		ambient = Color(0.30, 0.36, 0.45) * energy * sky + ambient_color * (1.0f - sky);
	}
}

bool RenderForwardClustered::_rt_water_params(RendererRD::RTSunShadow::WaterParams &r_params) const {
	const RendererRD::MaterialStorage *ms = RendererRD::MaterialStorage::get_singleton();
	static const StringName water_name = "rt_water";
	static const StringName look_name = "rt_water_look";
	static const StringName deep_name = "rt_water_deep";
	static const StringName detail_name = "rt_water_detail";
	static const StringName over_name = "rt_water_over";
	static const StringName lens_name = "rt_lens";
	static StringName band_names[8];
	static StringName lens_names[RendererRD::RTSunShadow::MAX_LENSES];
	if (band_names[0].is_empty()) {
		for (int i = 0; i < 8; i++) {
			band_names[i] = vformat("rt_water_band%d", i);
		}
		for (int i = 0; i < RendererRD::RTSunShadow::MAX_LENSES; i++) {
			lens_names[i] = vformat("rt_lens_%d", i);
		}
	}
	auto vec4 = [&](const StringName &p_name, Vector4 &r_v) -> bool {
		Variant v = ms->global_shader_parameter_get_value(p_name);
		switch (v.get_type()) {
			case Variant::VECTOR4:
				r_v = v;
				return true;
			case Variant::PLANE: {
				Plane p = v;
				r_v = Vector4(p.normal.x, p.normal.y, p.normal.z, p.d);
				return true;
			}
			case Variant::COLOR: {
				Color c = v;
				r_v = Vector4(c.r, c.g, c.b, c.a);
				return true;
			}
			default:
				return false;
		}
	};
	Vector4 w;
	if (vec4(water_name, w) && w.w > 0.0f) {
		r_params.water = true;
		r_params.level = w.x;
		r_params.time = w.y;
		r_params.gravity = w.z;
		r_params.band_count = MIN(int(w.w), 8);
		Vector4 look;
		if (vec4(look_name, look)) {
			r_params.ior = MAX(look.x, 1.0f);
			r_params.caustic_strength = MAX(look.y, 0.0f);
			r_params.ripple_layers = look.z;
			r_params.refraction = CLAMP(look.w, 0.0f, 1.0f); // (the game's fade by camera height)
		}
		Vector4 over;
		if (vec4(over_name, over)) {
			r_params.reflection = CLAMP(over.x, 0.0f, 1.0f);
		}
		Vector4 deep;
		if (vec4(deep_name, deep)) {
			r_params.deep = Color(deep.x, deep.y, deep.z);
		}
		for (int i = 0; i < r_params.band_count; i++) {
			if (!vec4(band_names[i], r_params.bands[i])) {
				r_params.band_count = i;
				break;
			}
		}
	}
	Vector4 lens;
	if (vec4(lens_name, lens) && lens.x >= 1.0f) {
		r_params.lens_ior = MAX(lens.y, 1.0f);
		int count = MIN(int(lens.x), RendererRD::RTSunShadow::MAX_LENSES);
		for (int i = 0; i < count; i++) {
			if (!vec4(lens_names[i], r_params.lenses[i])) {
				break;
			}
			if (r_params.lenses[i].w > 0.0f) {
				r_params.lens_count++;
			}
		}
		// (spheres of no size are skipped: the shader takes the first lens_count)
		int kept = 0;
		for (int i = 0; i < count; i++) {
			if (r_params.lenses[i].w > 0.0f) {
				r_params.lenses[kept++] = r_params.lenses[i];
			}
		}
		r_params.lens_count = kept;
	}
	// The ripples' normal map: the texture the game gave, else Godot's flat normal (waves alone).
	RendererRD::TextureStorage *ts = RendererRD::TextureStorage::get_singleton();
	const auto given = [&](const StringName &p_name) -> RID {
		Variant v = ms->global_shader_parameter_get_value(p_name);
		RID rid;
		if (v.get_type() == Variant::RID) {
			rid = v;
		} else if (v.get_type() == Variant::OBJECT) {
			Ref<Resource> res = v;
			if (res.is_valid()) {
				rid = res->get_rid();
			}
		}
		return rid.is_valid() && ts->owns_texture(rid) ? ts->texture_get_rd_texture(rid) : RID();
	};
	RID rd_detail = given(detail_name);
	static const StringName mirror_name = "rt_water_mirror";
	if (RID mirror = given(mirror_name); mirror.is_valid() && RD::get_singleton()->texture_is_valid(mirror)) {
		const RD::TextureFormat mf = RD::get_singleton()->texture_get_format(mirror);
		const uint64_t needs = RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
		if (mf.format == RD::DATA_FORMAT_R16G16B16A16_SFLOAT && (uint64_t(mf.usage_bits) & needs) == needs) {
			r_params.mirror = mirror;
		}
	}
	r_params.detail = rd_detail.is_valid() ? rd_detail : ts->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
	return r_params.water || r_params.lens_count > 0;
}

void RenderForwardClustered::_rt_water_process(RenderDataRD *p_render_data) {
	if (rt_sun_shadow == nullptr) {
		return;
	}
	// The game's reflection texture never keeps an older picture's reflection (or another viewport's).
	struct MirrorKeeper {
		RID &last;
		RID written;
		~MirrorKeeper() {
			if (last.is_valid() && last != written && RD::get_singleton()->texture_is_valid(last)) {
				RD::get_singleton()->texture_clear(last, Color(0, 0, 0, 0), 0, 1, 0, 1);
			}
			last = written;
		}
	} mirror_keeper = { rt_mirror_written, RID() };
	const bool refracts = GLOBAL_GET_CACHED(bool, "rendering/raytracing/water_refraction");
	const bool reflects = GLOBAL_GET_CACHED(bool, "rendering/raytracing/water_reflection");
	const bool glass = rt_sun_shadow->has_glass(); // (gathered only with glass_refraction)
	if (!refracts && !reflects && !glass) {
		return;
	}
	if (!rt_sun_traced || !rt_sun_shadow->is_water_ready()) {
		// No shadow caster in reach, so no TLAS: ask for what rays could hit, off screen too, and the next frame has one.
		RendererRD::RTSunShadow::WaterParams seen;
		if (glass || (_rt_water_params(seen) && seen.water)) {
			RendererRD::RTSunShadow::hits_used();
		}
		return;
	}
	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	if (rb->get_view_count() != 1 || rb->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED || rb->get_base_data_format() != RD::DATA_FORMAT_R16G16B16A16_SFLOAT) {
		return; // (the opaque colour is the MSAA texture there, or not RGBA16F as the shader writes it; not done)
	}
	RendererRD::RTSunShadow::WaterParams water;
	if (!_rt_water_params(water) && !glass) {
		return;
	}
	water.refracts = refracts;
	_rt_hit_light(p_render_data, water.to_light, water.sun, water.ambient);
	if (RID env = p_render_data->environment; env.is_valid()) {
		const RSE::EnvironmentBG bg = environment_get_background(env);
		const RID sky_rid = bg == RSE::ENV_BG_SKY ? environment_get_sky(env) : RID();
		if (sky_rid.is_valid()) {
			water.sky = is_using_radiance_octmap_array() ? sky.sky_get_radiance_texture_rd(sky_rid) : sky.sky_get_radiance_2d_texture_rd(sky_rid);
			water.sky_border = sky.sky_get_uv_border_size(sky_rid);
			water.to_sky = environment_get_sky_orientation(env).inverse();
			water.sky_exposure = p_render_data->camera_attributes.is_valid() ? RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes) / MAX(0.001f, sky.sky_get_baked_exposure(sky_rid)) : 1.0f;
		} else if (bg == RSE::ENV_BG_COLOR) {
			water.background = environment_get_bg_color(env).srgb_to_linear() * environment_get_bg_energy_multiplier(env);
		} else {
			water.background = RSG::texture_storage->get_default_clear_color().srgb_to_linear();
		}
	}
	water.reflects = reflects;
	const bool water_shown = water.water && ((refracts && water.refraction > 0.0f) || (reflects && (water.reflection < 0.0f ? water.refraction : water.reflection) > 0.0f));
	if (water.lens_ior <= 1.0f || !refracts) {
		water.lens_count = 0; // (spheres given for their shadows only: not lenses)
	}
	if (!water_shown && water.lens_count == 0 && !glass) {
		return; // (none, or faded out at this camera: nothing is dispatched)
	}
	if (water_shown || glass) {
		if (water_shown && water.mirror.is_valid()) {
			const RD::TextureFormat mf = RD::get_singleton()->texture_get_format(water.mirror);
			if (int(mf.width) >= rb->get_internal_size().x && int(mf.height) >= rb->get_internal_size().y) {
				mirror_keeper.written = water.mirror;
			} else {
				water.mirror = RID();
				water.reflects = false; // (the game's shader waits for it there)
			}
		}
		RendererRD::RTSunShadow::hits_used(); // (not for shields alone, which show what is on screen)
	}
	Size2i size = rb->get_internal_size();
	// R-0448: shields alone are traced only where they are on screen: the 8x8 tiles under each sphere's projected
	// bounds (with the water, every pixel is dispatched anyway and the lenses share that pass).
	LocalVector<uint32_t> *tiles = nullptr;
	if (!water_shown) {
		tiles = &rt_lens_tiles;
		tiles->clear();
		const Size2i grid((size.x + 7) / 8, (size.y + 7) / 8);
		rt_lens_tile_marks.resize(grid.x * grid.y);
		memset(rt_lens_tile_marks.ptr(), 0, rt_lens_tile_marks.size());
		// (the corrected projection, as RTSunShadow packs it for the shader: its y matches the image's rows)
		Projection correction;
		correction.set_depth_correction(true);
		const Projection proj = correction * p_render_data->scene_data->cam_projection;
		const Transform3D to_view = p_render_data->scene_data->cam_transform.affine_inverse();
		for (int i = 0; i < water.lens_count; i++) {
			const Vector3 c = Vector3(water.lenses[i].x, water.lenses[i].y, water.lenses[i].z);
			const float r = water.lenses[i].w;
			if (to_view.xform(c).z - r > 0.0f) {
				continue; // (wholly behind the camera)
			}
			Rect2i box(0, 0, grid.x, grid.y);
			bool whole = false;
			Vector2 lo(1e9f, 1e9f), hi(-1e9f, -1e9f);
			for (int k = 0; k < 8 && !whole; k++) {
				const Vector3 corner = to_view.xform(c + Vector3((k & 1) ? r : -r, (k & 2) ? r : -r, (k & 4) ? r : -r));
				const Plane clip = proj.xform4(Plane(corner.x, corner.y, corner.z, 1.0f));
				if (clip.d <= 0.0f) {
					whole = true; // (a corner behind the camera: the whole screen, as the near camera sees it)
					break;
				}
				const Vector2 ndc(clip.normal.x / clip.d, clip.normal.y / clip.d);
				lo = lo.min(ndc);
				hi = hi.max(ndc);
			}
			if (!whole) {
				if (hi.x < -1.0f || hi.y < -1.0f || lo.x > 1.0f || lo.y > 1.0f) {
					continue;
				}
				// (NDC to pixels as rt_water.glsl maps a pixel to its ndc)
				const int x0 = CLAMP(int(Math::floor((lo.x * 0.5f + 0.5f) * size.x)) / 8, 0, grid.x - 1);
				const int x1 = CLAMP(int(Math::ceil((hi.x * 0.5f + 0.5f) * size.x)) / 8, 0, grid.x - 1);
				const int y0 = CLAMP(int(Math::floor((lo.y * 0.5f + 0.5f) * size.y)) / 8, 0, grid.y - 1);
				const int y1 = CLAMP(int(Math::ceil((hi.y * 0.5f + 0.5f) * size.y)) / 8, 0, grid.y - 1);
				box = Rect2i(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
			}
			for (int y = box.position.y; y < box.position.y + box.size.y; y++) {
				uint8_t *row = rt_lens_tile_marks.ptr() + y * grid.x;
				for (int x = box.position.x; x < box.position.x + box.size.x; x++) {
					if (!row[x]) {
						row[x] = 1;
						tiles->push_back(uint32_t(x) | (uint32_t(y) << 16));
					}
				}
			}
		}
		if (tiles->is_empty() && !glass) {
			return; // (every lens off screen)
		}
	}
	RENDER_TIMESTAMP("RT Water: Refraction");
	RD::get_singleton()->draw_command_begin_label("RT Water Refraction");
	RID color = rb->get_internal_texture();
	RID copy;
	if (rb->has_texture(RB_SCOPE_RT_WATER, RB_RT_WATER_COLOR_COPY)) {
		copy = rb->get_texture(RB_SCOPE_RT_WATER, RB_RT_WATER_COLOR_COPY);
		RD::TextureFormat tf = RD::get_singleton()->texture_get_format(copy);
		if (int(tf.width) != size.x || int(tf.height) != size.y) {
			rb->clear_context(RB_SCOPE_RT_WATER);
			copy = RID();
		}
	}
	if (copy.is_null()) {
		copy = rb->create_texture(RB_SCOPE_RT_WATER, RB_RT_WATER_COLOR_COPY, rb->get_base_data_format(), RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, size);
	}
	// A compute copy, as the screen texture's (the internal texture cannot be a transfer source).
	copy_effects->copy_to_rect(color, copy, Rect2i(0, 0, size.x, size.y));
	RENDER_TIMESTAMP("RT Water: Refraction trace");
	if (water_shown || (tiles != nullptr && !tiles->is_empty())) {
		rt_sun_shadow->refract(rb->get_depth_texture(), copy, color, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, water, tiles);
		if (glass) {
			copy_effects->copy_to_rect(color, copy, Rect2i(0, 0, size.x, size.y)); // (the glass sees the water)
		}
	}
	if (glass) {
		RENDER_TIMESTAMP("RT Glass");
		if (water.detail.is_null()) {
			water.detail = RendererRD::TextureStorage::get_singleton()->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
		}
		rt_sun_shadow->glass(rb->get_depth_texture(), copy, color, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, water);
	}
	RENDER_TIMESTAMP("RT Water: Refraction end");
	RD::get_singleton()->draw_command_end_label();
}
