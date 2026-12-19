/**************************************************************************/
/*  sound_mesh_reader.cpp                                                   */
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

#include "sound_mesh_reader.h"

#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_server.h"

#ifdef RD_ENABLED
#include "servers/rendering/renderer_rd/storage_rd/mesh_storage.h"
#include "servers/rendering/rendering_device.h"
#endif

static constexpr uint32_t BYTES_A_FRAME = 512 * 1024;
static constexpr uint32_t BYTES_AT_ONCE = 256 * 1024; // (one of the device's staging blocks)
static constexpr int READINGS_A_FRAME = 8;
static constexpr int MOST_PLACES = 4096;

static SafeNumeric<uint64_t> arriving_usec;

bool SoundMeshReading::_begin() {
	begun = true;
#ifdef RD_ENABLED
	RendererRD::MeshStorage *storage = RendererRD::MeshStorage::get_singleton();
	if (many) {
		if (!storage->owns_multimesh(rid)) {
			return false;
		}
		uint32_t count = 0, first = 0;
		const float *local = nullptr;
		RID buffer;
		if (!storage->multimesh_find_transforms(rid, local, buffer, first, count, stride)) {
			return false;
		}
		count = MIN(count, uint32_t(MOST_PLACES));
		if (count == 0) {
			return false;
		}
		Target t;
		t.buffer = buffer;
		t.from = first * stride * sizeof(float);
		t.bytes.resize(count * stride * sizeof(float));
		if (local) {
			memcpy(t.bytes.ptrw(), local, t.bytes.size());
			t.asked = t.bytes.size();
		}
		targets.push_back(t);
		return true;
	}
	if (!storage->owns_mesh(rid)) {
		return false;
	}
	const int count = storage->mesh_get_surface_count(rid);
	for (int i = 0; i < count; i++) {
		RendererRD::MeshStorage::RTSurfaceGeometry geometry;
		if (!storage->mesh_surface_get_rt_geometry(storage->mesh_get_surface(rid, uint32_t(i)), geometry)) {
			continue;
		}
		Surface s;
		s.vertex_count = geometry.vertex_count;
		s.compressed = geometry.vertex_format == RD::DATA_FORMAT_R16G16B16A16_UNORM;
		s.decompress = geometry.decompress;
		Target t;
		t.buffer = geometry.vertex_buffer;
		t.bytes.resize(geometry.vertex_count * geometry.vertex_stride);
		s.vertices = targets.size();
		targets.push_back(t);
		if (geometry.index_count > 0 && geometry.index_buffer.is_valid()) {
			s.index_count = geometry.index_count;
			t.buffer = geometry.index_buffer;
			t.bytes = Vector<uint8_t>();
			t.bytes.resize(geometry.index_count * (geometry.vertex_count <= 65536 ? 2 : 4));
			s.indices = targets.size();
			targets.push_back(t);
		}
		surfaces.push_back(s);
	}
	return !targets.is_empty();
#else
	return false;
#endif
}

// Is the target's buffer still there (a mesh can be changed or freed while it is read)?
bool SoundMeshReading::_current(uint32_t p_target) const {
#ifdef RD_ENABLED
	RendererRD::MeshStorage *storage = RendererRD::MeshStorage::get_singleton();
	if (many) {
		return storage->owns_multimesh(rid) && storage->multimesh_get_gpu_buffer(rid) == targets[p_target].buffer;
	}
	if (!storage->owns_mesh(rid)) {
		return false;
	}
	const int count = storage->mesh_get_surface_count(rid);
	for (int i = 0; i < count; i++) {
		RendererRD::MeshStorage::RTSurfaceGeometry geometry;
		if (storage->mesh_surface_get_rt_geometry(storage->mesh_get_surface(rid, uint32_t(i)), geometry) && (geometry.vertex_buffer == targets[p_target].buffer || geometry.index_buffer == targets[p_target].buffer)) {
			return true;
		}
	}
#endif
	return false;
}

bool SoundMeshReading::_ask(uint32_t &r_left) {
#ifdef RD_ENABLED
	bool good = begun || _begin();
	for (uint32_t i = 0; good && i < targets.size(); i++) {
		Target &t = targets[i];
		const uint32_t size = t.bytes.size();
		if (t.asked >= size) {
			continue;
		}
		good = _current(i);
		while (good && t.asked < size) {
			if (r_left == 0) {
				return false;
			}
			const uint32_t piece = MIN(MIN(size - t.asked, BYTES_AT_ONCE), r_left);
			// (a copy is in whole words)
			good = RD::get_singleton()->buffer_get_data_async(t.buffer, callable_mp_static(&SoundMeshReading::_got).bind(uint64_t(get_instance_id()), int(i), int(t.asked)), t.from + t.asked, (piece + 3) & ~3u) == OK;
			t.asked += piece;
			r_left -= piece;
			waiting += good ? 1 : 0;
		}
	}
	if (!good) {
		targets.clear();
		surfaces.clear();
	}
#endif
	asked_all = true;
	if (waiting == 0) {
		ready.set();
	}
	return true;
}

void SoundMeshReading::_got(const Vector<uint8_t> &p_data, uint64_t p_id, int p_target, int p_offset) {
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	Ref<SoundMeshReading> r = Ref<SoundMeshReading>(ObjectDB::get_instance<SoundMeshReading>(ObjectID(p_id)));
	if (r.is_null()) {
		return; // (no longer wanted)
	}
	if (uint32_t(p_target) < r->targets.size()) {
		Vector<uint8_t> &bytes = r->targets[p_target].bytes;
		const int size = MIN(p_data.size(), bytes.size() - p_offset);
		if (size > 0) {
			memcpy(bytes.ptrw() + p_offset, p_data.ptr(), size);
		}
	}
	r->waiting--;
	if (r->asked_all && r->waiting == 0) {
		r->ready.set();
	}
	arriving_usec.add(OS::get_singleton()->get_ticks_usec() - start);
}

