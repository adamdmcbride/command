/**************************************************************************/
/*  traced_sound.h                                                        */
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

#include "sound_mesh_reader.h"
#include "sound_tracer.h"

#include "audio_effect_traced_reverb.h"

#include "core/os/semaphore.h"
#include "core/os/thread.h"
#include "scene/3d/audio_stream_player_3d.h"
#include "scene/main/node.h"

// Put in a scene, makes every AudioStreamPlayer3D of the game heard through the world (RT-SOUND): muffled
// behind walls, coming round corners, late from far off, with the echo of the room the listener is in.
// Out of the scene, or not enabled, sound is Godot's own.
class TracedSound : public Node {
	GDCLASS(TracedSound, Node);

	struct Heard {
		Vector3 position;
		double asked = 0.0; // When it was last asked for.
		double since = 0.0; // When it began to start.
		float loudness = 1.0f;
		Vector3 traced_at;
		bool starting = false;
		bool ready = false;
		float gain = 1.0f;
		float high = 1.0f;
		float echo = 0.0f;
		Vector3 direction;
		SoundTracer::Path path;
	};

	// A mesh of the scene in its places, or faces given (no places: as they are).
	struct Part {
		Vector<Vector3> faces;
		Ref<SoundMeshReading> mesh; // (its faces, once read; until then it is its box)
		Ref<SoundMeshReading> many; // (its places, once read; until then it isn't there)
		AABB box;
		Transform3D place;
		StringName material;
	};

	struct Boxes {
		PackedFloat32Array rows; // Seven a box: its middle, its half size, its turn about the upright.
		StringName material;
	};

	struct Ground {
		PackedFloat32Array heights;
		int columns = 0;
		float spacing = 1.0f;
		Vector3 origin;
		StringName material;
	};

	// The world, cheap to hand to the thread (the arrays are shared), which makes triangles of it, in metres.
	struct Geometry {
		LocalVector<Part> parts;
		HashMap<StringName, Boxes> boxes;
		Ground ground;
		float units = 1.0f;
	};

	// A node of the scene still to be looked at.
	struct Visit {
		ObjectID node;
		StringName material;
	};

	struct Job {
		Vector3 listener;
		LocalVector<ObjectID> ids;
		LocalVector<SoundTracer::Source> sources;
		LocalVector<Vector3> places; // (the sources', as the world has them)
		LocalVector<SoundTracer::Path> paths;
		SoundTracer::Room room;
		Geometry *geometry = nullptr;
		Ground ground; // (kept: sounds in the ground are heard from its top)
		HashMap<StringName, Boxes> boxes; // (kept: and sounds in a box)
		float units = 1.0f;
		uint32_t triangles = 0;
		bool hardware = true;
		int rays = 1024;
		float speed = 343.0f;
		bool hardware_used = false;
		double ms = 0.0;
	};

	static TracedSound *active;

	bool enabled = true;
	bool hardware = true;
	bool synchronous = false;
	bool delay = true;
	bool echo = true;
	NodePath geometry_root;
	StringName material = "concrete";
	int rays = 1024;
	float rate = 10.0f;
	float radius = 0.5f;
	float speed = 343.0f;
	float echo_volume_db = 0.0f;
	StringName echo_send = "Master";
	float units_per_meter = 1.0f;
	float amount = 1.0f;
	float muffle_limit_db = 80.0f;
	int max_sounds = 32;
	float spread_msec = 0.5f;

	Ref<SoundTracer> tracer;
	Ref<AudioEffectTracedReverb> reverb;
	StringName bus;
	HashMap<ObjectID, Heard> heard;
	Vector3 listener;
	SoundTracer::Room room;
	Geometry own; // Given by add_faces(), set_boxes() and set_ground().
	LocalVector<Part> scene; // What the scene was found to be.
	LocalVector<Part> finding; // What it is being found to be, a little each frame.
	LocalVector<Visit> visits;
	HashMap<ObjectID, Ref<SoundMeshReading>> mesh_faces, mesh_faces_seen; // (one mesh's are read once)
	Ref<SoundMeshReader> reader;
	LocalVector<Ref<SoundMeshReading>> awaited;
	bool arrived = false;
	double published = 0.0;
	bool scene_wanted = true;
	bool geometry_wanted = true;
	double clock = 0.0;
	float quietest = 0.0f; // Of the loudest max_sounds, the last time round.
	uint32_t traced_count = 0;
	bool new_sound = false;
	double since_trace = 1e9;
	double last_ms = 0.0;
	double last_main_usec = 0.0;
	double main_usec = 0.0;
	bool hardware_used = false;
	uint64_t traces = 0;
	uint32_t triangle_count = 0;
	double worst_main_usec = 0.0;

