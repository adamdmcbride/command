/**************************************************************************/
/*  metal_raytracing.cpp                                                  */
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

#include "metal_raytracing.h"

#include "core/object/class_db.h"

#ifdef METAL_ENABLED
#include "drivers/metal/rendering_device_driver_metal3.h"
#include "drivers/metal/rendering_device_driver_metal4.h"
#include "servers/rendering/rendering_device.h"

#include <Metal/Metal.hpp>
#include <MetalFX/MetalFX.hpp>
#include <objc/message.h>
#include <objc/runtime.h>

GODOT_CLANG_WARNING_PUSH_AND_IGNORE("-Wunguarded-availability-new")

struct MetalRayTracing::Impl {
	NS::SharedPtr<MTL::Device> device;
	NS::SharedPtr<MTL::CommandQueue> queue;
	NS::SharedPtr<MTL::Library> library;
	struct Structure {
		NS::SharedPtr<MTL::AccelerationStructure> as;
		LocalVector<NS::SharedPtr<MTL::Buffer>> keep; // what the structure reads at build time or after
		// A dynamic instance structure (tlas() with "dynamic"): its descriptor, scratch, and FRAME_SLOTS lists of instances.
		NS::SharedPtr<MTL::InstanceAccelerationStructureDescriptor> moving;
		NS::SharedPtr<MTL::Buffer> scratch;
		uint32_t instances = 0;
		uint32_t slot = 0;
	};
	HashMap<int, Structure> structures;
	int next_handle = 1;
	// Frames may be in flight: what the processor writes for one is not written over for FRAME_SLOTS more.
	static constexpr uint32_t FRAME_SLOTS = 32;
	static constexpr uint32_t FRAME_BYTES = 4096; // Of small buffers, a dispatch.
	struct Program;
	HashMap<int, Program *> programs;
	NS::SharedPtr<MTL::ResidencySet> resident; // Everything above, for Metal 4.
	uint64_t structures_version = 0;
	uint64_t resident_version = UINT64_MAX;
	String error;
	double last_gpu_ms = 0.0; // GPU time of the last command buffer run() waited for.

	bool fail(const String &p_error) {
		error = p_error;
		return false;
	}

	NS::SharedPtr<MTL::Buffer> buffer(const void *p_data, size_t p_size) {
		size_t size = MAX(p_size, (size_t)16);
		NS::SharedPtr<MTL::Buffer> b = NS::TransferPtr(device->newBuffer(size, MTL::ResourceStorageModeShared));
		if (b.get()) {
			memset(b->contents(), 0, size);
			if (p_data && p_size) {
				memcpy(b->contents(), p_data, p_size);
			}
		}
		return b;
	}

	// One command buffer, waited for.
	template <typename F>
	bool run(F p_record) {
		MTL::CommandBuffer *cb = queue->commandBuffer();
		if (!p_record(cb)) {
			return false;
		}
		cb->commit();
		cb->waitUntilCompleted();
		last_gpu_ms = (cb->GPUEndTime() - cb->GPUStartTime()) * 1000.0;
		if (cb->status() == MTL::CommandBufferStatusError) {
			NS::Error *e = cb->error();
			return fail(String("GPU error: ") + (e ? e->localizedDescription()->utf8String() : "unknown"));
		}
		return true;
	}

	MTL::AccelerationStructure *get(int p_handle) {
		Structure *s = structures.getptr(p_handle);
		return s ? s->as.get() : nullptr;
	}

	void use_all(MTL::ComputeCommandEncoder *p_enc) {
		for (KeyValue<int, Structure> &kv : structures) {
			p_enc->useResource(kv.value.as.get(), MTL::ResourceUsageRead);
		}
	}

	void use_all(MTL::RenderCommandEncoder *p_enc, MTL::RenderStages p_stages) {
		for (KeyValue<int, Structure> &kv : structures) {
			p_enc->useResource(kv.value.as.get(), MTL::ResourceUsageRead, p_stages);
		}
	}

	// Builds, and on success keeps the structure under a new handle.
	int build(MTL::AccelerationStructureDescriptor *p_desc, LocalVector<NS::SharedPtr<MTL::Buffer>> &p_keep, MTL::Buffer *p_count_buffer = nullptr, const String &p_count_kernel = String()) {
		MTL::AccelerationStructureSizes sizes = device->accelerationStructureSizes(p_desc);
		if (sizes.accelerationStructureSize == 0) {
			fail("Metal gave no size for this acceleration structure (an unsupported descriptor?)");
			return 0;
		}
		NS::SharedPtr<MTL::AccelerationStructure> as = NS::TransferPtr(device->newAccelerationStructure(sizes.accelerationStructureSize));
		NS::SharedPtr<MTL::Buffer> scratch = NS::TransferPtr(device->newBuffer(MAX(sizes.buildScratchBufferSize, (NS::UInteger)16), MTL::ResourceStorageModePrivate));
		if (!as.get() || !scratch.get()) {
			fail("could not allocate the acceleration structure");
			return 0;
		}
		NS::SharedPtr<MTL::ComputePipelineState> count_pso;
		if (!p_count_kernel.is_empty()) {
			count_pso = pipeline(p_count_kernel, nullptr);
			if (!count_pso.get()) {
				return 0;
			}
		}
		bool ok = run([&](MTL::CommandBuffer *cb) {
			if (count_pso.get()) {
				// The instance count is written by the GPU, in the same command buffer as the build.
				MTL::ComputeCommandEncoder *enc = cb->computeCommandEncoder();
				enc->setComputePipelineState(count_pso.get());
				enc->setBuffer(p_count_buffer, 0, 0);
				enc->dispatchThreads(MTL::Size(1, 1, 1), MTL::Size(1, 1, 1));
				enc->endEncoding();
			}
			MTL::AccelerationStructureCommandEncoder *enc = cb->accelerationStructureCommandEncoder();
			for (KeyValue<int, Structure> &kv : structures) {
				enc->useResource(kv.value.as.get(), MTL::ResourceUsageRead);
			}
			enc->buildAccelerationStructure(as.get(), p_desc, scratch.get(), 0);
			enc->endEncoding();
			return true;
		});
		if (!ok) {
			return 0;
		}
		int handle = next_handle++;
		Structure &s = structures[handle];
		s.as = as;
		s.keep = p_keep;
		s.scratch = scratch;
		structures_version++;
		return handle;
	}

	NS::SharedPtr<MTL::Function> function(const String &p_name) {
		if (!library.get()) {
			fail("nothing compiled yet");
			return NS::SharedPtr<MTL::Function>();
		}
		NS::SharedPtr<MTL::Function> f = NS::TransferPtr(library->newFunction(NS::String::string(p_name.utf8().get_data(), NS::UTF8StringEncoding)));
		if (!f.get()) {
			fail("no function named " + p_name);
		}
		return f;
	}

	// macOS 27 pipeline properties metal-cpp does not have yet, through the Objective-C runtime.
	static bool responds(const void *p_object, const char *p_selector) {
		return p_object && class_respondsToSelector(object_getClass((id)p_object), sel_registerName(p_selector));
	}

	NS::SharedPtr<MTL::ComputePipelineState> pipeline(const String &p_kernel, const NS::Array *p_linked, bool p_persistent = false) {
		NS::SharedPtr<MTL::Function> fn = function(p_kernel);
		if (!fn.get()) {
			return NS::SharedPtr<MTL::ComputePipelineState>();
		}
		NS::SharedPtr<MTL::ComputePipelineDescriptor> desc = NS::TransferPtr(MTL::ComputePipelineDescriptor::alloc()->init());
		desc->setComputeFunction(fn.get());
		if (p_persistent) {
			if (!responds(desc.get(), "setOptimizeForPersistentKernel:") || !responds(desc.get(), "setForwardProgressUsage:")) {
				fail("persistent kernels need macOS 27");
				return NS::SharedPtr<MTL::ComputePipelineState>();
			}
			((void (*)(id, SEL, BOOL))objc_msgSend)((id)desc.get(), sel_registerName("setOptimizeForPersistentKernel:"), YES);
			((void (*)(id, SEL, long))objc_msgSend)((id)desc.get(), sel_registerName("setForwardProgressUsage:"), 2); // MTLForwardProgressUsageSIMDGroupParallel
		}
		if (p_linked && p_linked->count()) {
			NS::SharedPtr<MTL::LinkedFunctions> lf = NS::TransferPtr(MTL::LinkedFunctions::alloc()->init());
			lf->setFunctions(p_linked);
			desc->setLinkedFunctions(lf.get());
		}
		NS::Error *err = nullptr;
		NS::SharedPtr<MTL::ComputePipelineState> pso = NS::TransferPtr(device->newComputePipelineState(desc.get(), MTL::PipelineOptionNone, nullptr, &err));
		if (!pso.get()) {
			fail(String("pipeline ") + p_kernel + ": " + (err ? err->localizedDescription()->utf8String() : "unknown"));
		}
		return pso;
	}
};

static MTL::PackedFloat4x3 _to_packed(const Transform3D &p_xform) {
	MTL::PackedFloat4x3 m;
	for (int c = 0; c < 3; c++) {
		Vector3 col = p_xform.basis.get_column(c);
		m.columns[c] = MTL::PackedFloat3(col.x, col.y, col.z);
	}
	m.columns[3] = MTL::PackedFloat3(p_xform.origin.x, p_xform.origin.y, p_xform.origin.z);
	return m;
}

static LocalVector<float> _floats(const PackedVector3Array &p_points) {
	LocalVector<float> out;
	out.resize(p_points.size() * 3);
	for (int i = 0; i < p_points.size(); i++) {
		out[i * 3 + 0] = p_points[i].x;
		out[i * 3 + 1] = p_points[i].y;
		out[i * 3 + 2] = p_points[i].z;
	}
	return out;
}

// Options every kind of geometry takes: opaque, function_offset, primitive_data(+_stride).
static void _geometry_common(MetalRayTracing::Impl *p_impl, MTL::AccelerationStructureGeometryDescriptor *p_geo, const Dictionary &p_options, bool p_default_opaque, LocalVector<NS::SharedPtr<MTL::Buffer>> &r_keep) {
	p_geo->setOpaque(p_options.get("opaque", p_default_opaque));
	p_geo->setIntersectionFunctionTableOffset((int)p_options.get("function_offset", 0));
	p_geo->setAllowDuplicateIntersectionFunctionInvocation(p_options.get("allow_duplicate_calls", true));
	PackedByteArray data = p_options.get("primitive_data", PackedByteArray());
	if (!data.is_empty()) {
		int stride = p_options.get("primitive_data_stride", 4);
		NS::SharedPtr<MTL::Buffer> b = p_impl->buffer(data.ptr(), data.size());
		p_geo->setPrimitiveDataBuffer(b.get());
		p_geo->setPrimitiveDataStride(stride);
		p_geo->setPrimitiveDataElementSize(stride);
		r_keep.push_back(b);
	}
}

