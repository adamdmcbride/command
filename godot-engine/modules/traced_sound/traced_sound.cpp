/**************************************************************************/
/*  traced_sound.cpp                                                      */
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

#include "traced_sound.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/3d/audio_listener_3d.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "servers/audio/audio_server.h"

TracedSound *TracedSound::active = nullptr;

/* The players ask, each physics frame they sound. */

bool TracedSound::_hook(const AudioStreamPlayer3D *p_player, const Vector3 &p_source, const Vector3 &p_listener, AudioStreamPlayer3D::TracedResponse &r_response) {
	TracedSound *self = active;
	if (self == nullptr) {
		return false;
	}
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	self->listener = p_listener;
	const bool known = self->_ask(p_player->get_instance_id(), p_source, r_response);
	self->main_usec += OS::get_singleton()->get_ticks_usec() - start;
	return known;
}

// A sound beside one already traced is heard as that one is, until its own turn.
bool TracedSound::_borrow(Heard &r_heard) const {
	const Heard *nearest = nullptr;
	float best = MAX(listener.distance_to(r_heard.position) * 0.05f, units_per_meter);
	for (const KeyValue<ObjectID, Heard> &E : heard) {
		if (E.value.ready && &E.value != &r_heard) {
			const float d = E.value.position.distance_to(r_heard.position);
			if (d < best) {
				best = d;
				nearest = &E.value;
			}
		}
	}
	if (nearest == nullptr) {
		return false;
	}
	r_heard.path = nearest->path;
	r_heard.path.heard_length += (listener.distance_to(r_heard.position) - listener.distance_to(nearest->position)) / units_per_meter;
	r_heard.gain = nearest->gain;
	r_heard.high = nearest->high;
	r_heard.echo = nearest->echo;
	r_heard.direction = nearest->direction;
	r_heard.traced_at = r_heard.position;
	r_heard.ready = true;
	return true;
}

bool TracedSound::_ask(ObjectID p_id, const Vector3 &p_source, AudioStreamPlayer3D::TracedResponse &r_response) {
	Heard *h = heard.getptr(p_id);
	if (h == nullptr) {
		Heard fresh;
		fresh.since = clock;
		fresh.starting = r_response.starting;
		fresh.position = p_source;
		if (!synchronous) {
			_borrow(fresh);
		}
		new_sound = new_sound || !fresh.ready;
		h = &heard.insert(p_id, fresh)->value;
	} else if (r_response.starting && !h->starting) {
		// The next sound of a player that has played before (a pool of voices): elsewhere, it is another sound.
		h->starting = true;
		h->since = clock;
		if (h->ready && h->traced_at.distance_to(p_source) > units_per_meter) {
			h->ready = false;
			h->path = SoundTracer::Path();
			h->position = p_source;
			h->gain = 1.0f;
			h->high = 1.0f;
			h->echo = 0.0f;
			if (synchronous || !_borrow(*h)) {
				new_sound = true;
			}
		}
	}
	h->position = p_source;
	h->asked = clock;
	h->loudness = r_response.loudness;
	if (!h->ready && synchronous) {
		_start_job();
		_run_job();
		_finish_job();
		h = heard.getptr(p_id);
	}
	if (!h->ready) {
		// A sound not traced yet waits a moment at most, and what it waited comes off its delay; one too soft to
		// be traced does not wait.
		r_response.wait = h->starting && clock - h->since < 0.06 && h->loudness >= quietest;
		h->starting = r_response.wait;
		return false;
	}
	h->starting = false;
	const float d = p_source.distance_to(listener);
	r_response.position = listener + h->direction * d;
	// (amount: of the muffling, in decibels, as much as is wanted)
	const float least = Math::db_to_linear(-muffle_limit_db);
	r_response.gain = Math::pow(MAX(h->gain, least), amount);
	r_response.high_gain = Math::pow(MAX(h->high, least), amount);
	r_response.high_cutoff_hz = 2000.0f;
	if (delay) {
		const float waited = r_response.starting ? float(clock - h->since) : 0.0f;
		r_response.delay = MAX(h->path.heard_length / speed - waited, 0.0f);
	}
	if (echo && room.decay[1] > 0.0f) {
		r_response.reverb_bus = bus;
		r_response.reverb = h->echo;
	}
	return true;
}

