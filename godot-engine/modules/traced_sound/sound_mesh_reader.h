/**************************************************************************/
/*  sound_mesh_reader.h                                                     */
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

#include "core/object/ref_counted.h"
#include "core/os/mutex.h"
#include "core/templates/local_vector.h"
#include "core/templates/safe_refcount.h"
#include "scene/resources/mesh.h"
#include "scene/resources/multimesh.h"

// A mesh's triangles, or a multimesh's places, on their way back from the device.
class SoundMeshReading : public RefCounted {
	GDCLASS(SoundMeshReading, RefCounted);
	friend class SoundMeshReader;

	struct Target {
		RID buffer;
		uint32_t from = 0; // In the buffer.
		uint32_t asked = 0;
		Vector<uint8_t> bytes;
	};
	struct Surface {
		int vertices = -1; // Targets.
		int indices = -1;
		uint32_t vertex_count = 0;
		uint32_t index_count = 0;
		bool compressed = false;
		Transform3D decompress;
	};

	RID rid;
	bool many = false;
	bool begun = false;
	bool asked_all = false;
	uint32_t waiting = 0;
	uint32_t stride = 0; // A multimesh's, in floats.
	LocalVector<Target> targets;
	LocalVector<Surface> surfaces;
	SafeFlag ready;

	bool unpacked = false;
	Vector<Vector3> faces;
	LocalVector<Transform3D> places;

	bool _begin();
	bool _ask(uint32_t &r_left); // True once all is asked for.
	bool _current(uint32_t p_target) const;
	void _unpack();
	static void _got(const Vector<uint8_t> &p_data, uint64_t p_id, int p_target, int p_offset);

public:
	bool is_ready() const { return ready.is_set(); }
	// Once ready, and from one thread at a time.
	const Vector<Vector3> &get_faces();
	const LocalVector<Transform3D> &get_places();

	void set_mesh(const Ref<Mesh> &p_mesh) { rid = p_mesh->get_rid(); }
	void set_multimesh(const Ref<MultiMesh> &p_multimesh);
	// At once, waiting for the device.
	void read_now(const Ref<Mesh> &p_mesh);
	void read_now(const Ref<MultiMesh> &p_multimesh);
};

// Reads meshes back without waiting for the device: a few asked for each frame, which come frames later.
class SoundMeshReader : public RefCounted {
	GDCLASS(SoundMeshReader, RefCounted);

	Mutex mutex;
	LocalVector<Ref<SoundMeshReading>> queue;

	void _step();

public:
	static bool is_available();
	static uint64_t take_usec(); // What the bytes' arriving has taken of the frames since last asked.
	void read(const Ref<SoundMeshReading> &p_reading);
	void step();
	void clear();
};