static NS::SharedPtr<MTL::PrimitiveAccelerationStructureDescriptor> _primitive_desc(MTL::AccelerationStructureGeometryDescriptor *p_geo, const Dictionary &p_options, int p_keyframes) {
	NS::SharedPtr<MTL::PrimitiveAccelerationStructureDescriptor> desc = NS::TransferPtr(MTL::PrimitiveAccelerationStructureDescriptor::alloc()->init());
	const NS::Object *geos[] = { p_geo };
	desc->setGeometryDescriptors(NS::Array::array(geos, 1));
	if (p_keyframes > 1) {
		desc->setMotionKeyframeCount(p_keyframes);
		desc->setMotionStartTime((float)p_options.get("motion_start", 0.0));
		desc->setMotionEndTime((float)p_options.get("motion_end", 1.0));
		desc->setMotionStartBorderMode(MTL::MotionBorderModeClamp);
		desc->setMotionEndBorderMode(MTL::MotionBorderModeClamp);
	}
	NS::UInteger usage = MTL::AccelerationStructureUsageNone;
	if (p_options.get("extended_limits", false)) {
		usage |= MTL::AccelerationStructureUsageExtendedLimits;
	}
	desc->setUsage(usage);
	return desc;
}

static NS::Array *_keyframes(MetalRayTracing::Impl *p_impl, const Array &p_frames, LocalVector<NS::SharedPtr<MTL::Buffer>> &r_keep, size_t p_element, bool p_boxes) {
	LocalVector<NS::Object *> list;
	for (int i = 0; i < p_frames.size(); i++) {
		PackedVector3Array points = p_frames[i];
		NS::SharedPtr<MTL::Buffer> b;
		if (p_boxes) {
			LocalVector<MTL::AxisAlignedBoundingBox> boxes;
			for (int j = 0; j + 1 < points.size(); j += 2) {
				boxes.push_back(MTL::AxisAlignedBoundingBox(MTL::PackedFloat3(points[j].x, points[j].y, points[j].z), MTL::PackedFloat3(points[j + 1].x, points[j + 1].y, points[j + 1].z)));
			}
			b = p_impl->buffer(boxes.ptr(), boxes.size() * sizeof(MTL::AxisAlignedBoundingBox));
		} else {
			LocalVector<float> f = _floats(points);
			b = p_impl->buffer(f.ptr(), f.size() * sizeof(float));
		}
		r_keep.push_back(b);
		MTL::MotionKeyframeData *k = MTL::MotionKeyframeData::data();
		k->setBuffer(b.get());
		k->setOffset(0);
		list.push_back(k);
	}
	return NS::Array::array(list.ptr(), list.size());
}
#endif // METAL_ENABLED

MetalRayTracing::MetalRayTracing() {
#ifdef METAL_ENABLED
	impl = memnew(Impl);
	MTL::Device *dev = nullptr;
	RenderingDevice *rd = RenderingDevice::get_singleton();
	if (rd && rd->get_device_api_name() == "Metal") {
		dev = (MTL::Device *)(uintptr_t)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_LOGICAL_DEVICE);
		if (dev) {
			impl->device = NS::RetainPtr(dev);
		}
	}
	if (!impl->device.get()) {
		// Headless or another driver: the system's Metal device (the same GPU).
		impl->device = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
	}
	if (impl->device.get() && impl->device->supportsRaytracing()) {
		impl->queue = NS::TransferPtr(impl->device->newCommandQueue());
	}
#endif
}

MetalRayTracing::~MetalRayTracing() {
#ifdef METAL_ENABLED
	while (!impl->programs.is_empty()) {
		frame_program_free(impl->programs.begin()->key);
	}
	memdelete(impl);
#endif
}

bool MetalRayTracing::is_available() const {
#ifdef METAL_ENABLED
	return impl->queue.get() != nullptr;
#else
	return false;
#endif
}

bool MetalRayTracing::supports_metal4() const {
#ifdef METAL_ENABLED
	if (__builtin_available(macOS 26.0, *)) {
		return impl->device.get() && impl->device->supportsFamily(MTL::GPUFamilyMetal4);
	}
#endif
	return false;
}

String MetalRayTracing::get_device_name() const {
#ifdef METAL_ENABLED
	if (impl->device.get()) {
		return String(impl->device->name()->utf8String());
	}
#endif
	return String();
}

double MetalRayTracing::get_last_gpu_time_ms() const {
#ifdef METAL_ENABLED
	return impl->last_gpu_ms;
#else
	return 0.0;
#endif
}

String MetalRayTracing::get_error() const {
#ifdef METAL_ENABLED
	return impl->error;
#else
	return "Metal is not built in";
#endif
}

bool MetalRayTracing::compile(const String &p_source, const String &p_language_version) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V_MSG(!is_available(), false, "Metal ray tracing is not available on this device.");
	NS::SharedPtr<MTL::CompileOptions> options = NS::TransferPtr(MTL::CompileOptions::alloc()->init());
	MTL::LanguageVersion version = MTL::LanguageVersion3_1;
	if (p_language_version == "3.2") {
		version = MTL::LanguageVersion3_2;
	} else if (p_language_version == "4.0") {
		version = MTL::LanguageVersion4_0;
	} else if (p_language_version == "4.1") {
		version = (MTL::LanguageVersion)(MTL::LanguageVersion4_0 + 1);
	} else if (!p_language_version.is_empty() && p_language_version != "3.1") {
		return impl->fail("unknown MSL version " + p_language_version);
	}
	options->setLanguageVersion(version);
	NS::Error *err = nullptr;
	NS::SharedPtr<MTL::Library> lib = NS::TransferPtr(impl->device->newLibrary(NS::String::string(p_source.utf8().get_data(), NS::UTF8StringEncoding), options.get(), &err));
	if (!lib.get()) {
		return impl->fail(String("compile: ") + (err ? err->localizedDescription()->utf8String() : "unknown"));
	}
	impl->library = lib;
	impl->error = String();
	return true;
#else
	return false;
#endif
}

int MetalRayTracing::blas_triangles(const PackedVector3Array &p_vertices, const PackedInt32Array &p_indices, const Dictionary &p_options) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	ERR_FAIL_COND_V_MSG(p_indices.size() % 3 != 0, 0, "Indices must come in threes.");
	LocalVector<NS::SharedPtr<MTL::Buffer>> keep;
	NS::SharedPtr<MTL::Buffer> ib = impl->buffer(p_indices.ptr(), p_indices.size() * sizeof(int32_t));
	keep.push_back(ib);
	Array frames = p_options.get("keyframes", Array());
	MTL::AccelerationStructureGeometryDescriptor *geo = nullptr;
	if (frames.size() > 1) {
		MTL::AccelerationStructureMotionTriangleGeometryDescriptor *m = MTL::AccelerationStructureMotionTriangleGeometryDescriptor::descriptor();
		m->setVertexBuffers(_keyframes(impl, frames, keep, 12, false));
		m->setVertexFormat(MTL::AttributeFormatFloat3);
		m->setVertexStride(12);
		m->setIndexBuffer(ib.get());
		m->setIndexType(MTL::IndexTypeUInt32);
		m->setTriangleCount(p_indices.size() / 3);
		geo = m;
	} else {
		LocalVector<float> f = _floats(p_vertices);
		NS::SharedPtr<MTL::Buffer> vb = impl->buffer(f.ptr(), f.size() * sizeof(float));
		keep.push_back(vb);
		MTL::AccelerationStructureTriangleGeometryDescriptor *t = MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
		t->setVertexBuffer(vb.get());
		t->setVertexFormat(MTL::AttributeFormatFloat3);
		t->setVertexStride(12);
		t->setIndexBuffer(ib.get());
		t->setIndexType(MTL::IndexTypeUInt32);
		t->setTriangleCount(p_indices.size() / 3);
		geo = t;
	}
	_geometry_common(impl, geo, p_options, true, keep);
	NS::SharedPtr<MTL::PrimitiveAccelerationStructureDescriptor> desc = _primitive_desc(geo, p_options, frames.size());
	return impl->build(desc.get(), keep);
#else
	return 0;
#endif
}

int MetalRayTracing::blas_boxes(const PackedVector3Array &p_min_max, const Dictionary &p_options) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	LocalVector<NS::SharedPtr<MTL::Buffer>> keep;
	Array frames = p_options.get("keyframes", Array());
	MTL::AccelerationStructureGeometryDescriptor *geo = nullptr;
	if (frames.size() > 1) {
		MTL::AccelerationStructureMotionBoundingBoxGeometryDescriptor *m = MTL::AccelerationStructureMotionBoundingBoxGeometryDescriptor::descriptor();
		m->setBoundingBoxBuffers(_keyframes(impl, frames, keep, sizeof(MTL::AxisAlignedBoundingBox), true));
		m->setBoundingBoxCount(PackedVector3Array(frames[0]).size() / 2);
		m->setBoundingBoxStride(sizeof(MTL::AxisAlignedBoundingBox));
		geo = m;
	} else {
		LocalVector<MTL::AxisAlignedBoundingBox> boxes;
		for (int j = 0; j + 1 < p_min_max.size(); j += 2) {
			boxes.push_back(MTL::AxisAlignedBoundingBox(MTL::PackedFloat3(p_min_max[j].x, p_min_max[j].y, p_min_max[j].z), MTL::PackedFloat3(p_min_max[j + 1].x, p_min_max[j + 1].y, p_min_max[j + 1].z)));
		}
		NS::SharedPtr<MTL::Buffer> b = impl->buffer(boxes.ptr(), boxes.size() * sizeof(MTL::AxisAlignedBoundingBox));
		keep.push_back(b);
		MTL::AccelerationStructureBoundingBoxGeometryDescriptor *g = MTL::AccelerationStructureBoundingBoxGeometryDescriptor::descriptor();
		g->setBoundingBoxBuffer(b.get());
		g->setBoundingBoxCount(boxes.size());
		g->setBoundingBoxStride(sizeof(MTL::AxisAlignedBoundingBox));
		geo = g;
	}
	_geometry_common(impl, geo, p_options, false, keep);
	NS::SharedPtr<MTL::PrimitiveAccelerationStructureDescriptor> desc = _primitive_desc(geo, p_options, frames.size());
	return impl->build(desc.get(), keep);