// For a mixer of one's own: where a voice is, in; how it is heard, out. Call it each physics frame the voice sounds.
Dictionary TracedSound::hear(int64_t p_voice, const Vector3 &p_position, bool p_starting, float p_loudness) {
	Dictionary d;
	AudioStreamPlayer3D::TracedResponse r;
	r.starting = p_starting;
	r.loudness = p_loudness;
	r.position = p_position;
	bool known = false;
	if (active == this) {
		const Viewport *vp = get_viewport();
		const Node3D *ear = vp->get_audio_listener_3d();
		if (ear == nullptr) {
			ear = vp->get_camera_3d();
		}
		if (ear != nullptr) {
			listener = ear->get_global_position();
			known = _ask(ObjectID(uint64_t(p_voice) | (uint64_t(1) << 62)), p_position, r);
		}
	}
	d["ready"] = known;
	d["wait"] = r.wait;
	d["position"] = r.position;
	d["gain"] = r.gain;
	d["high_gain"] = r.high_gain;
	d["delay"] = r.delay;
	d["echo"] = r.reverb;
	d["echo_bus"] = r.reverb_bus;
	return d;
}

/* Tracing. */

void TracedSound::_thread_main(void *p_self) {
	Thread::set_name("Traced sound");
	TracedSound *self = static_cast<TracedSound *>(p_self);
	while (true) {
		self->wake.wait();
		if (self->quit.is_set()) {
			break;
		}
		self->_run_job();
		self->done.set();
	}
	self->tracer->shutdown();
}

void TracedSound::_run_job() {
	tracer->rays = job.rays;
	tracer->speed = job.speed;
	if (job.geometry) {
		PackedVector3Array faces;
		PackedInt32Array face_materials;
		LocalVector<StringName> presets;
		_expand(*job.geometry, faces, face_materials, presets);
		tracer->set_hardware(job.hardware);
		tracer->clear_materials();
		for (const StringName &name : presets) {
			tracer->add_preset(name);
		}
		tracer->set_geometry(faces, face_materials);
		job.ground = job.geometry->ground;
		job.boxes = job.geometry->boxes;
		job.units = job.geometry->units;
		job.triangles = faces.size() / 3;
		memdelete(job.geometry);
		job.geometry = nullptr;
	}
	const float scale = 1.0f / job.units;
	job.listener = _out_of_solid(job.listener) * scale;
	for (SoundTracer::Source &s : job.sources) {
		s.position = _out_of_solid(s.position) * scale;
	}
	tracer->trace_paths(job.listener, job.sources, job.paths, job.room);
	job.hardware_used = tracer->is_hardware_used();
	job.ms = tracer->get_last_trace_ms();
}

static int _preset_index(const StringName &p_name, LocalVector<StringName> &r_presets) {
	for (uint32_t i = 0; i < r_presets.size(); i++) {
		if (r_presets[i] == p_name) {
			return i;
		}
	}
	r_presets.push_back(p_name);
	return r_presets.size() - 1;
}

/* The world: on the thread, triangles of what it was given. */