	Thread thread;
	Semaphore wake;
	SafeFlag quit;
	SafeFlag busy;
	SafeFlag done;
	Job job;

	bool _ask(ObjectID p_id, const Vector3 &p_source, AudioStreamPlayer3D::TracedResponse &r_response);
	static bool _hook(const AudioStreamPlayer3D *p_player, const Vector3 &p_source, const Vector3 &p_listener, AudioStreamPlayer3D::TracedResponse &r_response);
	static void _thread_main(void *p_self);
	void _run_job();
	void _start_job();
	void _finish_job();
	bool _borrow(Heard &r_heard) const;
	void _visit(const Visit &p_visit);
	void _collect(uint64_t p_usec);
	void _poke();
	void _snapshot(Geometry *r_geometry) const;
	void _await(const Ref<SoundMeshReading> &p_reading);
	static void _expand(const Geometry &p_geometry, PackedVector3Array &r_faces, PackedInt32Array &r_materials, LocalVector<StringName> &r_presets);
	Vector3 _out_of_solid(const Vector3 &p_at) const;
	void _activate();
	void _deactivate();
	void _tick(double p_delta);

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }
	void set_hardware(bool p_hardware) { hardware = p_hardware; }
	bool is_hardware() const { return hardware; }
	void set_synchronous(bool p_synchronous);
	bool is_synchronous() const { return synchronous; }
	void set_delay(bool p_delay) { delay = p_delay; }
	bool is_delay() const { return delay; }
	void set_echo(bool p_echo) { echo = p_echo; }
	bool is_echo() const { return echo; }
	void set_geometry_root(const NodePath &p_root) { geometry_root = p_root; }
	NodePath get_geometry_root() const { return geometry_root; }
	void set_material(const StringName &p_material) { material = p_material; }
	StringName get_material() const { return material; }
	void set_rays(int p_rays) { rays = CLAMP(p_rays, 64, 16384); }
	int get_rays() const { return rays; }
	void set_rate(float p_rate) { rate = CLAMP(p_rate, 1.0f, 60.0f); }
	float get_rate() const { return rate; }
	void set_radius(float p_radius) { radius = MAX(p_radius, 0.01f); }
	float get_radius() const { return radius; }
	void set_speed(float p_speed) { speed = MAX(p_speed, 1.0f); }
	float get_speed() const { return speed; }
	void set_echo_volume_db(float p_db) { echo_volume_db = p_db; }
	float get_echo_volume_db() const { return echo_volume_db; }

	void set_echo_send(const StringName &p_bus);
	StringName get_echo_send() const { return echo_send; }
	void set_units_per_meter(float p_units) {
		units_per_meter = MAX(p_units, 0.001f);
		geometry_wanted = true;
	}
	float get_units_per_meter() const { return units_per_meter; }
	void set_amount(float p_amount) { amount = CLAMP(p_amount, 0.0f, 1.0f); }
	float get_amount() const { return amount; }
	void set_muffle_limit_db(float p_db) { muffle_limit_db = MAX(p_db, 0.0f); }
	float get_muffle_limit_db() const { return muffle_limit_db; }
	void set_max_sounds(int p_count) { max_sounds = CLAMP(p_count, 1, 512); }
	int get_max_sounds() const { return max_sounds; }
	void set_spread_msec(float p_msec) { spread_msec = MAX(p_msec, 0.01f); }
	float get_spread_msec() const { return spread_msec; }

	void rebuild();
	bool is_rebuilding() const { return scene_wanted || !visits.is_empty() || !awaited.is_empty(); }
	void add_faces(const PackedVector3Array &p_faces, const StringName &p_material);
	void clear_faces();
	void set_boxes(const StringName &p_name, const PackedFloat32Array &p_boxes, const StringName &p_material);
	void set_ground(const PackedFloat32Array &p_heights, int p_columns, float p_spacing, const Vector3 &p_origin, const StringName &p_material);

	Dictionary hear(int64_t p_voice, const Vector3 &p_position, bool p_starting = false, float p_loudness = 1.0f);
	Dictionary get_heard(Object *p_player) const;
	Dictionary get_room() const;
	Dictionary get_costs();

	TracedSound();
	~TracedSound();
};