#else
	return 0;
#endif
}

int MetalRayTracing::blas_curves(const PackedVector3Array &p_points, const PackedFloat32Array &p_radii, const PackedInt32Array &p_segment_starts, const Dictionary &p_options) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	ERR_FAIL_COND_V_MSG(p_radii.size() != p_points.size(), 0, "One radius per control point.");
	LocalVector<NS::SharedPtr<MTL::Buffer>> keep;
	LocalVector<float> f = _floats(p_points);
	NS::SharedPtr<MTL::Buffer> pb = impl->buffer(f.ptr(), f.size() * sizeof(float));
	NS::SharedPtr<MTL::Buffer> rb = impl->buffer(p_radii.ptr(), p_radii.size() * sizeof(float));
	NS::SharedPtr<MTL::Buffer> ib = impl->buffer(p_segment_starts.ptr(), p_segment_starts.size() * sizeof(int32_t));
	keep.push_back(pb);
	keep.push_back(rb);
	keep.push_back(ib);
	MTL::AccelerationStructureCurveGeometryDescriptor *g = MTL::AccelerationStructureCurveGeometryDescriptor::descriptor();
	g->setControlPointBuffer(pb.get());
	g->setControlPointCount(p_points.size());
	g->setControlPointFormat(MTL::AttributeFormatFloat3);
	g->setControlPointStride(12);
	g->setRadiusBuffer(rb.get());
	g->setRadiusFormat(MTL::AttributeFormatFloat);
	g->setRadiusStride(4);
	g->setIndexBuffer(ib.get());
	g->setIndexType(MTL::IndexTypeUInt32);
	g->setSegmentCount(p_segment_starts.size());
	g->setSegmentControlPointCount((int)p_options.get("points_per_segment", 4));
	String basis = p_options.get("basis", "catmull_rom");
	g->setCurveBasis(basis == "bspline" ? MTL::CurveBasisBSpline : basis == "linear" ? MTL::CurveBasisLinear : basis == "bezier" ? MTL::CurveBasisBezier : MTL::CurveBasisCatmullRom);
	g->setCurveType(String(p_options.get("type", "round")) == "flat" ? MTL::CurveTypeFlat : MTL::CurveTypeRound);
	String caps = p_options.get("end_caps", "none");
	g->setCurveEndCaps(caps == "disk" ? MTL::CurveEndCapsDisk : caps == "sphere" ? MTL::CurveEndCapsSphere : MTL::CurveEndCapsNone);
	_geometry_common(impl, g, p_options, true, keep);
	NS::SharedPtr<MTL::PrimitiveAccelerationStructureDescriptor> desc = _primitive_desc(g, p_options, 1);
	return impl->build(desc.get(), keep);
#else
	return 0;
#endif
}

int MetalRayTracing::tlas(const Array &p_instances, const Dictionary &p_options) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	bool motion = false;
	for (int i = 0; i < p_instances.size(); i++) {
		Dictionary d = p_instances[i];
		if (d.has("motion")) {
			motion = true;
		}
	}
	LocalVector<NS::SharedPtr<MTL::Buffer>> keep;
	auto options_of = [](const Dictionary &d) {
		uint32_t o = MTL::AccelerationStructureInstanceOptionNone;
		if (d.get("opaque", false)) {
			o |= MTL::AccelerationStructureInstanceOptionOpaque;
		}
		if (d.get("non_opaque", false)) {
			o |= MTL::AccelerationStructureInstanceOptionNonOpaque;
		}
		if (d.get("disable_culling", false)) {
			o |= MTL::AccelerationStructureInstanceOptionDisableTriangleCulling;
		}
		if (d.get("flip", false)) {
			o |= MTL::AccelerationStructureInstanceOptionTriangleFrontFacingWindingCounterClockwise;
		}
		return (MTL::AccelerationStructureInstanceOptions)o;
	};
	NS::SharedPtr<MTL::IndirectInstanceAccelerationStructureDescriptor> desc = NS::TransferPtr(MTL::IndirectInstanceAccelerationStructureDescriptor::alloc()->init());
	const uint32_t count = p_instances.size();
	if (p_options.get("dynamic", false)) {
		ERR_FAIL_COND_V_MSG(motion || count == 0, 0, "A dynamic instance structure has one or more instances, and no motion in them.");
		const size_t list_bytes = count * sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor);
		NS::SharedPtr<MTL::Buffer> b = impl->buffer(nullptr, list_bytes * Impl::FRAME_SLOTS);
		MTL::IndirectAccelerationStructureInstanceDescriptor *list = (MTL::IndirectAccelerationStructureInstanceDescriptor *)b->contents();
		for (uint32_t i = 0; i < count; i++) {
			Dictionary d = p_instances[i];
			MTL::AccelerationStructure *as = impl->get(d.get("as", 0));
			ERR_FAIL_NULL_V_MSG(as, 0, vformat("Instance %d names no structure.", i));
			MTL::IndirectAccelerationStructureInstanceDescriptor &e = list[i];
			e.transformationMatrix = _to_packed(d.get("transform", Transform3D()));
			e.options = options_of(d);
			e.mask = (uint32_t)(int)d.get("mask", 0xff);
			e.intersectionFunctionTableOffset = (int)d.get("function_offset", 0);
			e.userID = (int)d.get("user_id", 0);
			e.accelerationStructureID = as->gpuResourceID();
		}
		for (uint32_t k = 1; k < Impl::FRAME_SLOTS; k++) {
			memcpy(list + k * count, list, list_bytes);
		}
		NS::SharedPtr<MTL::InstanceAccelerationStructureDescriptor> plain = NS::TransferPtr(MTL::InstanceAccelerationStructureDescriptor::alloc()->init());
		plain->setInstanceDescriptorBuffer(b.get());
		plain->setInstanceDescriptorStride(sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor));
		plain->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeIndirect);
		plain->setInstanceCount(count);
		plain->setUsage(MTL::AccelerationStructureUsagePreferFastBuild);
		keep.push_back(b);
		const int handle = impl->build(plain.get(), keep);
		if (handle) {
			Impl::Structure &s = impl->structures[handle];
			s.moving = plain;
			s.instances = count;
		}
		return handle;
	}
	if (!motion) {
		LocalVector<MTL::IndirectAccelerationStructureInstanceDescriptor> list;
		list.resize(count);
		for (uint32_t i = 0; i < count; i++) {
			Dictionary d = p_instances[i];
			MTL::AccelerationStructure *as = impl->get(d.get("as", 0));
			ERR_FAIL_NULL_V_MSG(as, 0, vformat("Instance %d names no structure.", i));
			MTL::IndirectAccelerationStructureInstanceDescriptor &e = list[i];
			e.transformationMatrix = _to_packed(d.get("transform", Transform3D()));
			e.options = options_of(d);
			e.mask = (uint32_t)(int)d.get("mask", 0xff);
			e.intersectionFunctionTableOffset = (int)d.get("function_offset", 0);
			e.userID = (int)d.get("user_id", 0);
			e.accelerationStructureID = as->gpuResourceID();
		}
		NS::SharedPtr<MTL::Buffer> b = impl->buffer(list.ptr(), list.size() * sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor));
		keep.push_back(b);
		desc->setInstanceDescriptorBuffer(b.get());
		desc->setInstanceDescriptorStride(sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor));
		desc->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeIndirect);
	} else {
		LocalVector<MTL::IndirectAccelerationStructureMotionInstanceDescriptor> list;
		LocalVector<MTL::PackedFloat4x3> transforms;
		list.resize(count);
		for (uint32_t i = 0; i < count; i++) {
			Dictionary d = p_instances[i];
			MTL::AccelerationStructure *as = impl->get(d.get("as", 0));
			ERR_FAIL_NULL_V_MSG(as, 0, vformat("Instance %d names no structure.", i));
			Array frames = d.get("motion", Array());
			if (frames.is_empty()) {
				frames.push_back(d.get("transform", Transform3D()));
			}
			MTL::IndirectAccelerationStructureMotionInstanceDescriptor &e = list[i];
			e.options = options_of(d);
			e.mask = (uint32_t)(int)d.get("mask", 0xff);
			e.intersectionFunctionTableOffset = (int)d.get("function_offset", 0);
			e.userID = (int)d.get("user_id", 0);
			e.accelerationStructureID = as->gpuResourceID();
			e.motionTransformsStartIndex = transforms.size();
			e.motionTransformsCount = frames.size();
			e.motionStartBorderMode = MTL::MotionBorderModeClamp;
			e.motionEndBorderMode = MTL::MotionBorderModeClamp;
			e.motionStartTime = (float)d.get("motion_start", 0.0);
			e.motionEndTime = (float)d.get("motion_end", 1.0);
			for (int k = 0; k < frames.size(); k++) {
				transforms.push_back(_to_packed(frames[k]));
			}
		}
		NS::SharedPtr<MTL::Buffer> b = impl->buffer(list.ptr(), list.size() * sizeof(MTL::IndirectAccelerationStructureMotionInstanceDescriptor));
		NS::SharedPtr<MTL::Buffer> t = impl->buffer(transforms.ptr(), transforms.size() * sizeof(MTL::PackedFloat4x3));
		uint32_t tcount = transforms.size();
		NS::SharedPtr<MTL::Buffer> tc = impl->buffer(&tcount, sizeof(tcount));
		keep.push_back(b);
		keep.push_back(t);
		keep.push_back(tc);
		desc->setInstanceDescriptorBuffer(b.get());
		desc->setInstanceDescriptorStride(sizeof(MTL::IndirectAccelerationStructureMotionInstanceDescriptor));
		desc->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeIndirectMotion);
		desc->setMotionTransformBuffer(t.get());
		desc->setMotionTransformStride(sizeof(MTL::PackedFloat4x3));
		desc->setMotionTransformType(MTL::TransformTypePackedFloat4x3);
		desc->setMotionTransformCountBuffer(tc.get());
		desc->setMaxMotionTransformCount(tcount);
	}
	uint32_t written = count;
	NS::SharedPtr<MTL::Buffer> cb = impl->buffer(&written, sizeof(written));
	keep.push_back(cb);
	desc->setInstanceCountBuffer(cb.get());
	desc->setMaxInstanceCount(count);
	NS::UInteger usage = MTL::AccelerationStructureUsageNone;
	if (p_options.get("extended_limits", false)) {
		usage |= MTL::AccelerationStructureUsageExtendedLimits;
	}
	desc->setUsage(usage);
	return impl->build(desc.get(), keep, cb.get(), p_options.get("count_kernel", String()));