void TracedSound::_expand(const Geometry &p_geometry, PackedVector3Array &r_faces, PackedInt32Array &r_materials, LocalVector<StringName> &r_presets) {
	const float scale = 1.0f / p_geometry.units;
	const Ground &ground = p_geometry.ground;
	const int rows = ground.columns > 1 ? ground.heights.size() / ground.columns : 0;
	uint64_t count = rows > 1 ? uint64_t(rows - 1) * (ground.columns - 1) * 2 : 0;
	LocalVector<Vector<Vector3>> all_faces;
	LocalVector<LocalVector<Transform3D>> all_places;
	for (const Part &part : p_geometry.parts) {
		Vector<Vector3> faces = part.mesh.is_valid() ? part.mesh->get_faces() : part.faces;
		if (part.mesh.is_null() && faces.is_empty()) {
			static const int corner[36] = { 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3 };
			faces.resize(36);
			Vector3 *f = faces.ptrw();
			for (int i = 0; i < 36; i++) {
				f[i] = part.box.position + part.box.size * Vector3(corner[i] & 1 ? 1 : 0, corner[i] & 2 ? 1 : 0, corner[i] & 4 ? 1 : 0);
			}
		}
		LocalVector<Transform3D> places;
		if (part.many.is_valid()) {
			for (const Transform3D &place : part.many->get_places()) {
				places.push_back(part.place * place);
			}
		} else {
			places.push_back(part.place);
		}
		count += uint64_t(faces.size() / 3) * places.size();
		all_faces.push_back(faces);
		all_places.push_back(places);
	}
	for (const KeyValue<StringName, Boxes> &E : p_geometry.boxes) {
		count += E.value.rows.size() / 7 * 12;
	}
	r_faces.resize(count * 3);
	r_materials.resize(count);
	Vector3 *v = r_faces.ptrw();
	int *m = r_materials.ptrw();
	for (uint32_t p = 0; p < p_geometry.parts.size(); p++) {
		const int index = _preset_index(p_geometry.parts[p].material, r_presets);
		const Vector3 *f = all_faces[p].ptr();
		const int vertices = all_faces[p].size() / 3 * 3;
		for (const Transform3D &place : all_places[p]) {
			for (int k = 0; k < vertices; k++) {
				*v++ = place.xform(f[k]) * scale;
				if (k % 3 == 0) {
					*m++ = index;
				}
			}
		}
	}
	for (const KeyValue<StringName, Boxes> &E : p_geometry.boxes) {
		const int index = _preset_index(E.value.material, r_presets);
		const float *r = E.value.rows.ptr();
		for (int i = 0; i < E.value.rows.size() / 7; i++, r += 7) {
			const Vector3 x = Vector3(r[3], 0, 0).rotated(Vector3(0, 1, 0), r[6]);
			const Vector3 z = Vector3(0, 0, r[5]).rotated(Vector3(0, 1, 0), r[6]);
			const Vector3 y(0, r[4], 0);
			Vector3 corners[8];
			for (int c = 0; c < 8; c++) {
				corners[c] = (Vector3(r[0], r[1], r[2]) + x * (c & 1 ? 1.0f : -1.0f) + y * (c & 2 ? 1.0f : -1.0f) + z * (c & 4 ? 1.0f : -1.0f)) * scale;
			}
			static const int sides[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
			for (const int(&side)[4] : sides) {
				for (const int k : { 0, 1, 2, 0, 2, 3 }) {
					*v++ = corners[side[k]];
				}
				*m++ = index;
				*m++ = index;
			}
		}
	}
	if (rows > 1) {
		const int index = _preset_index(ground.material, r_presets);
		const float *h = ground.heights.ptr();
		for (int z = 0; z + 1 < rows; z++) {
			for (int x = 0; x + 1 < ground.columns; x++) {
				Vector3 corners[4];
				for (int c = 0; c < 4; c++) {
					const int cx = x + (c & 1), cz = z + (c >> 1);
					corners[c] = (ground.origin + Vector3(cx * ground.spacing, h[cz * ground.columns + cx], cz * ground.spacing)) * scale;
				}
				for (const int k : { 0, 1, 2, 2, 1, 3 }) {
					*v++ = corners[k];
				}
				*m++ = index;
				*m++ = index;
			}
		}
	}
}

// What sounds inside a box, or under the ground as it is known here (a gun within its own unit's box), sounds from the top.
Vector3 TracedSound::_out_of_solid(const Vector3 &p_at) const {
	Vector3 at = p_at;
	const float clear = 0.25f * job.units;
	const Ground &g = job.ground;
	if (g.columns > 1) {
		const int rows = g.heights.size() / g.columns;
		const float x = (at.x - g.origin.x) / g.spacing, z = (at.z - g.origin.z) / g.spacing;
		if (rows > 1 && x >= 0 && z >= 0 && x < g.columns - 1 && z < rows - 1) {
			const int ix = int(x), iz = int(z);
			const float fx = x - ix, fz = z - iz;
			const float *h = g.heights.ptr() + iz * g.columns + ix;
			// (as its two triangles have it)
			const float height = fx + fz <= 1.0f ? h[0] + (h[1] - h[0]) * fx + (h[g.columns] - h[0]) * fz : h[g.columns + 1] + (h[g.columns] - h[g.columns + 1]) * (1.0f - fx) + (h[1] - h[g.columns + 1]) * (1.0f - fz);
			at.y = MAX(at.y, g.origin.y + height + clear);
		}
	}
	for (const KeyValue<StringName, Boxes> &E : job.boxes) {
		const float *r = E.value.rows.ptr();
		for (int i = 0; i < E.value.rows.size() / 7; i++, r += 7) {
			const float dx = at.x - r[0], dz = at.z - r[2];
			const float reach = r[3] + r[5] + clear * 2.0f;
			if (Math::abs(dx) > reach || Math::abs(dz) > reach || at.y > r[1] + r[4] + clear || at.y < r[1] - r[4] - clear) {
				continue;
			}
			const Vector3 local = Vector3(dx, 0, dz).rotated(Vector3(0, 1, 0), -r[6]);
			if (Math::abs(local.x) < r[3] + clear && Math::abs(local.z) < r[5] + clear) {
				at.y = r[1] + r[4] + clear;
			}
		}
	}
	return at;
}

/* The scene's meshes, found a little each frame. */

void TracedSound::_visit(const Visit &p_visit) {
	Node *node = Object::cast_to<Node>(ObjectDB::get_instance(p_visit.node));
	if (node == nullptr) {
		return; // (gone since)
	}
	StringName name = p_visit.material;
	if (node->has_meta(SNAME("sound_material"))) {
		name = node->get_meta(SNAME("sound_material"));
	}
	if (name == SNAME("none")) {
		return;
	}
	Node3D *solid = Object::cast_to<Node3D>(node);
	if (solid == nullptr || solid->is_visible_in_tree()) {
		Part part;
		part.material = name;
		Ref<Mesh> mesh;
		Ref<MultiMesh> many;
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(node);
		MultiMeshInstance3D *mmi = Object::cast_to<MultiMeshInstance3D>(node);
		if (mi) {
			mesh = mi->get_mesh();
		} else if (mmi && mmi->get_multimesh().is_valid() && mmi->get_multimesh()->get_transform_format() == MultiMesh::TRANSFORM_3D) {
			many = mmi->get_multimesh();
			mesh = many->get_mesh();
		}
		if (mesh.is_valid() && mesh->get_surface_count() > 0) {
			const bool wait = synchronous || !SoundMeshReader::is_available();
			part.place = solid->get_global_transform();
			part.box = mesh->get_aabb();
			const ObjectID id = mesh->get_instance_id();
			if (mesh_faces_seen.has(id)) {
				part.mesh = mesh_faces_seen[id];
			} else {
				if (mesh_faces.has(id)) {
					part.mesh = mesh_faces[id];
				} else {
					part.mesh.instantiate();
					if (wait) {
						part.mesh->read_now(mesh);
					} else {
						part.mesh->set_mesh(mesh);
						_await(part.mesh);
					}
				}
				mesh_faces_seen[id] = part.mesh;
			}
			if (many.is_valid()) {
				part.many.instantiate();
				if (wait) {
					part.many->read_now(many);
				} else {
					part.many->set_multimesh(many);
					_await(part.many);
				}
			}
			finding.push_back(part);
		}
	}
	for (int i = node->get_child_count() - 1; i >= 0; i--) {
		visits.push_back({ node->get_child(i)->get_instance_id(), name });
	}
}

void TracedSound::_collect(uint64_t p_usec) {
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	if (visits.is_empty()) {
		scene_wanted = false;
		finding.clear();
		for (const KeyValue<ObjectID, Ref<SoundMeshReading>> &E : mesh_faces_seen) {
			mesh_faces[E.key] = E.value; // (begun anew before it was done)
		}
		mesh_faces_seen.clear();
		Node *from = geometry_root.is_empty() ? get_tree()->get_root() : get_node_or_null(geometry_root);
		if (from) {
			visits.push_back({ from->get_instance_id(), material });
		}
	}
	while (!visits.is_empty()) {
		const Visit visit = visits[visits.size() - 1];
		visits.resize(visits.size() - 1);
		_visit(visit);
		if (OS::get_singleton()->get_ticks_usec() - start >= p_usec) {
			break;
		}
	}
	if (visits.is_empty()) {
		scene = finding;
		finding.clear();
		mesh_faces = mesh_faces_seen; // (a mesh no longer there is forgotten, and one changed is read again by clear_faces())
		mesh_faces_seen.clear();
		geometry_wanted = true;
	}
}

void TracedSound::_await(const Ref<SoundMeshReading> &p_reading) {
	reader->read(p_reading);
	awaited.push_back(p_reading);
}

// The world as far as it is known: what isn't read yet is its box, or (the listener in it, or many) not there.
void TracedSound::_snapshot(Geometry *r_geometry) const {
	for (const Part &part : scene) {
		if (part.many.is_valid() && !part.many->is_ready()) {
			continue;
		}
		Part now = part;
		if (!part.mesh->is_ready()) {
			now.mesh.unref();
			if (part.many.is_null() && part.box.grow(0.01f).has_point(part.place.affine_inverse().xform(listener))) {
				continue;
			}
		}
		r_geometry->parts.push_back(now);
	}
}

void TracedSound::rebuild() {
	scene_wanted = true;
}

void TracedSound::_start_job() {
	if (synchronous) {
		while (scene_wanted || !visits.is_empty()) {
			_collect(UINT64_MAX);
		}
	}
	if (geometry_wanted) {
		geometry_wanted = false;
		Geometry *g = memnew(Geometry);
		*g = own;
		_snapshot(g);
		g->units = units_per_meter;
		if (job.geometry) {
			memdelete(job.geometry);
		}
		job.geometry = g;
	}
	job.listener = listener;
	job.hardware = hardware;
	job.rays = rays;
	job.speed = speed;
	job.ids.clear();
	job.sources.clear();
	// The loudest max_sounds; the others keep what they have.
	struct Loud {
		float loudness;
		ObjectID id;
		bool operator<(const Loud &p_other) const { return loudness > p_other.loudness; }
	};
	LocalVector<Loud> order;
	for (const KeyValue<ObjectID, Heard> &E : heard) {
		order.push_back({ E.value.loudness, E.key });
	}
	quietest = 0.0f;
	if (order.size() > uint32_t(max_sounds)) {
		order.sort();
		order.resize(max_sounds);
		quietest = order[max_sounds - 1].loudness;
	}
	for (const Loud &loud : order) {
		const Heard &h = heard[loud.id];
		SoundTracer::Source s;
		s.position = h.position;
		s.radius = radius;
		s.has_guess = h.ready && h.path.bend_length > 0.0f;
		s.guess = h.path.bend;
		job.ids.push_back(loud.id);
		job.sources.push_back(s);
	}
	job.places.resize(job.sources.size());
	for (uint32_t i = 0; i < job.sources.size(); i++) {
		job.places[i] = job.sources[i].position;
	}
	traced_count = job.ids.size();
	since_trace = 0.0;
	new_sound = false;
}

void TracedSound::_finish_job() {
	for (uint32_t i = 0; i < job.ids.size(); i++) {
		Heard *h = heard.getptr(job.ids[i]);
		if (h == nullptr) {
			continue;
		}
		if (!h->ready && h->position.distance_to(job.places[i]) > units_per_meter) {
			new_sound = true; // (asked for elsewhere while this was traced)
			continue;
		}
		h->path = job.paths[i];
		h->traced_at = job.places[i];
		if (!h->ready) {
			h->ready = true;
			h->direction = h->path.heard_direction;
			if (!h->starting && !synchronous) {
				continue; // (sounding already, as Godot has it: it goes over to this, from in the open)
			}
			h->gain = h->path.gain[0];
			h->high = h->path.gain[2] / MAX(h->path.gain[0], 1e-5f);
			h->echo = Math::sqrt(h->path.echo[1]);
		}
	}
	for (int k = 0; k < 3; k++) {
		room.decay[k] = traces == 0 ? job.room.decay[k] : Math::lerp(room.decay[k], job.room.decay[k], 0.3f);
	}
	room.mean_path = job.room.mean_path;
	last_ms = job.ms;
	triangle_count = job.triangles;
	hardware_used = job.hardware_used;
	traces++;
	if (reverb.is_valid()) {
		reverb->set_decay_low(room.decay[0]);
		reverb->set_decay(room.decay[1]);
		reverb->set_decay_high(room.decay[2]);
		reverb->set_spacing(room.mean_path / speed);
	}
}

void TracedSound::_tick(double p_delta) {
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	clock += p_delta;
	if (scene_wanted || !visits.is_empty()) {
		_collect(uint64_t(spread_msec * 1000.0f));
	}
	if (!awaited.is_empty()) {
		reader->step();
		for (int i = int(awaited.size()) - 1; i >= 0; i--) {
			if (awaited[i]->is_ready()) {
				awaited.remove_at_unordered(i);
				arrived = true;
			}
		}
	}
	if (arrived && (awaited.is_empty() || clock - published > 0.25)) {
		arrived = false;
		published = clock;
		geometry_wanted = true;
	}
	main_usec += SoundMeshReader::take_usec();
	if (done.is_set()) {
		done.clear();
		busy.clear();
		_finish_job();
	}
	LocalVector<ObjectID> gone;
	for (KeyValue<ObjectID, Heard> &E : heard) {
		Heard &h = E.value;
		if (clock - h.asked > 0.5) {
			gone.push_back(E.key);
			continue;
		}
		if (h.ready) {
			const float a = MIN(1.0f, float(p_delta) * 15.0f);
			h.gain = Math::lerp(h.gain, h.path.gain[0], a);
			h.high = Math::lerp(h.high, h.path.gain[2] / MAX(h.path.gain[0], 1e-5f), a);
			h.echo = Math::lerp(h.echo, float(Math::sqrt(h.path.echo[1])), a);
			const Vector3 mixed = h.direction.lerp(h.path.heard_direction, a);
			h.direction = mixed.length() > 0.01f ? mixed.normalized() : h.path.heard_direction;
		}
	}
	for (const ObjectID &id : gone) {
		heard.erase(id);
	}
	_poke();
	if (reverb.is_valid()) {
		const int index = AudioServer::get_singleton()->get_bus_index(bus);
		if (index > 0 && AudioServer::get_singleton()->get_bus_volume_db(index) != echo_volume_db) {
			AudioServer::get_singleton()->set_bus_volume_db(index, echo_volume_db);
		}
	}
	since_trace += p_delta;
	if (!heard.is_empty() && (new_sound || since_trace >= 1.0 / rate)) {
		if (synchronous) {
			_start_job();
			_run_job();
			_finish_job();
		} else if (!busy.is_set()) {
			_start_job();
			busy.set();
			wake.post();
		}
	}
	last_main_usec = main_usec + (OS::get_singleton()->get_ticks_usec() - start);
	worst_main_usec = MAX(worst_main_usec, last_main_usec);
	main_usec = 0.0;
}

// Sounds that wait to start, and need not longer: at once, however seldom the physics steps.
void TracedSound::_poke() {
	LocalVector<ObjectID> due;
	for (const KeyValue<ObjectID, Heard> &E : heard) {
		if (E.value.starting && (E.value.ready || clock - E.value.since >= 0.06)) {
			due.push_back(E.key);
		}
	}
	for (const ObjectID &id : due) {
		AudioStreamPlayer3D *player = Object::cast_to<AudioStreamPlayer3D>(ObjectDB::get_instance(id));
		if (player != nullptr && player->is_inside_tree()) {
			player->notification(Node::NOTIFICATION_INTERNAL_PHYSICS_PROCESS);
		}
	}
}

void TracedSound::_activate() {
	if (active != nullptr || !enabled || !is_inside_tree() || Engine::get_singleton()->is_editor_hint()) {
		if (active != nullptr && active != this) {
			WARN_PRINT("One TracedSound is heard at a time; this one waits.");
		}
		return;
	}
	active = this;
	geometry_wanted = true;
	scene_wanted = true;
	traces = 0;
	tracer.instantiate();
	reader.instantiate();
	SoundMeshReader::take_usec();
	reverb.instantiate();
	AudioServer *as = AudioServer::get_singleton();
	as->add_bus();
	const int index = as->get_bus_count() - 1;
	as->set_bus_name(index, "TracedSound");
	bus = as->get_bus_name(index);
	as->set_bus_send(index, echo_send);
	as->add_bus_effect(index, reverb);
	if (!synchronous) {
		quit.clear();
		busy.clear();
		done.clear();
		thread.start(_thread_main, this);
	}
	AudioStreamPlayer3D::traced_func = _hook;
	set_process_internal(true);
}

void TracedSound::_deactivate() {
	if (active != this) {
		return;
	}
	AudioStreamPlayer3D::traced_func = nullptr;
	active = nullptr;
	set_process_internal(false);
	if (thread.is_started()) {
		quit.set();
		wake.post();
		thread.wait_to_finish();
	} else {
		tracer->shutdown();
	}
	if (job.geometry) {
		memdelete(job.geometry);
		job.geometry = nullptr;
	}
	tracer.unref();
	// (half read is not read)
	reader->clear();
	reader.unref();
	awaited.clear();
	visits.clear();
	finding.clear();
	scene.clear();
	mesh_faces.clear();
	mesh_faces_seen.clear();
	const int index = AudioServer::get_singleton()->get_bus_index(bus);
	if (index > 0) {
		AudioServer::get_singleton()->remove_bus(index);
	}
	reverb.unref();
	heard.clear();
}

void TracedSound::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_activate();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_deactivate();
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			if (active == this) {
				_tick(get_process_delta_time());
			}
		} break;
	}
}