void SoundMeshReading::_unpack() {
	if (unpacked) {
		return;
	}
	unpacked = true;
	if (many) {
		for (const Target &t : targets) {
			const float *f = reinterpret_cast<const float *>(t.bytes.ptr());
			for (uint32_t i = 0; i < t.bytes.size() / (stride * sizeof(float)); i++, f += stride) {
				places.push_back(Transform3D(Basis(f[0], f[1], f[2], f[4], f[5], f[6], f[8], f[9], f[10]), Vector3(f[3], f[7], f[11])));
			}
		}
	}
	for (const Surface &s : surfaces) {
		const uint8_t *v = targets[s.vertices].bytes.ptr();
		const uint8_t *n = s.indices < 0 ? nullptr : targets[s.indices].bytes.ptr();
		const uint32_t count = (n ? s.index_count : s.vertex_count) / 3 * 3;
		const int from = faces.size();
		faces.resize(from + count);
		Vector3 *w = faces.ptrw() + from;
		for (uint32_t k = 0; k < count; k++) {
			uint32_t at = k;
			if (n) {
				at = s.vertex_count <= 65536 ? reinterpret_cast<const uint16_t *>(n)[k] : reinterpret_cast<const uint32_t *>(n)[k];
			}
			if (at >= s.vertex_count) {
				w[k] = Vector3();
			} else if (s.compressed) {
				const uint16_t *p = reinterpret_cast<const uint16_t *>(v) + at * 4;
				w[k] = s.decompress.xform(Vector3(p[0], p[1], p[2]) / 65535.0f);
			} else {
				const float *p = reinterpret_cast<const float *>(v) + at * 3;
				w[k] = Vector3(p[0], p[1], p[2]);
			}
		}
	}
	targets.clear();
	surfaces.clear();
}

const Vector<Vector3> &SoundMeshReading::get_faces() {
	_unpack();
	return faces;
}

const LocalVector<Transform3D> &SoundMeshReading::get_places() {
	_unpack();
	return places;
}

void SoundMeshReading::set_multimesh(const Ref<MultiMesh> &p_multimesh) {
	many = true;
	rid = p_multimesh->get_rid();
}

void SoundMeshReading::read_now(const Ref<Mesh> &p_mesh) {
	// (as it is stored: what there is to unpack waits for get_faces())
	for (int i = 0; i < p_mesh->get_surface_count(); i++) {
		const RenderingServerTypes::SurfaceData data = RenderingServer::get_singleton()->mesh_get_surface(p_mesh->get_rid(), i);
		if (data.primitive != RSE::PRIMITIVE_TRIANGLES || data.vertex_count == 0 || (data.format & RSE::ARRAY_FLAG_USE_2D_VERTICES)) {
			continue;
		}
		Surface s;
		s.vertex_count = data.vertex_count;
		s.compressed = data.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES;
		if (s.compressed) {
			s.decompress = Transform3D(Basis::from_scale(data.aabb.size), data.aabb.position);
		}
		Target t;
		t.bytes = data.vertex_data;
		if (uint64_t(t.bytes.size()) < uint64_t(s.vertex_count) * (s.compressed ? 8 : 12)) {
			continue;
		}
		s.vertices = targets.size();
		targets.push_back(t);
		if (data.index_count > 0) {
			t.bytes = data.index_data;
			if (uint64_t(t.bytes.size()) < uint64_t(data.index_count) * (s.vertex_count <= 65536 ? 2 : 4)) {
				targets.resize(s.vertices);
				continue;
			}
			s.index_count = data.index_count;
			s.indices = targets.size();
			targets.push_back(t);
		}
		surfaces.push_back(s);
	}
	ready.set();
}

void SoundMeshReading::read_now(const Ref<MultiMesh> &p_multimesh) {
	const int count = p_multimesh->get_visible_instance_count() < 0 ? p_multimesh->get_instance_count() : p_multimesh->get_visible_instance_count();
	for (int i = 0; i < MIN(count, MOST_PLACES); i++) {
		places.push_back(p_multimesh->get_instance_transform(i));
	}
	unpacked = true;
	ready.set();
}

bool SoundMeshReader::is_available() {
#ifdef RD_ENABLED
	return RD::get_singleton() != nullptr && RendererRD::MeshStorage::get_singleton() != nullptr;
#else
	return false;
#endif
}

uint64_t SoundMeshReader::take_usec() {
	const uint64_t usec = arriving_usec.get();
	arriving_usec.sub(usec);
	return usec;
}

void SoundMeshReader::read(const Ref<SoundMeshReading> &p_reading) {
	MutexLock lock(mutex);
	queue.push_back(p_reading);
}

void SoundMeshReader::clear() {
	MutexLock lock(mutex);
	queue.clear();
}

void SoundMeshReader::step() {
	{
		MutexLock lock(mutex);
		if (queue.is_empty()) {
			return;
		}
	}
	RenderingServer::get_singleton()->call_on_render_thread(callable_mp(this, &SoundMeshReader::_step));
}

void SoundMeshReader::_step() {
	MutexLock lock(mutex);
	uint32_t left = BYTES_A_FRAME;
	uint32_t done = 0;
	while (done < queue.size() && done < uint32_t(READINGS_A_FRAME) && left > 0) {
		if (!queue[done]->_ask(left)) {
			break;
		}
		done++;
	}
	if (done > 0) {
		for (uint32_t i = done; i < queue.size(); i++) {
			queue[i - done] = queue[i];
		}
		queue.resize(queue.size() - done);
	}
}