#else
	return 0;
#endif
}

int MetalRayTracing::copy(int p_handle, bool p_compact) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	MTL::AccelerationStructure *src = impl->get(p_handle);
	ERR_FAIL_NULL_V(src, 0);
	NS::UInteger size = src->size();
	if (p_compact) {
		NS::SharedPtr<MTL::Buffer> sb = impl->buffer(nullptr, sizeof(uint32_t));
		if (!impl->run([&](MTL::CommandBuffer *cb) {
				MTL::AccelerationStructureCommandEncoder *enc = cb->accelerationStructureCommandEncoder();
				enc->writeCompactedAccelerationStructureSize(src, sb.get(), 0);
				enc->endEncoding();
				return true;
			})) {
			return 0;
		}
		size = *(uint32_t *)sb->contents();
	}
	NS::SharedPtr<MTL::AccelerationStructure> dst = NS::TransferPtr(impl->device->newAccelerationStructure(size));
	ERR_FAIL_NULL_V(dst.get(), 0);
	if (!impl->run([&](MTL::CommandBuffer *cb) {
			MTL::AccelerationStructureCommandEncoder *enc = cb->accelerationStructureCommandEncoder();
			for (KeyValue<int, Impl::Structure> &kv : impl->structures) {
				enc->useResource(kv.value.as.get(), MTL::ResourceUsageRead);
			}
			if (p_compact) {
				enc->copyAndCompactAccelerationStructure(src, dst.get());
			} else {
				enc->copyAccelerationStructure(src, dst.get());
			}
			enc->endEncoding();
			return true;
		})) {
		return 0;
	}
	int handle = impl->next_handle++;
	Impl::Structure &s = impl->structures[handle];
	s.as = dst;
	s.keep = impl->structures[p_handle].keep; // a copied instance structure still names the same children
	return handle;
#else
	return 0;
#endif
}

int MetalRayTracing::get_size(int p_handle) const {
#ifdef METAL_ENABLED
	MTL::AccelerationStructure *as = impl->get(p_handle);
	return as ? (int)as->size() : 0;
#else
	return 0;
#endif
}

void MetalRayTracing::release(int p_handle) {
#ifdef METAL_ENABLED
	impl->structures_version++;
	impl->structures.erase(p_handle);
#endif
}

#ifdef METAL_ENABLED
// What dispatch(), draw_mesh() and draw_tile() bind at each index.
struct _Bound {
	NS::SharedPtr<MTL::Buffer> buffer; // read back after the work
	MTL::AccelerationStructure *as = nullptr;
	NS::SharedPtr<MTL::IntersectionFunctionTable> ift;
	NS::SharedPtr<MTL::VisibleFunctionTable> vft;
	LocalVector<NS::SharedPtr<MTL::Buffer>> extra; // also used by the GPU
	bool read_back = false;
};

