/**************************************************************************/
/*  metal_raytracing.h                                                    */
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

#include "core/io/image.h"
#include "core/object/ref_counted.h"
#include "core/variant/typed_array.h"

// Metal ray tracing that RenderingDevice's SPIR-V shaders cannot reach: custom
// intersection functions with intersection and visible function tables,
// intersection function buffers (Metal 4), curves, motion keyframes and blur,
// multi-level instancing, instance counts read by the GPU, structure copies,
// per-primitive data, extended limits, and ray queries in object, mesh and tile
// shaders. Kernels are written in Metal Shading Language and compiled at run
// time; the work runs on the RenderingDevice's Metal device, on a queue of its
// own, and each call waits for the GPU.
class MetalRayTracing : public RefCounted {
	GDCLASS(MetalRayTracing, RefCounted);

public:
	struct Impl; // Metal objects, kept out of this header.

private:
	Impl *impl = nullptr;
	int persistent_threadgroups = 0;
	int persistent_recommended = 0;

	Array _dispatch(const String &p_kernel, const Vector3i &p_threads, const Array &p_bindings, int p_persistent_threads);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	bool supports_metal4() const;
	bool supports_persistent_kernels() const;
	String get_device_name() const;
	String get_error() const;
	double get_last_gpu_time_ms() const;

	bool compile(const String &p_source, const String &p_language_version = String());

	int blas_triangles(const PackedVector3Array &p_vertices, const PackedInt32Array &p_indices, const Dictionary &p_options = Dictionary());
	int blas_boxes(const PackedVector3Array &p_min_max, const Dictionary &p_options = Dictionary());
	int blas_curves(const PackedVector3Array &p_points, const PackedFloat32Array &p_radii, const PackedInt32Array &p_segment_starts, const Dictionary &p_options = Dictionary());
	int tlas(const Array &p_instances, const Dictionary &p_options = Dictionary());
	int copy(int p_handle, bool p_compact = false);
	int get_size(int p_handle) const;
	void release(int p_handle);

	Array dispatch(const String &p_kernel, const Vector3i &p_threads, const Array &p_bindings);
	Array dispatch_persistent(const String &p_kernel, const Array &p_bindings, int p_threads_per_threadgroup = 64);
	int get_persistent_threadgroups() const;
	int get_persistent_recommendation() const;
	Ref<Image> draw_mesh(const String &p_object_function, const String &p_mesh_function, const String &p_fragment_function, const Vector2i &p_size, const Vector3i &p_threadgroups, const Vector3i &p_object_threads, const Vector3i &p_mesh_threads, const Array &p_bindings);
	Array denoise(const Array &p_frames, const Dictionary &p_options = Dictionary());
	// Inside the frame, on the render thread (a CompositorEffect): nothing waits for the GPU.
	int frame_program(const String &p_kernel, const Array &p_bindings);
	void frame_program_free(int p_program);
	bool frame_dispatch(int p_program, const Vector3i &p_threads, const Dictionary &p_buffers, const Array &p_textures);
	bool frame_move(int p_handle, const PackedFloat32Array &p_transforms);
	Ref<Image> draw_tile(const String &p_tile_function, const Vector2i &p_size, const Vector2i &p_tile_size, const Array &p_bindings);

	MetalRayTracing();
	~MetalRayTracing();
};