void TracedSound::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	if (enabled) {
		_activate();
	} else {
		_deactivate();
	}
}

void TracedSound::set_synchronous(bool p_synchronous) {
	if (synchronous == p_synchronous) {
		return;
	}
	const bool was = active == this;
	_deactivate();
	synchronous = p_synchronous;
	if (was) {
		_activate();
	}
}

void TracedSound::set_echo_send(const StringName &p_bus) {
	echo_send = p_bus;
	const int index = active == this ? AudioServer::get_singleton()->get_bus_index(bus) : -1;
	if (index > 0) {
		AudioServer::get_singleton()->set_bus_send(index, echo_send);
	}
}

void TracedSound::add_faces(const PackedVector3Array &p_faces, const StringName &p_material) {
	ERR_FAIL_COND_MSG(p_faces.size() % 3 != 0, "The faces' vertices must come in threes.");
	Part part;
	part.faces = p_faces;
	part.material = p_material;
	own.parts.push_back(part);
	geometry_wanted = true;
}

void TracedSound::clear_faces() {
	own = Geometry();
	mesh_faces.clear();
	geometry_wanted = true;
}

// Boxes in place of those last given under this name: seven numbers each, its middle, its half size, its turn about the upright.
void TracedSound::set_boxes(const StringName &p_name, const PackedFloat32Array &p_boxes, const StringName &p_material) {
	ERR_FAIL_COND_MSG(p_boxes.size() % 7 != 0, "A box is seven numbers: its middle, its half size and its turn.");
	Boxes b;
	b.rows = p_boxes;
	b.material = p_material;
	own.boxes[p_name] = b;
	geometry_wanted = true;
}