static void _collect_functions(MetalRayTracing::Impl *p_impl, const Array &p_bindings, LocalVector<NS::SharedPtr<MTL::Function>> &r_functions, HashMap<String, int> &r_index) {
	for (int i = 0; i < p_bindings.size(); i++) {
		if (p_bindings[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary d = p_bindings[i];
		for (const char *key : { "ift", "vft", "ifb" }) {
			PackedStringArray names = d.get(key, PackedStringArray());
			for (const String &n : names) {
				if (!r_index.has(n)) {
					NS::SharedPtr<MTL::Function> f = p_impl->function(n);
					if (f.get()) {
						r_index[n] = r_functions.size();
						r_functions.push_back(f);
					}
				}
			}
		}
	}
}

// Buffers and structures for any stage; function tables only with a compute pipeline.
static bool _prepare(MetalRayTracing::Impl *p_impl, const Array &p_bindings, MTL::ComputePipelineState *p_pso, bool p_structures_as_ids, LocalVector<_Bound> &r_bound) {
	r_bound.resize(p_bindings.size());
	for (int i = 0; i < p_bindings.size(); i++) {
		const Variant &v = p_bindings[i];
		_Bound &b = r_bound[i];
		if (v.get_type() == Variant::INT) {
			b.as = p_impl->get(v);
			if (!b.as) {
				return p_impl->fail(vformat("binding %d: no structure %d", i, (int)v));
			}
			if (p_structures_as_ids) {
				MTL::ResourceID id = b.as->gpuResourceID();
				b.buffer = p_impl->buffer(&id, sizeof(id));
				b.as = nullptr;
			}
		} else if (v.get_type() == Variant::PACKED_BYTE_ARRAY) {
			PackedByteArray data = v;
			b.buffer = p_impl->buffer(data.ptr(), data.size());
			b.read_back = true;
		} else if (v.get_type() == Variant::DICTIONARY) {
			Dictionary d = v;
			if (d.has("out")) {
				b.buffer = p_impl->buffer(nullptr, (int)d["out"]);
				b.read_back = true;
			} else if (d.has("structures")) {
				Array handles = d["structures"];
				LocalVector<MTL::ResourceID> ids;
				for (int k = 0; k < handles.size(); k++) {
					MTL::AccelerationStructure *as = p_impl->get(handles[k]);
					if (!as) {
						return p_impl->fail(vformat("binding %d: no structure %d", i, (int)handles[k]));
					}
					ids.push_back(as->gpuResourceID());
				}
				b.buffer = p_impl->buffer(ids.ptr(), ids.size() * sizeof(MTL::ResourceID));
			} else if (d.has("ift") || d.has("vft") || d.has("ifb")) {
				if (!p_pso) {
					return p_impl->fail("function tables need a compute kernel");
				}
				if (d.has("ift")) {
					PackedStringArray names = d["ift"];
					NS::SharedPtr<MTL::IntersectionFunctionTableDescriptor> td = NS::TransferPtr(MTL::IntersectionFunctionTableDescriptor::alloc()->init());
					td->setFunctionCount(names.size());
					b.ift = NS::TransferPtr(p_pso->newIntersectionFunctionTable(td.get()));
					for (int k = 0; k < names.size(); k++) {
						NS::SharedPtr<MTL::Function> f = p_impl->function(names[k]);
						MTL::FunctionHandle *h = f.get() ? p_pso->functionHandle(f.get()) : nullptr;
						if (!h) {
							return p_impl->fail("no handle for intersection function " + names[k]);
						}
						b.ift->setFunction(h, k);
					}
					// Buffers the intersection functions read, at their own [[buffer(n)]].
					Array table_buffers = d.get("buffers", Array());
					for (int k = 0; k < table_buffers.size(); k++) {
						PackedByteArray data = table_buffers[k];
						NS::SharedPtr<MTL::Buffer> tb = p_impl->buffer(data.ptr(), data.size());
						b.ift->setBuffer(tb.get(), 0, k);
						b.extra.push_back(tb);
					}
				} else if (d.has("vft")) {
					PackedStringArray names = d["vft"];
					NS::SharedPtr<MTL::VisibleFunctionTableDescriptor> td = NS::TransferPtr(MTL::VisibleFunctionTableDescriptor::alloc()->init());
					td->setFunctionCount(names.size());
					b.vft = NS::TransferPtr(p_pso->newVisibleFunctionTable(td.get()));
					for (int k = 0; k < names.size(); k++) {
						NS::SharedPtr<MTL::Function> f = p_impl->function(names[k]);
						MTL::FunctionHandle *h = f.get() ? p_pso->functionHandle(f.get()) : nullptr;
						if (!h) {
							return p_impl->fail("no handle for visible function " + names[k]);
						}
						b.vft->setFunction(h, k);
					}
				} else {
					// Intersection function buffer (Metal 4): one record a stride apart, each starting
					// with the function's handle; the kernel gets its address, size and stride.
					PackedStringArray names = d["ifb"];
					int stride = d.get("stride", 16);
					LocalVector<uint8_t> records;
					records.resize(names.size() * stride);
					memset(records.ptr(), 0, records.size());
					for (int k = 0; k < names.size(); k++) {
						NS::SharedPtr<MTL::Function> f = p_impl->function(names[k]);
						MTL::FunctionHandle *h = f.get() ? p_pso->functionHandle(f.get()) : nullptr;
						if (!h) {
							return p_impl->fail("no handle for intersection function " + names[k]);
						}
						MTL::ResourceID id = h->gpuResourceID();
						memcpy(records.ptr() + k * stride, &id, sizeof(id));
					}
					NS::SharedPtr<MTL::Buffer> rb = p_impl->buffer(records.ptr(), records.size());
					b.extra.push_back(rb);
					MTL::IntersectionFunctionBufferArguments args = { rb->gpuAddress(), (uint64_t)records.size(), (uint64_t)stride };
					b.buffer = p_impl->buffer(&args, sizeof(args));
				}
			} else if (d.has("bytes")) {
				PackedByteArray data = d["bytes"];
				b.buffer = p_impl->buffer(data.ptr(), data.size());
			} else {
				return p_impl->fail(vformat("binding %d: unknown kind", i));
			}
		} else if (v.get_type() != Variant::NIL) {
			return p_impl->fail(vformat("binding %d: unknown kind", i));
		}
	}
	return true;
}

static Array _read_back(const LocalVector<_Bound> &p_bound) {
	Array out;
	for (const _Bound &b : p_bound) {
		if (b.read_back && b.buffer.get()) {
			PackedByteArray data;
			data.resize(b.buffer->length());
			memcpy(data.ptrw(), b.buffer->contents(), data.size());
			out.push_back(data);
		} else {
			out.push_back(Variant());
		}
	}
	return out;
}

static Ref<Image> _image_of(MTL::Texture *p_texture, const Vector2i &p_size) {
	PackedByteArray data;
	data.resize(p_size.x * p_size.y * 4);
	p_texture->getBytes(data.ptrw(), p_size.x * 4, MTL::Region(0, 0, p_size.x, p_size.y), 0);
	return Image::create_from_data(p_size.x, p_size.y, false, Image::FORMAT_RGBA8, data);
}

static NS::SharedPtr<MTL::Texture> _target(MetalRayTracing::Impl *p_impl, const Vector2i &p_size) {
	NS::SharedPtr<MTL::TextureDescriptor> td = NS::TransferPtr(MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatRGBA8Unorm, p_size.x, p_size.y, false)->retain());
	td->setUsage(MTL::TextureUsageRenderTarget | MTL::TextureUsageShaderRead);
	td->setStorageMode(MTL::StorageModeShared);
	return NS::TransferPtr(p_impl->device->newTexture(td.get()));
}

static MTL::RenderPassDescriptor *_pass(MTL::Texture *p_target) {
	MTL::RenderPassDescriptor *pass = MTL::RenderPassDescriptor::renderPassDescriptor();
	MTL::RenderPassColorAttachmentDescriptor *ca = pass->colorAttachments()->object(0);
	ca->setTexture(p_target);
	ca->setLoadAction(MTL::LoadActionClear);
	ca->setClearColor(MTL::ClearColor(0, 0, 0, 1));
	ca->setStoreAction(MTL::StoreActionStore);
	return pass;
}
#endif

// --- MetalFX temporal denoised scaler (macOS 26) with every input and option, on frames given as Images.

#ifdef METAL_ENABLED
static MTL::PixelFormat _mfx_format(Image::Format p_format, bool p_depth) {
	switch (p_format) {
		case Image::FORMAT_RGBAH:
			return MTL::PixelFormatRGBA16Float;
		case Image::FORMAT_RGBAF:
			return MTL::PixelFormatRGBA32Float;
		case Image::FORMAT_RGH:
			return MTL::PixelFormatRG16Float;
		case Image::FORMAT_RGF:
			return MTL::PixelFormatRG32Float;
		case Image::FORMAT_RH:
			return MTL::PixelFormatR16Float;
		case Image::FORMAT_RF:
			return p_depth ? MTL::PixelFormatDepth32Float : MTL::PixelFormatR32Float;
		case Image::FORMAT_R8:
			return MTL::PixelFormatR8Unorm;
		default:
			return MTL::PixelFormatInvalid;
	}
}
#endif

Array MetalRayTracing::denoise(const Array &p_frames, const Dictionary &p_options) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), Array());
	ERR_FAIL_COND_V(p_frames.is_empty(), Array());
	if (__builtin_available(macOS 26.0, iOS 26.0, *)) {
	} else {
		impl->fail("the MetalFX denoiser needs macOS 26");
		return Array();
	}
	if (!MTLFX::TemporalDenoisedScalerDescriptor::supportsDevice(impl->device.get())) {
		impl->fail("the MetalFX denoiser does not support this device");
		return Array();
	}
	static const char *required[] = { "color", "depth", "motion", "normal", "roughness", "diffuse_albedo", "specular_albedo" };
	static const char *optional[] = { "reactive", "specular_hit_distance", "strength" };
	Dictionary first = p_frames[0];
	Ref<Image> color0 = first.get("color", Ref<Image>());
	ERR_FAIL_COND_V_MSG(color0.is_null(), Array(), "Each frame needs a color Image.");
	const Vector2i size = color0->get_size();
	HashMap<String, MTL::PixelFormat> formats;
	for (const char *key : required) {
		Ref<Image> img = first.get(key, Ref<Image>());
		ERR_FAIL_COND_V_MSG(img.is_null() || img->get_size() != size, Array(), vformat("Frame 0 needs a %s Image of %s.", key, size));
		formats[key] = _mfx_format(img->get_format(), String(key) == "depth");
		ERR_FAIL_COND_V_MSG(formats[key] == MTL::PixelFormatInvalid, Array(), vformat("Unsupported %s format.", key));
	}
	for (const char *key : optional) {
		Ref<Image> img = first.get(key, Ref<Image>());
		if (img.is_valid()) {
			ERR_FAIL_COND_V(img->get_size() != size, Array());
			formats[key] = _mfx_format(img->get_format(), false);
			ERR_FAIL_COND_V_MSG(formats[key] == MTL::PixelFormatInvalid, Array(), vformat("Unsupported %s format.", key));
		}
	}

	NS::AutoreleasePool *pool = NS::AutoreleasePool::alloc()->init();
	NS::SharedPtr<MTLFX::TemporalDenoisedScalerDescriptor> desc = NS::TransferPtr(MTLFX::TemporalDenoisedScalerDescriptor::alloc()->init());
	desc->setInputWidth(size.x);
	desc->setInputHeight(size.y);
	desc->setOutputWidth(size.x);
	desc->setOutputHeight(size.y);
	desc->setColorTextureFormat(formats["color"]);
	desc->setDepthTextureFormat(formats["depth"]);
	desc->setMotionTextureFormat(formats["motion"]);
	desc->setNormalTextureFormat(formats["normal"]);
	desc->setRoughnessTextureFormat(formats["roughness"]);
	desc->setDiffuseAlbedoTextureFormat(formats["diffuse_albedo"]);
	desc->setSpecularAlbedoTextureFormat(formats["specular_albedo"]);
	desc->setOutputTextureFormat(MTL::PixelFormatRGBA16Float);
	desc->setAutoExposureEnabled(p_options.get("auto_exposure", false));
	if (formats.has("reactive")) {
		desc->setReactiveMaskTextureEnabled(true);
		desc->setReactiveMaskTextureFormat(formats["reactive"]);
	}
	if (formats.has("specular_hit_distance")) {
		desc->setSpecularHitDistanceTextureEnabled(true);
		desc->setSpecularHitDistanceTextureFormat(formats["specular_hit_distance"]);
	}
	if (formats.has("strength")) {
		desc->setDenoiseStrengthMaskTextureEnabled(true);
		desc->setDenoiseStrengthMaskTextureFormat(formats["strength"]);
	}
	desc->setRequiresSynchronousInitialization(true);
	NS::SharedPtr<MTLFX::TemporalDenoisedScaler> scaler = NS::TransferPtr(desc->newTemporalDenoisedScaler(impl->device.get()));
	Array result;
	if (!scaler.get()) {
		impl->fail("MetalFX made no denoiser for these formats");
		pool->release();
		return result;
	}
	scaler->setDepthReversed(p_options.get("depth_reversed", true));
	Vector2 mv_scale = p_options.get("motion_scale", Vector2(1, 1));
	scaler->setMotionVectorScaleX(mv_scale.x);
	scaler->setMotionVectorScaleY(mv_scale.y);
	Projection w2v = p_options.get("world_to_view", Projection());
	Projection v2c = p_options.get("view_to_clip", Projection());
	auto matrix = [](const Projection &p) {
		simd::float4x4 m;
		for (int col = 0; col < 4; col++) {
			m.columns[col] = simd_make_float4(p.columns[col].x, p.columns[col].y, p.columns[col].z, p.columns[col].w);
		}
		return m;
	};
	scaler->setWorldToViewMatrix(matrix(w2v));
	scaler->setViewToClipMatrix(matrix(v2c));

	HashMap<String, NS::SharedPtr<MTL::Texture>> textures;
	for (const KeyValue<String, MTL::PixelFormat> &kv : formats) {
		NS::SharedPtr<MTL::TextureDescriptor> td = NS::TransferPtr(MTL::TextureDescriptor::texture2DDescriptor(kv.value, size.x, size.y, false)->retain());
		td->setUsage(MTL::TextureUsageShaderRead);
		td->setStorageMode(MTL::StorageModePrivate);
		textures[kv.key] = NS::TransferPtr(impl->device->newTexture(td.get()));
	}
	NS::SharedPtr<MTL::TextureDescriptor> od = NS::TransferPtr(MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatRGBA16Float, size.x, size.y, false)->retain());
	od->setUsage(scaler->outputTextureUsage());
	od->setStorageMode(MTL::StorageModePrivate);
	NS::SharedPtr<MTL::Texture> output = NS::TransferPtr(impl->device->newTexture(od.get()));
	NS::SharedPtr<MTL::Buffer> readback = impl->buffer(nullptr, size.x * size.y * 8);

	for (int f = 0; f < p_frames.size(); f++) {
		Dictionary frame = p_frames[f];
		LocalVector<NS::SharedPtr<MTL::Buffer>> staging;
		LocalVector<String> keys;
		LocalVector<NS::UInteger> rows;
		bool ok = true;
		for (const KeyValue<String, MTL::PixelFormat> &kv : formats) {
			Ref<Image> img = frame.get(kv.key, Ref<Image>());
			if (img.is_null() || img->get_size() != size || _mfx_format(img->get_format(), kv.key == "depth") != kv.value) {
				ok = impl->fail(vformat("frame %d: %s is missing or differs from frame 0", f, kv.key));
				break;
			}
			const PackedByteArray &data = img->get_data();
			staging.push_back(impl->buffer(data.ptr(), data.size()));
			keys.push_back(kv.key);
			rows.push_back(data.size() / size.y);
		}
		if (!ok) {
			result.clear();
			break;
		}
		Vector2 jitter = frame.get("jitter", Vector2());
		scaler->setJitterOffsetX(jitter.x);
		scaler->setJitterOffsetY(jitter.y);
		scaler->setShouldResetHistory(frame.get("reset", f == 0));
		scaler->setColorTexture(textures["color"].get());
		scaler->setDepthTexture(textures["depth"].get());
		scaler->setMotionTexture(textures["motion"].get());
		scaler->setNormalTexture(textures["normal"].get());
		scaler->setRoughnessTexture(textures["roughness"].get());
		scaler->setDiffuseAlbedoTexture(textures["diffuse_albedo"].get());
		scaler->setSpecularAlbedoTexture(textures["specular_albedo"].get());
		if (textures.has("reactive")) {
			scaler->setReactiveMaskTexture(textures["reactive"].get());
		}
		if (textures.has("specular_hit_distance")) {
			scaler->setSpecularHitDistanceTexture(textures["specular_hit_distance"].get());
		}
		if (textures.has("strength")) {
			scaler->setDenoiseStrengthMaskTexture(textures["strength"].get());
		}
		scaler->setOutputTexture(output.get());
		ok = impl->run([&](MTL::CommandBuffer *cb) {
			MTL::BlitCommandEncoder *blit = cb->blitCommandEncoder();
			for (uint32_t i = 0; i < keys.size(); i++) {
				MTL::Texture *t = textures[keys[i]].get();
				blit->copyFromBuffer(staging[i].get(), 0, rows[i], rows[i] * size.y, MTL::Size(size.x, size.y, 1), t, 0, 0, MTL::Origin(0, 0, 0));
			}
			blit->endEncoding();
			scaler->encodeToCommandBuffer(cb);
			MTL::BlitCommandEncoder *back = cb->blitCommandEncoder();
			back->copyFromTexture(output.get(), 0, 0, MTL::Origin(0, 0, 0), MTL::Size(size.x, size.y, 1), readback.get(), 0, size.x * 8, size.x * 8 * size.y);
			back->endEncoding();
			return true;
		});
		if (!ok) {
			result.clear();
			break;
		}
		PackedByteArray out;
		out.resize(size.x * size.y * 8);
		memcpy(out.ptrw(), readback->contents(), out.size());
		result.push_back(Image::create_from_data(size.x, size.y, false, Image::FORMAT_RGBAH, out));
	}
	pool->release();
	return result;
