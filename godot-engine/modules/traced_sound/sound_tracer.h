/**************************************************************************/
/*  sound_tracer.h                                                        */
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

#include "core/math/random_pcg.h"
#include "core/math/triangle_mesh.h"
#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/rendering_device.h"

// Traces sound through a set of triangles (RT-SOUND): what of each sound reaches the listener straight,
// through walls, round corners and as echo. On the device's ray tracer where it has ray queries, else on
// the processor with fewer rays. Everything but the constructor is called from one thread at a time.
class SoundTracer : public RefCounted {
	GDCLASS(SoundTracer, RefCounted);

public:
	struct SoundMaterial {
		float absorption[3] = { 0.1f, 0.2f, 0.3f };
		float scattering = 0.5f;
		float transmission[3] = { 0.1f, 0.05f, 0.03f };
		float pad = 0.0f;
	};

	struct Source {
		Vector3 position;
		float radius = 0.5f;
		Vector3 guess; // Where the way to it turned in the last trace.
		bool has_guess = false;
	};

	// How one sound reaches the listener.
	struct Path {
		float distance = 0.0f;
		float visible = 1.0f; // The share of it in plain view.
		float transmission[3] = { 1.0f, 1.0f, 1.0f }; // Through the walls between, amplitude.
		float bend_length = 0.0f; // The shortest way round corners; 0 = none.
		Vector3 bend;
		float echo[3] = { 0.0f, 0.0f, 0.0f }; // Energy, against the direct sound's at 1 m.
		float first_echo = 0.0f; // Metres.

		// Together: amplitude against the same sound in the open (distance apart), the way heard and from where.
		float gain[3] = { 1.0f, 1.0f, 1.0f };
		float heard_length = 0.0f;
		Vector3 heard_direction;
	};

	struct Room {
		float decay[3] = { 0.0f, 0.0f, 0.0f }; // Seconds to fall by 60 dB; 0 = no echo (open air).
		float mean_path = 0.0f; // Metres between walls.
	};

	// Public settings.
	int rays = 1024;
	int bounces = 128;
	int shade_count = 8;
	int bend_count = 384;
	float max_seconds = 3.0f;
	float speed = 343.0f;

private:
	static constexpr int BINS = 300;
	static constexpr int MAX_SOURCES = 512;

	LocalVector<SoundMaterial> sound_materials;
	PackedVector3Array faces;
	LocalVector<Vector3> normals;
	LocalVector<uint32_t> face_material;
	Ref<TriangleMesh> bvh; // (without Embree)
	void *embree_scene = nullptr; // Godot's own copy of Embree, where modules/raycast has it.
	bool dirty = true;
	uint32_t seed = 0;

	bool hardware_wanted = true;
	bool gpu_tried = false;
	RenderingDevice *rd = nullptr;
	RID shader[3];
	RID pipeline[3];
	RID vertices, blas, tlas;
	RID triangle_buffer, material_buffer, source_buffer, result_buffer, histogram_buffer, guess_buffer;
	RID uniform_set[3];
	double last_ms = 0.0;
	double last_setup_ms = 0.0;

	struct PushConstant;

	void _gpu_start();
	void _gpu_free_scene();
	void _gpu_upload();
	void _gpu_trace(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, float *r_bins, float &r_mean_path);

	struct Walker;
	void _cpu_build();
	void _cpu_free();
	void _cpu_trace(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, float *r_bins, float &r_mean_path);

	void _resolve(const Vector3 &p_listener, const Source &p_source, Path &r_path) const;
	float _decay_of(const float *p_bins) const;

protected:
	static void _bind_methods();

public:
	static constexpr float AIR[3] = { 0.0002f, 0.0017f, 0.0182f }; // Energy lost a metre (Steam Audio's defaults).
	static constexpr float BAND_HZ[3] = { 250.0f, 2000.0f, 8000.0f };

	static SoundMaterial get_preset(const StringName &p_name);
	static float diffraction(float p_detour, float p_hz, float p_speed);

	void set_geometry(const PackedVector3Array &p_faces, const PackedInt32Array &p_face_materials);
	void clear_materials();
	int add_material(const Vector3 &p_absorption, float p_scattering, const Vector3 &p_transmission);
	int add_preset(const StringName &p_name);

	void set_hardware(bool p_enabled);
	bool is_hardware_used();

	void trace_paths(const Vector3 &p_listener, const LocalVector<Source> &p_sources, LocalVector<Path> &r_paths, Room &r_room);
	Dictionary trace(const Vector3 &p_listener, const PackedVector3Array &p_sources, float p_radius = 0.5f);
	void set_setting(const StringName &p_name, float p_value);
	double get_last_trace_ms() const { return last_ms; }
	double get_last_setup_ms() const { return last_setup_ms; }
	void shutdown(); // Frees the device's objects; call it on the thread that traced.

	SoundTracer();
	~SoundTracer();
};