void TracedSound::set_ground(const PackedFloat32Array &p_heights, int p_columns, float p_spacing, const Vector3 &p_origin, const StringName &p_material) {
	ERR_FAIL_COND_MSG(p_columns < 2 || p_spacing <= 0.0f || p_heights.size() % p_columns != 0, "The ground's heights must come in whole rows of two or more.");
	own.ground.heights = p_heights;
	own.ground.columns = p_columns;
	own.ground.spacing = p_spacing;
	own.ground.origin = p_origin;
	own.ground.material = p_material;
	geometry_wanted = true;
}

Dictionary TracedSound::get_heard(Object *p_player) const {
	Dictionary d;
	ERR_FAIL_NULL_V(p_player, d);
	const Heard *h = heard.getptr(p_player->get_instance_id());
	if (h == nullptr || !h->ready) {
		return d;
	}
	d["visible"] = h->path.visible;
	d["gain"] = Vector3(h->path.gain[0], h->path.gain[1], h->path.gain[2]);
	d["transmission"] = Vector3(h->path.transmission[0], h->path.transmission[1], h->path.transmission[2]);
	d["bend_length"] = h->path.bend_length;
	d["echo"] = Vector3(h->path.echo[0], h->path.echo[1], h->path.echo[2]);
	d["heard_length"] = h->path.heard_length;
	d["heard_direction"] = h->path.heard_direction;
	return d;
}