#else
	return Array();
#endif
}

Array MetalRayTracing::dispatch(const String &p_kernel, const Vector3i &p_threads, const Array &p_bindings) {
	return _dispatch(p_kernel, p_threads, p_bindings, 0);
}

Array MetalRayTracing::dispatch_persistent(const String &p_kernel, const Array &p_bindings, int p_threads_per_threadgroup) {
	ERR_FAIL_COND_V(p_threads_per_threadgroup < 1, Array());
	return _dispatch(p_kernel, Vector3i(), p_bindings, p_threads_per_threadgroup);
}

int MetalRayTracing::get_persistent_threadgroups() const {
	return persistent_threadgroups;
}

int MetalRayTracing::get_persistent_recommendation() const {
	return persistent_recommended;
}

bool MetalRayTracing::supports_persistent_kernels() const {
#ifdef METAL_ENABLED
	if (!is_available()) {
		return false;
	}
	NS::SharedPtr<MTL::ComputePipelineDescriptor> desc = NS::TransferPtr(MTL::ComputePipelineDescriptor::alloc()->init());
	return Impl::responds(desc.get(), "setOptimizeForPersistentKernel:");
#else
	return false;
#endif
}

Array MetalRayTracing::_dispatch(const String &p_kernel, const Vector3i &p_threads, const Array &p_bindings, int p_persistent_threads) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), Array());
	NS::AutoreleasePool *pool = NS::AutoreleasePool::alloc()->init();
	Array result;
	LocalVector<NS::SharedPtr<MTL::Function>> functions;
	HashMap<String, int> index;
	_collect_functions(impl, p_bindings, functions, index);
	LocalVector<NS::Object *> linked;
	for (NS::SharedPtr<MTL::Function> &f : functions) {
		linked.push_back(f.get());
	}
	NS::SharedPtr<MTL::ComputePipelineState> pso = impl->pipeline(p_kernel, linked.is_empty() ? nullptr : NS::Array::array(linked.ptr(), linked.size()), p_persistent_threads > 0);
	LocalVector<_Bound> bound;
	NS::UInteger persistent_groups = 0;
	if (pso.get() && p_persistent_threads > 0) {
		MTL::Size per_group(p_persistent_threads, 1, 1);
		persistent_groups = ((NS::UInteger(*)(id, SEL, MTL::Size))objc_msgSend)((id)pso.get(), sel_registerName("recommendedPersistentThreadgroupsPerGridForThreadsPerThreadgroup:"), per_group);
		persistent_recommended = (int)persistent_groups;
		if (persistent_groups == 0) {
			// macOS 27.2 gives no recommendation (0) on Apple10; 8 threadgroups stay resident on every
			// ray-tracing Apple GPU (8 cores or more).
			persistent_groups = 8;
		}
		persistent_threadgroups = (int)persistent_groups;
		if ((NS::UInteger)p_persistent_threads > pso->maxTotalThreadsPerThreadgroup()) {
			impl->fail(vformat("no persistent dispatch of %d threads per threadgroup (at most %d)", p_persistent_threads, (int)pso->maxTotalThreadsPerThreadgroup()));
			pso.reset();
		}
	}
	if (pso.get() && _prepare(impl, p_bindings, pso.get(), false, bound)) {
		bool ok = impl->run([&](MTL::CommandBuffer *cb) {
			MTL::ComputeCommandEncoder *enc = cb->computeCommandEncoder();
			enc->setComputePipelineState(pso.get());
			for (uint32_t i = 0; i < bound.size(); i++) {
				_Bound &b = bound[i];
				if (b.buffer.get()) {
					enc->setBuffer(b.buffer.get(), 0, i);
				} else if (b.as) {
					enc->setAccelerationStructure(b.as, i);
				} else if (b.ift.get()) {
					enc->setIntersectionFunctionTable(b.ift.get(), i);
				} else if (b.vft.get()) {
					enc->setVisibleFunctionTable(b.vft.get(), i);
				}
				for (NS::SharedPtr<MTL::Buffer> &e : b.extra) {
					enc->useResource(e.get(), MTL::ResourceUsageRead);
				}
			}
			impl->use_all(enc);
			if (persistent_groups) {
				enc->dispatchThreadgroups(MTL::Size(persistent_groups, 1, 1), MTL::Size(p_persistent_threads, 1, 1));
			} else {
				NS::UInteger w = pso->threadExecutionWidth();
				MTL::Size group = p_threads.y > 1 ? MTL::Size(8, 8, 1) : MTL::Size(w, 1, 1);
				enc->dispatchThreads(MTL::Size(p_threads.x, MAX(1, p_threads.y), MAX(1, p_threads.z)), group);
			}
			enc->endEncoding();
			return true;
		});
		if (ok) {
			result = _read_back(bound);
		}
	}
	pool->release();
	return result;
#else
	return Array();
#endif
}

Ref<Image> MetalRayTracing::draw_mesh(const String &p_object_function, const String &p_mesh_function, const String &p_fragment_function, const Vector2i &p_size, const Vector3i &p_threadgroups, const Vector3i &p_object_threads, const Vector3i &p_mesh_threads, const Array &p_bindings) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), Ref<Image>());
	NS::AutoreleasePool *pool = NS::AutoreleasePool::alloc()->init();
	Ref<Image> image;
	NS::SharedPtr<MTL::Function> obj = p_object_function.is_empty() ? NS::SharedPtr<MTL::Function>() : impl->function(p_object_function);
	NS::SharedPtr<MTL::Function> mesh = impl->function(p_mesh_function);
	NS::SharedPtr<MTL::Function> frag = impl->function(p_fragment_function);
	if (mesh.get() && frag.get() && (p_object_function.is_empty() || obj.get())) {
		NS::SharedPtr<MTL::MeshRenderPipelineDescriptor> desc = NS::TransferPtr(MTL::MeshRenderPipelineDescriptor::alloc()->init());
		if (obj.get()) {
			desc->setObjectFunction(obj.get());
		}
		desc->setMeshFunction(mesh.get());
		desc->setFragmentFunction(frag.get());
		desc->colorAttachments()->object(0)->setPixelFormat(MTL::PixelFormatRGBA8Unorm);
		NS::Error *err = nullptr;
		NS::SharedPtr<MTL::RenderPipelineState> pso = NS::TransferPtr(impl->device->newRenderPipelineState(desc.get(), MTL::PipelineOptionNone, nullptr, &err));
		LocalVector<_Bound> bound;
		if (!pso.get()) {
			impl->fail(String("mesh pipeline: ") + (err ? err->localizedDescription()->utf8String() : "unknown"));
		} else if (_prepare(impl, p_bindings, nullptr, true, bound)) {
			NS::SharedPtr<MTL::Texture> target = _target(impl, p_size);
			bool ok = impl->run([&](MTL::CommandBuffer *cb) {
				MTL::RenderCommandEncoder *enc = cb->renderCommandEncoder(_pass(target.get()));
				enc->setRenderPipelineState(pso.get());
				for (uint32_t i = 0; i < bound.size(); i++) {
					if (bound[i].buffer.get()) {
						enc->setObjectBuffer(bound[i].buffer.get(), 0, i);
						enc->setMeshBuffer(bound[i].buffer.get(), 0, i);
						enc->setFragmentBuffer(bound[i].buffer.get(), 0, i);
					}
				}
				impl->use_all(enc, MTL::RenderStageObject | MTL::RenderStageMesh | MTL::RenderStageFragment);
				enc->drawMeshThreadgroups(MTL::Size(p_threadgroups.x, p_threadgroups.y, p_threadgroups.z), MTL::Size(p_object_threads.x, p_object_threads.y, p_object_threads.z), MTL::Size(p_mesh_threads.x, p_mesh_threads.y, p_mesh_threads.z));
				enc->endEncoding();
				return true;
			});
			if (ok) {
				image = _image_of(target.get(), p_size);
			}
		}
	}
	pool->release();
	return image;
#else
	return Ref<Image>();
#endif
}

Ref<Image> MetalRayTracing::draw_tile(const String &p_tile_function, const Vector2i &p_size, const Vector2i &p_tile_size, const Array &p_bindings) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), Ref<Image>());
	NS::AutoreleasePool *pool = NS::AutoreleasePool::alloc()->init();
	Ref<Image> image;
	NS::SharedPtr<MTL::Function> tile = impl->function(p_tile_function);
	if (tile.get()) {
		NS::SharedPtr<MTL::TileRenderPipelineDescriptor> desc = NS::TransferPtr(MTL::TileRenderPipelineDescriptor::alloc()->init());
		desc->setTileFunction(tile.get());
		desc->colorAttachments()->object(0)->setPixelFormat(MTL::PixelFormatRGBA8Unorm);
		desc->setThreadgroupSizeMatchesTileSize(true);
		NS::Error *err = nullptr;
		NS::SharedPtr<MTL::RenderPipelineState> pso = NS::TransferPtr(impl->device->newRenderPipelineState(desc.get(), MTL::PipelineOptionNone, nullptr, &err));
		LocalVector<_Bound> bound;
		if (!pso.get()) {
			impl->fail(String("tile pipeline: ") + (err ? err->localizedDescription()->utf8String() : "unknown"));
		} else if (_prepare(impl, p_bindings, nullptr, false, bound)) {
			NS::SharedPtr<MTL::Texture> target = _target(impl, p_size);
			bool ok = impl->run([&](MTL::CommandBuffer *cb) {
				MTL::RenderPassDescriptor *pass = _pass(target.get());
				pass->setTileWidth(p_tile_size.x);
				pass->setTileHeight(p_tile_size.y);
				MTL::RenderCommandEncoder *enc = cb->renderCommandEncoder(pass);
				enc->setRenderPipelineState(pso.get());
				for (uint32_t i = 0; i < bound.size(); i++) {
					if (bound[i].buffer.get()) {
						enc->setTileBuffer(bound[i].buffer.get(), 0, i);
					} else if (bound[i].as) {
						enc->setTileAccelerationStructure(bound[i].as, i);
					}
				}
				impl->use_all(enc, MTL::RenderStageTile);
				enc->dispatchThreadsPerTile(MTL::Size(p_tile_size.x, p_tile_size.y, 1));
				enc->endEncoding();
				return true;
			});
			if (ok) {
				image = _image_of(target.get(), p_size);
			}
		}
	}
	pool->release();
	return image;
#else
	return Ref<Image>();
#endif
}

#ifdef METAL_ENABLED
GODOT_CLANG_WARNING_POP
#endif

#ifdef METAL_ENABLED
#pragma mark - Inside the frame

struct MetalRayTracing::Impl::Program {
	NS::SharedPtr<MTL::ComputePipelineState> pso;
	LocalVector<_Bound> bound;
	NS::SharedPtr<MTL::Buffer> bytes; // FRAME_SLOTS times FRAME_BYTES.
	uint32_t slot = 0;
	NS::SharedPtr<MTL4::ArgumentTable> table; // Metal 4.
};

// What a callback encodes. It holds on to all of it: the caller may let go before the frame is recorded.
struct _FrameWork {
	NS::SharedPtr<MTL::ComputePipelineState> pso;
	NS::SharedPtr<MTL4::ArgumentTable> table;
	NS::SharedPtr<MTL::ResidencySet> resident;
	LocalVector<NS::SharedPtr<MTL::Resource>> used; // Structures, tables and buffers of this object's.
	struct Bind {
		MTL::Buffer *buffer = nullptr;
		MTL::AccelerationStructure *as = nullptr;
		MTL::IntersectionFunctionTable *ift = nullptr;
		MTL::VisibleFunctionTable *vft = nullptr;
		uint32_t offset = 0;
	};
	LocalVector<Bind> binds;
	LocalVector<MTL::Texture *> textures;
	MTL::Size threads;
	// Or a structure whose instances moved.
	NS::SharedPtr<MTL::AccelerationStructure> structure;
	NS::SharedPtr<MTL::InstanceAccelerationStructureDescriptor> descriptor;
	NS::SharedPtr<MTL::Buffer> scratch;
};

static void _frame_encode(RDD *p_driver, RDD::CommandBufferID p_command_buffer, _FrameWork *p_work) {
	MDCommandBufferBase *obj = (MDCommandBufferBase *)(p_command_buffer.id);
	obj->end();
	for (NS::SharedPtr<MTL::Resource> &r : p_work->used) {
		obj->retain_resource(r.get());
	}
	if (p_work->pso.get()) {
		obj->retain_resource(p_work->pso.get());
	}
	constexpr MTL::Stages STAGES = MTL::StageDispatch | MTL::StageAccelerationStructure;
	MTL::Fence *fence = obj->external_pass_fence();
	const MTL::Size group = p_work->threads.height > 1 ? MTL::Size(8, 8, 1) : MTL::Size(p_work->pso.get() ? p_work->pso->threadExecutionWidth() : 1, 1, 1);
	if (obj->is_metal4()) {
		MTL4::CommandBuffer *cb = ((MTL4::MDCommandBuffer *)obj)->recording_command_buffer();
		cb->useResidencySet(p_work->resident.get());
		obj->retain_resource(p_work->resident.get());
		MTL4::ComputeCommandEncoder *enc = cb->computeCommandEncoder();
		if (fence) {
			enc->waitForFence(fence, STAGES);
		}
		// (Two of ours in one level of the graph: a structure is moved before it is traced.)
		enc->barrierAfterQueueStages(STAGES, STAGES, MTL4::VisibilityOptionDevice);
		if (p_work->structure.get()) {
			NS::SharedPtr<MTL4::InstanceAccelerationStructureDescriptor> d = NS::TransferPtr(MTL4::InstanceAccelerationStructureDescriptor::alloc()->init());
			MTL::Buffer *list = p_work->descriptor->instanceDescriptorBuffer();
			const NS::UInteger offset = p_work->descriptor->instanceDescriptorBufferOffset();
			const NS::UInteger stride = p_work->descriptor->instanceDescriptorStride();
			d->setInstanceDescriptorBuffer(MTL4::BufferRange(list->gpuAddress() + offset, stride * p_work->descriptor->instanceCount()));
			d->setInstanceDescriptorStride(stride);
			d->setInstanceCount(p_work->descriptor->instanceCount());
			d->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeIndirect);
			d->setUsage(p_work->descriptor->usage());
			enc->buildAccelerationStructure(p_work->structure.get(), d.get(), MTL4::BufferRange(p_work->scratch->gpuAddress(), p_work->scratch->length()));
		} else {
			obj->retain_resource(p_work->table.get());
			for (uint32_t i = 0; i < p_work->binds.size(); i++) {
				const _FrameWork::Bind &b = p_work->binds[i];
				if (b.buffer) {
					p_work->table->setAddress(b.buffer->gpuAddress() + b.offset, i);
				} else if (b.as) {
					p_work->table->setResource(b.as->gpuResourceID(), i);
				} else if (b.ift) {
					p_work->table->setResource(b.ift->gpuResourceID(), i);
				} else if (b.vft) {
					p_work->table->setResource(b.vft->gpuResourceID(), i);
				}
			}
			for (uint32_t i = 0; i < p_work->textures.size(); i++) {
				p_work->table->setTexture(p_work->textures[i]->gpuResourceID(), i);
			}
			enc->setComputePipelineState(p_work->pso.get());
			enc->setArgumentTable(p_work->table.get());
			enc->dispatchThreads(p_work->threads, group);
		}
		if (fence) {
			enc->updateFence(fence, STAGES);
		}
		enc->endEncoding();
	} else {
		MTL::CommandBuffer *cb = ((MTL3::MDCommandBuffer *)obj)->get_command_buffer();
		if (p_work->structure.get()) {
			MTL::AccelerationStructureCommandEncoder *enc = cb->accelerationStructureCommandEncoder();
			if (fence) {
				enc->waitForFence(fence);
			}
			for (NS::SharedPtr<MTL::Resource> &r : p_work->used) {
				enc->useResource(r.get(), MTL::ResourceUsageRead);
			}
			enc->buildAccelerationStructure(p_work->structure.get(), p_work->descriptor.get(), p_work->scratch.get(), 0);
			if (fence) {
				enc->updateFence(fence);
			}
			enc->endEncoding();
		} else {
			MTL::ComputeCommandEncoder *enc = cb->computeCommandEncoder();
			if (fence) {
				enc->waitForFence(fence);
			}
			enc->setComputePipelineState(p_work->pso.get());
			for (uint32_t i = 0; i < p_work->binds.size(); i++) {
				const _FrameWork::Bind &b = p_work->binds[i];
				if (b.buffer) {
					enc->setBuffer(b.buffer, b.offset, i);
				} else if (b.as) {
					enc->setAccelerationStructure(b.as, i);
				} else if (b.ift) {
					enc->setIntersectionFunctionTable(b.ift, i);
				} else if (b.vft) {
					enc->setVisibleFunctionTable(b.vft, i);
				}
			}
			for (uint32_t i = 0; i < p_work->textures.size(); i++) {
				enc->setTexture(p_work->textures[i], i);
			}
			for (NS::SharedPtr<MTL::Resource> &r : p_work->used) {
				enc->useResource(r.get(), MTL::ResourceUsageRead);
			}
			enc->dispatchThreads(p_work->threads, group);
			if (fence) {
				enc->updateFence(fence);
			}
			enc->endEncoding();
		}
	}
	memdelete(p_work);
}

static bool _frame_ready(MetalRayTracing::Impl *p_impl) {
	RenderingDevice *rd = RenderingDevice::get_singleton();
	if (!rd || rd->get_device_api_name() != "Metal") {
		return p_impl->fail("inside the frame: the picture is not drawn by Metal here");
	}
	return true;
}

// Everything of this object's that a frame's work may read.
static void _frame_use(MetalRayTracing::Impl *p_impl, _FrameWork *p_work) {
	for (KeyValue<int, MetalRayTracing::Impl::Structure> &kv : p_impl->structures) {
		p_work->used.push_back(NS::RetainPtr((MTL::Resource *)kv.value.as.get()));
	}
	if (((RenderingDeviceDriverMetal *)RenderingDevice::get_singleton()->get_device_driver())->get_mtl4_compiler() == nullptr) {
		return; // Metal 3.
	}
	if (p_impl->resident_version != p_impl->structures_version) {
		NS::SharedPtr<MTL::ResidencySetDescriptor> d = NS::TransferPtr(MTL::ResidencySetDescriptor::alloc()->init());
		NS::Error *err = nullptr;
		p_impl->resident = NS::TransferPtr(p_impl->device->newResidencySet(d.get(), &err));
		MTL::ResidencySet *set = p_impl->resident.get();
		for (KeyValue<int, MetalRayTracing::Impl::Structure> &kv : p_impl->structures) {
			set->addAllocation(kv.value.as.get());
			if (kv.value.scratch.get()) {
				set->addAllocation(kv.value.scratch.get());
			}
			for (NS::SharedPtr<MTL::Buffer> &b : kv.value.keep) {
				set->addAllocation(b.get());
			}
		}
		for (KeyValue<int, MetalRayTracing::Impl::Program *> &kv : p_impl->programs) {
			set->addAllocation(kv.value->bytes.get());
			for (_Bound &b : kv.value->bound) {
				if (b.buffer.get()) {
					set->addAllocation(b.buffer.get());
				}
				if (b.ift.get()) {
					set->addAllocation(b.ift.get());
				}
				if (b.vft.get()) {
					set->addAllocation(b.vft.get());
				}
				for (NS::SharedPtr<MTL::Buffer> &e : b.extra) {
					set->addAllocation(e.get());
				}
			}
		}
		set->commit();
		p_impl->resident_version = p_impl->structures_version;
	}
	p_work->resident = p_impl->resident;
}
#endif

int MetalRayTracing::frame_program(const String &p_kernel, const Array &p_bindings) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), 0);
	if (!_frame_ready(impl)) {
		return 0;
	}
	NS::AutoreleasePool *pool = NS::AutoreleasePool::alloc()->init();
	LocalVector<NS::SharedPtr<MTL::Function>> functions;
	HashMap<String, int> index;
	_collect_functions(impl, p_bindings, functions, index);
	LocalVector<NS::Object *> linked;
	for (NS::SharedPtr<MTL::Function> &f : functions) {
		linked.push_back(f.get());
	}
	int handle = 0;
	Impl::Program *program = memnew(Impl::Program);
	program->pso = impl->pipeline(p_kernel, linked.is_empty() ? nullptr : NS::Array::array(linked.ptr(), linked.size()));
	program->bytes = impl->buffer(nullptr, Impl::FRAME_SLOTS * Impl::FRAME_BYTES);
	if (program->pso.get() && _prepare(impl, p_bindings, program->pso.get(), false, program->bound)) {
		if (((RenderingDeviceDriverMetal *)RenderingDevice::get_singleton()->get_device_driver())->get_mtl4_compiler() != nullptr) {
			NS::SharedPtr<MTL4::ArgumentTableDescriptor> d = NS::TransferPtr(MTL4::ArgumentTableDescriptor::alloc()->init());
			d->setMaxBufferBindCount(31);
			d->setMaxTextureBindCount(32);
			NS::Error *err = nullptr;
			program->table = NS::TransferPtr(impl->device->newArgumentTable(d.get(), &err));
		}
		handle = impl->next_handle++;
		impl->programs[handle] = program;
		impl->structures_version++;
	} else {
		memdelete(program);
	}
	pool->release();
	return handle;