Dictionary TracedSound::get_room() const {
	Dictionary d;
	d["decay"] = Vector3(room.decay[0], room.decay[1], room.decay[2]);
	d["mean_path"] = room.mean_path;
	return d;
}

Dictionary TracedSound::get_costs() {
	Dictionary d;
	d["trace_ms"] = last_ms;
	d["main_usec"] = last_main_usec;
	d["main_usec_worst"] = worst_main_usec; // (since last asked)
	worst_main_usec = 0.0;
	d["traced"] = traced_count;
	d["hardware"] = hardware_used;
	d["traces"] = traces;
	d["sounds"] = heard.size();
	d["triangles"] = triangle_count;
	return d;
}

void TracedSound::_bind_methods() {
#define TRACED_PROPERTY(m_type, m_name, m_get, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, #m_name), &TracedSound::set_##m_name); \
	ClassDB::bind_method(D_METHOD(#m_get), &TracedSound::m_get); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, #m_get);
	TRACED_PROPERTY(BOOL, enabled, is_enabled, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(NODE_PATH, geometry_root, get_geometry_root, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(STRING_NAME, material, get_material, PROPERTY_HINT_ENUM_SUGGESTION, "brick,carpet,ceramic,concrete,glass,gravel,metal,plaster,rock,wood")
	TRACED_PROPERTY(BOOL, delay, is_delay, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(BOOL, echo, is_echo, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(FLOAT, echo_volume_db, get_echo_volume_db, PROPERTY_HINT_RANGE, "-60,12,0.1,suffix:dB")
	TRACED_PROPERTY(FLOAT, speed, get_speed, PROPERTY_HINT_RANGE, "1,2000,1,or_greater,suffix:m/s")
	TRACED_PROPERTY(FLOAT, radius, get_radius, PROPERTY_HINT_RANGE, "0.01,10,0.01,suffix:m")
	TRACED_PROPERTY(INT, rays, get_rays, PROPERTY_HINT_RANGE, "64,16384,64")
	TRACED_PROPERTY(FLOAT, rate, get_rate, PROPERTY_HINT_RANGE, "1,60,1,suffix:Hz")
	TRACED_PROPERTY(BOOL, hardware, is_hardware, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(BOOL, synchronous, is_synchronous, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(STRING_NAME, echo_send, get_echo_send, PROPERTY_HINT_NONE, "")
	TRACED_PROPERTY(FLOAT, units_per_meter, get_units_per_meter, PROPERTY_HINT_RANGE, "0.01,100,0.01,or_greater")
	TRACED_PROPERTY(FLOAT, amount, get_amount, PROPERTY_HINT_RANGE, "0,1,0.01")
	TRACED_PROPERTY(FLOAT, muffle_limit_db, get_muffle_limit_db, PROPERTY_HINT_RANGE, "0,80,0.1,suffix:dB")
	TRACED_PROPERTY(INT, max_sounds, get_max_sounds, PROPERTY_HINT_RANGE, "1,512,1")
	TRACED_PROPERTY(FLOAT, spread_msec, get_spread_msec, PROPERTY_HINT_RANGE, "0.01,10,0.01,or_greater,suffix:ms")
#undef TRACED_PROPERTY
	ClassDB::bind_method(D_METHOD("rebuild"), &TracedSound::rebuild);
	ClassDB::bind_method(D_METHOD("is_rebuilding"), &TracedSound::is_rebuilding);
	ClassDB::bind_method(D_METHOD("set_boxes", "name", "boxes", "material"), &TracedSound::set_boxes);
	ClassDB::bind_method(D_METHOD("set_ground", "heights", "columns", "spacing", "origin", "material"), &TracedSound::set_ground);
	ClassDB::bind_method(D_METHOD("add_faces", "faces", "material"), &TracedSound::add_faces);
	ClassDB::bind_method(D_METHOD("clear_faces"), &TracedSound::clear_faces);
	ClassDB::bind_method(D_METHOD("hear", "voice", "position", "starting", "loudness"), &TracedSound::hear, DEFVAL(false), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_heard", "player"), &TracedSound::get_heard);
	ClassDB::bind_method(D_METHOD("get_room"), &TracedSound::get_room);
	ClassDB::bind_method(D_METHOD("get_costs"), &TracedSound::get_costs);
}

TracedSound::TracedSound() {}

TracedSound::~TracedSound() {
	_deactivate();
}