#else
	return 0;
#endif
}

void MetalRayTracing::frame_program_free(int p_program) {
#ifdef METAL_ENABLED
	Impl::Program **program = impl->programs.getptr(p_program);
	if (program) {
		memdelete(*program);
		impl->programs.erase(p_program);
		impl->structures_version++;
	}
#endif
}

bool MetalRayTracing::frame_dispatch(int p_program, const Vector3i &p_threads, const Dictionary &p_buffers, const Array &p_textures) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), false);
	if (!_frame_ready(impl)) {
		return false;
	}
	Impl::Program **found = impl->programs.getptr(p_program);
	if (!found) {
		return impl->fail(vformat("no program %d", p_program));
	}
	Impl::Program *program = *found;
	RenderingDevice *rd = RenderingDevice::get_singleton();
	_FrameWork *work = memnew(_FrameWork);
	work->pso = program->pso;
	work->table = program->table;
	work->threads = MTL::Size(MAX(1, p_threads.x), MAX(1, p_threads.y), MAX(1, p_threads.z));
	work->binds.resize(program->bound.size());
	for (uint32_t i = 0; i < program->bound.size(); i++) {
		_Bound &b = program->bound[i];
		_FrameWork::Bind &w = work->binds[i];
		w.buffer = b.buffer.get();
		w.as = b.as;
		w.ift = b.ift.get();
		w.vft = b.vft.get();
		if (b.buffer.get()) {
			work->used.push_back(NS::RetainPtr((MTL::Resource *)b.buffer.get()));
		}
		if (b.ift.get()) {
			work->used.push_back(NS::RetainPtr((MTL::Resource *)b.ift.get()));
		}
		if (b.vft.get()) {
			work->used.push_back(NS::RetainPtr((MTL::Resource *)b.vft.get()));
		}
		for (NS::SharedPtr<MTL::Buffer> &e : b.extra) {
			work->used.push_back(NS::RetainPtr((MTL::Resource *)e.get()));
		}
	}
	LocalVector<RD::CallbackResource> resources;
	uint32_t written = program->slot * Impl::FRAME_BYTES;
	const uint32_t end = written + Impl::FRAME_BYTES;
	program->slot = (program->slot + 1) % Impl::FRAME_SLOTS;
	bool ok = true;
	for (const KeyValue<Variant, Variant> &kv : p_buffers) {
		const uint32_t i = kv.key;
		ok = ok && i < 31;
		if (!ok) {
			break;
		}
		if (i >= work->binds.size()) {
			work->binds.resize(i + 1);
		}
		_FrameWork::Bind w;
		if (kv.value.get_type() == Variant::PACKED_BYTE_ARRAY) {
			PackedByteArray data = kv.value;
			if (written + data.size() > end) {
				ok = impl->fail(vformat("more than %d bytes of small buffers", Impl::FRAME_BYTES));
				break;
			}
			memcpy((uint8_t *)program->bytes->contents() + written, data.ptr(), data.size());
			w.buffer = program->bytes.get();
			w.offset = written;
			written += (data.size() + 255) & ~255;
		} else {
			RID rid = kv.value;
			w.buffer = rid.is_valid() ? (MTL::Buffer *)(uintptr_t)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_BUFFER, rid) : nullptr;
			if (!w.buffer) {
				ok = impl->fail(vformat("buffer %d: neither bytes nor a buffer of the RenderingDevice's", i));
				break;
			}
			RD::CallbackResource r;
			r.rid = rid;
			r.type = RD::CALLBACK_RESOURCE_TYPE_BUFFER;
			r.usage = RD::CALLBACK_RESOURCE_USAGE_STORAGE_BUFFER_READ_WRITE;
			resources.push_back(r);
		}
		work->binds[i] = w;
	}
	work->used.push_back(NS::RetainPtr((MTL::Resource *)program->bytes.get()));
	for (int i = 0; ok && i < p_textures.size() && i < 32; i++) {
		RID rid = p_textures[i];
		MTL::Texture *t = rid.is_valid() ? (MTL::Texture *)(uintptr_t)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_TEXTURE, rid) : nullptr;
		if (!t) {
			ok = impl->fail(vformat("texture %d: no texture of the RenderingDevice's", i));
			break;
		}
		work->textures.push_back(t);
		RD::CallbackResource r;
		r.rid = rid;
		r.type = RD::CALLBACK_RESOURCE_TYPE_TEXTURE;
		const bool stored = rd->texture_get_format(rid).usage_bits & RD::TEXTURE_USAGE_STORAGE_BIT;
		r.usage = stored ? RD::CALLBACK_RESOURCE_USAGE_STORAGE_IMAGE_READ_WRITE : RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE;
		resources.push_back(r);
	}
	if (!ok) {
		memdelete(work);
		return false;
	}
	_frame_use(impl, work);
	return rd->driver_callback_add((RDD::DriverCallback)_frame_encode, work, VectorView<RD::CallbackResource>(resources.ptr(), resources.size())) == OK;
#else
	return false;
#endif
}

bool MetalRayTracing::frame_move(int p_handle, const PackedFloat32Array &p_transforms) {
#ifdef METAL_ENABLED
	ERR_FAIL_COND_V(!is_available(), false);
	if (!_frame_ready(impl)) {
		return false;
	}
	Impl::Structure *s = impl->structures.getptr(p_handle);
	if (!s || !s->moving.get()) {
		return impl->fail(vformat("structure %d is not a dynamic instance structure", p_handle));
	}
	if (p_transforms.size() != int64_t(s->instances) * 12) {
		return impl->fail(vformat("%d numbers for %d instances: 12 each", p_transforms.size(), s->instances));
	}
	s->slot = (s->slot + 1) % Impl::FRAME_SLOTS;
	MTL::Buffer *list_buffer = s->moving->instanceDescriptorBuffer();
	MTL::IndirectAccelerationStructureInstanceDescriptor *list = (MTL::IndirectAccelerationStructureInstanceDescriptor *)list_buffer->contents() + s->slot * s->instances;
	const float *f = p_transforms.ptr();
	for (uint32_t i = 0; i < s->instances; i++, f += 12) {
		for (int col = 0; col < 4; col++) { // (Rows of Godot's, columns of Metal's.)
			list[i].transformationMatrix.columns[col] = MTL::PackedFloat3(f[col], f[4 + col], f[8 + col]);
		}
	}
	_FrameWork *work = memnew(_FrameWork);
	work->structure = s->as;
	work->descriptor = NS::TransferPtr((MTL::InstanceAccelerationStructureDescriptor *)s->moving->copy());
	work->descriptor->setInstanceDescriptorBufferOffset(s->slot * s->instances * sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor));
	work->scratch = s->scratch;
	work->used.push_back(NS::RetainPtr((MTL::Resource *)s->scratch.get()));
	work->used.push_back(NS::RetainPtr((MTL::Resource *)list_buffer));
	_frame_use(impl, work);
	return RenderingDevice::get_singleton()->driver_callback_add((RDD::DriverCallback)_frame_encode, work, VectorView<RD::CallbackResource>()) == OK;
#else
	return false;
#endif
}

void MetalRayTracing::_bind_methods() {
	ClassDB::bind_method(D_METHOD("frame_program", "kernel", "bindings"), &MetalRayTracing::frame_program);
	ClassDB::bind_method(D_METHOD("frame_program_free", "program"), &MetalRayTracing::frame_program_free);
	ClassDB::bind_method(D_METHOD("frame_dispatch", "program", "threads", "buffers", "textures"), &MetalRayTracing::frame_dispatch);
	ClassDB::bind_method(D_METHOD("frame_move", "handle", "transforms"), &MetalRayTracing::frame_move);
	ClassDB::bind_method(D_METHOD("is_available"), &MetalRayTracing::is_available);
	ClassDB::bind_method(D_METHOD("supports_metal4"), &MetalRayTracing::supports_metal4);
	ClassDB::bind_method(D_METHOD("get_device_name"), &MetalRayTracing::get_device_name);
	ClassDB::bind_method(D_METHOD("get_error"), &MetalRayTracing::get_error);
	ClassDB::bind_method(D_METHOD("get_last_gpu_time_ms"), &MetalRayTracing::get_last_gpu_time_ms);
	ClassDB::bind_method(D_METHOD("compile", "source", "language_version"), &MetalRayTracing::compile, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("blas_triangles", "vertices", "indices", "options"), &MetalRayTracing::blas_triangles, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("blas_boxes", "min_max", "options"), &MetalRayTracing::blas_boxes, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("blas_curves", "points", "radii", "segment_starts", "options"), &MetalRayTracing::blas_curves, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("tlas", "instances", "options"), &MetalRayTracing::tlas, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("copy", "handle", "compact"), &MetalRayTracing::copy, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_size", "handle"), &MetalRayTracing::get_size);
	ClassDB::bind_method(D_METHOD("release", "handle"), &MetalRayTracing::release);
	ClassDB::bind_method(D_METHOD("dispatch", "kernel", "threads", "bindings"), &MetalRayTracing::dispatch);
	ClassDB::bind_method(D_METHOD("dispatch_persistent", "kernel", "bindings", "threads_per_threadgroup"), &MetalRayTracing::dispatch_persistent, DEFVAL(64));
	ClassDB::bind_method(D_METHOD("get_persistent_threadgroups"), &MetalRayTracing::get_persistent_threadgroups);
	ClassDB::bind_method(D_METHOD("get_persistent_recommendation"), &MetalRayTracing::get_persistent_recommendation);
	ClassDB::bind_method(D_METHOD("supports_persistent_kernels"), &MetalRayTracing::supports_persistent_kernels);
	ClassDB::bind_method(D_METHOD("draw_mesh", "object_function", "mesh_function", "fragment_function", "size", "threadgroups", "object_threads", "mesh_threads", "bindings"), &MetalRayTracing::draw_mesh);
	ClassDB::bind_method(D_METHOD("denoise", "frames", "options"), &MetalRayTracing::denoise, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("draw_tile", "tile_function", "size", "tile_size", "bindings"), &MetalRayTracing::draw_tile);
}
