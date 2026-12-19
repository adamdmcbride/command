/**************************************************************************/
/*  metal4_objects.cpp                                                    */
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

#include "metal4_objects.h"

#include "drivers/metal/metal_utils.h"
#include "drivers/metal/pixel_formats.h"
#include "drivers/metal/rendering_shader_container_metal.h"

#include <objc/message.h>
#include <objc/runtime.h>

#include <algorithm>

GODOT_CLANG_WARNING_PUSH_AND_IGNORE("-Wunguarded-availability-new")

using namespace MTL4;

// metal-cpp lacks a mipmap size helper for the MTL4 file; same as Metal 3's.
static _FORCE_INLINE_ MTL::Size _mip_size(MTL::Texture *p_tex, NS::UInteger p_level) {
	return MTL::Size(MAX(p_tex->width() >> p_level, 1UL), MAX(p_tex->height() >> p_level, 1UL), MAX(p_tex->depth() >> p_level, 1UL));
}

#pragma mark - Argument Table

void MDArgumentTable::create(MTL::Device *p_device, uint32_t p_max_buffers, uint32_t p_max_textures, uint32_t p_max_samplers, const char *p_label) {
	NS::SharedPtr<MTL4::ArgumentTableDescriptor> desc = NS::TransferPtr(MTL4::ArgumentTableDescriptor::alloc()->init());
	desc->setMaxBufferBindCount(p_max_buffers);
	desc->setMaxTextureBindCount(p_max_textures);
	desc->setMaxSamplerStateBindCount(p_max_samplers);
	desc->setInitializeBindings(true);
	desc->setLabel(NS::String::string(p_label, NS::UTF8StringEncoding));
	NS::Error *error = nullptr;
	table = NS::TransferPtr(p_device->newArgumentTable(desc.get(), &error));
	ERR_FAIL_COND_MSG(!table, vformat("Metal 4: could not create an argument table: %s", error ? String(error->localizedDescription()->utf8String()) : String()));
	buffers.resize_initialized(p_max_buffers);
	textures.resize_initialized(p_max_textures);
	samplers.resize_initialized(p_max_samplers);
	invalidate();
}

#pragma mark - Query Pool

QueryPool *QueryPool::create(MTL::Device *p_device, uint32_t p_count) {
	NS::SharedPtr<MTL4::CounterHeapDescriptor> desc = NS::TransferPtr(MTL4::CounterHeapDescriptor::alloc()->init());
	desc->setType(MTL4::CounterHeapTypeTimestamp);
	desc->setCount(p_count);
	NS::Error *error = nullptr;
	MTL4::CounterHeap *heap = p_device->newCounterHeap(desc.get(), &error);
	if (heap == nullptr) {
		return nullptr;
	}
	QueryPool *pool = memnew(QueryPool);
	pool->heap = NS::TransferPtr(heap);
	pool->dummy = NS::TransferPtr(p_device->newBuffer(16, MTL::ResourceStorageModePrivate));
	if (pool->dummy.get() == nullptr) {
		memdelete(pool);
		return nullptr;
	}
	pool->count = p_count;
	uint64_t frequency = p_device->queryTimestampFrequency();
	pool->ns_per_tick = frequency ? 1.0e9 / double(frequency) : 1.0;
	return pool;
}

void QueryPool::get_results(uint32_t p_count, uint64_t *r_results) {
	p_count = MIN(p_count, count);
	NS::Data *data = heap->resolveCounterRange(NS::Range::Make(0, p_count));
	if (data == nullptr) {
		bzero(r_results, sizeof(uint64_t) * p_count);
		return;
	}
	const MTL4::TimestampHeapEntry *src = (const MTL4::TimestampHeapEntry *)data->bytes();
	uint64_t last = 0;
	for (uint32_t i = 0; i < p_count; i++) {
		uint64_t ticks = src[i].timestamp;
		// An unwritten slot holds the previous reading, so the profiler sees a zero length span.
		uint64_t ns = (ticks == 0 || ticks == UINT64_MAX) ? last : uint64_t(double(ticks) * ns_per_tick);
		r_results[i] = ns;
		last = ns;
	}
}

#pragma mark - Command Buffer

MDCommandBuffer::MDCommandBuffer(MTL4::CommandQueue *p_queue, ::RenderingDeviceDriverMetal *p_device_driver, MDLevelFences *p_level_fences) :
		_scratch(p_device_driver->get_allocator()), queue(p_queue) {
	device_driver = p_device_driver;
	type = MDCommandBufferStateType::None;
	_level_fences = p_level_fences;

	MTL::Device *dev = device_driver->get_device();
	command_allocator = NS::TransferPtr(dev->newCommandAllocator());
	commandBuffer = NS::TransferPtr(dev->newCommandBuffer());

	const MetalLimits &limits = device_driver->get_device_properties().limits;
	uint32_t max_buffers = MIN(limits.maxPerStageBufferCount, 31u);
	uint32_t max_textures = MIN(limits.maxPerStageTextureCount, 128u);
	uint32_t max_samplers = MIN(limits.maxPerStageSamplerCount, 16u);
	render_table.create(dev, max_buffers, max_textures, max_samplers, "Godot Render Arguments");
	compute_table.create(dev, max_buffers, max_textures, max_samplers, "Godot Compute Arguments");
}

MDCommandBuffer::~MDCommandBuffer() {
}

uint64_t MDCommandBuffer::_push_bytes(const void *p_data, uint32_t p_size) {
	Alloc alloc = _scratch.allocate(p_size);
	memcpy(alloc.ptr, p_data, p_size);
	return alloc.gpu_address;
}

// Fences between render graph levels. The render stages are conservative, as the
// graph does not say which stage of a pass reads or writes.
// MTL::Stages and MTL::RenderStages share bit values for vertex, fragment, object and mesh.
static_assert(uint64_t(MTL::StageObject) == uint64_t(MTL::RenderStageObject) && uint64_t(MTL::StageMesh) == uint64_t(MTL::RenderStageMesh));
static constexpr MTL::Stages COMPUTE_STAGES = MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure;

void MDCommandBuffer::_fence_wait(MTL4::RenderCommandEncoder *p_enc) {
	MTL::Fence *fence = _fence_to_wait();
	if (p_enc && fence) {
		p_enc->waitForFence(fence, MTL::Stages(device_driver->render_stages()));
	}
}

void MDCommandBuffer::_fence_wait(MTL4::ComputeCommandEncoder *p_enc) {
	MTL::Fence *fence = _fence_to_wait();
	if (p_enc && fence) {
		p_enc->waitForFence(fence, COMPUTE_STAGES);
	}
}

void MDCommandBuffer::_fence_update(MTL4::RenderCommandEncoder *p_enc) {
	if (!p_enc) {
		return;
	}
	if (MTL::Fence *fence = _fence_to_update()) {
		p_enc->updateFence(fence, MTL::Stages(device_driver->render_stages()));
	}
}

void MDCommandBuffer::_fence_update(MTL4::ComputeCommandEncoder *p_enc) {
	if (!p_enc) {
		return;
	}
	if (MTL::Fence *fence = _fence_to_update()) {
		p_enc->updateFence(fence, COMPUTE_STAGES);
	}
}

static MTL4::CommandEncoder *_active_encoder(MDCommandBuffer *p_cb, MDCommandBufferStateType p_type) {
	switch (p_type) {
		case MDCommandBufferStateType::Render:
			return p_cb->render.encoder.get();
		case MDCommandBufferStateType::InlineRender:
			return p_cb->inline_render.encoder.get();
		case MDCommandBufferStateType::Compute:
			return p_cb->compute.encoder.get();
		case MDCommandBufferStateType::Blit:
			return p_cb->blit.encoder.get();
		case MDCommandBufferStateType::None:
			break;
	}
	return nullptr;
}

void MDCommandBuffer::begin_label(const char *p_label_name, const Color &p_color) {
	NS::SharedPtr<NS::String> s = NS::TransferPtr(NS::String::alloc()->init(p_label_name, NS::UTF8StringEncoding));
	if (type == MDCommandBufferStateType::None) {
		command_buffer()->pushDebugGroup(s.get());
	} else if (MTL4::CommandEncoder *enc = _active_encoder(this, type)) {
		enc->pushDebugGroup(s.get());
	}
	label_stack.push_back({ type, false });
}

void MDCommandBuffer::end_label() {
	if (label_stack.is_empty()) {
		return;
	}
	LabelStackEntry entry = label_stack[label_stack.size() - 1];
	label_stack.remove_at(label_stack.size() - 1);
	if (entry.stale) {
		return;
	}
	if (entry.type == MDCommandBufferStateType::None) {
		command_buffer()->popDebugGroup();
	} else if (MTL4::CommandEncoder *enc = _active_encoder(this, entry.type)) {
		enc->popDebugGroup();
	}
}

void MDCommandBuffer::_pop_active_encoder_labels() {
	if (type == MDCommandBufferStateType::None) {
		return;
	}
	MTL4::CommandEncoder *enc = _active_encoder(this, type);
	for (int64_t i = (int64_t)label_stack.size() - 1; i >= 0; i--) {
		LabelStackEntry &entry = label_stack[i];
		if (entry.stale || entry.type != type) {
			continue;
		}
		if (enc) {
			enc->popDebugGroup();
		}
		entry.stale = true;
	}
}

void MDCommandBuffer::_begin() {
	DEV_ASSERT(!state_begin);
	state_begin = true;
	_scratch.reset();
	inline_render.reset();
	render_table.invalidate();
	compute_table.invalidate();
	release_resources();
}

MTL4::CommandBuffer *MDCommandBuffer::command_buffer() {
	DEV_ASSERT(state_begin);
	if (!recording) {
		// The render device waited for this buffer's previous submission before beginning it again.
		command_allocator->reset();
		commandBuffer->beginCommandBuffer(command_allocator.get());
		recording = true;
	}
	return commandBuffer.get();
}

void MDCommandBuffer::_end() {
	switch (type) {
		case MDCommandBufferStateType::None:
			return;
		case MDCommandBufferStateType::Render:
			return render_end_pass();
		case MDCommandBufferStateType::InlineRender:
			return _end_inline_render();
		case MDCommandBufferStateType::Compute:
			return _end_compute_dispatch();
		case MDCommandBufferStateType::Blit:
			return _end_blit();
	}
}

MTL4::CommandBuffer *MDCommandBuffer::finish() {
	end();
	state_begin = false;
	if (!recording) {
		return nullptr;
	}
	recording = false;
	commandBuffer->endCommandBuffer();
	return commandBuffer.get();
}

void MDCommandBuffer::_commit() {
	MTL4::CommandBuffer *cb = finish();
	if (cb) {
		const MTL4::CommandBuffer *list[1] = { cb };
		queue->commit(list, 1);
	}
}

void MDCommandBuffer::pipeline_barrier(BitField<RDD::PipelineStageBits> p_src_stages,
		BitField<RDD::PipelineStageBits> p_dst_stages,
		VectorView<RDD::MemoryAccessBarrier> p_memory_barriers,
		VectorView<RDD::BufferBarrier> p_buffer_barriers,
		VectorView<RDD::TextureBarrier> p_texture_barriers,
		VectorView<RDD::AccelerationStructureBarrier> p_acceleration_structure_barriers) {
	// As on Metal 3: levels are ordered by the level fences (command_group_end).
	DEV_ASSERT(!(render.encoder || compute.encoder || blit.encoder || inline_render.encoder));
}

#pragma mark - Timestamp

void MDCommandBuffer::timestamp_write(QueryPool *p_pool, uint32_t p_index) {
	_close_encoder();
	// Encoders run concurrently in Metal 4, so a timestamp written by the command
	// buffer alone can be taken before the work recorded ahead of it is done. A
	// small compute encoder first waits for everything already on the queue, then
	// writes a precise timestamp: the same point in time the Metal 3 path samples
	// at its encoder boundary.
	MTL4::ComputeCommandEncoder *enc = command_buffer()->computeCommandEncoder();
	enc->barrierAfterQueueStages(MTL::StageAll, MTL::StageDispatch | MTL::StageBlit, MTL4::VisibilityOptionNone);
	enc->fillBuffer(p_pool->get_dummy(), NS::Range::Make(0, 4), 0);
	enc->writeTimestamp(MTL4::TimestampGranularityPrecise, p_pool->get_heap(), p_index);
	enc->endEncoding();
}

void MDCommandBuffer::_close_encoder() {
	switch (type) {
		case MDCommandBufferStateType::None:
			break;
		case MDCommandBufferStateType::Render:
			render_end_pass();
			break;
		case MDCommandBufferStateType::InlineRender:
			_end_inline_render();
			break;
		case MDCommandBufferStateType::Compute:
			_end_compute_dispatch();
			break;
		case MDCommandBufferStateType::Blit:
			_end_blit();
			break;
	}
}

#pragma mark - Pipelines

void MDCommandBuffer::bind_pipeline(RDD::PipelineID p_pipeline) {
	MDPipeline *p = (MDPipeline *)(p_pipeline.id);

	if (type == MDCommandBufferStateType::InlineRender) {
		_end_inline_render();
	} else if (type == MDCommandBufferStateType::Blit) {
		_end_blit();
	}

	if (p->type == MDPipelineType::Render) {
		DEV_ASSERT(type == MDCommandBufferStateType::Render);
		MDRenderPipeline *rp = (MDRenderPipeline *)p;

		if (!render.encoder) {
			ERR_FAIL_NULL_MSG(render.desc.get(), "Render pass descriptor is null.");
			// A pass with no attachments: the encoder waits for the pipeline's sample count.
			render.desc->setDefaultRasterSampleCount(static_cast<NS::UInteger>(rp->sample_count));
			render.encoder = NS::RetainPtr(command_buffer()->renderCommandEncoder(render.desc.get()));
			render.encoder_raster = MDRenderPipeline::RasterState();
			_fence_wait(render.encoder.get());
			render_table.invalidate();
			render.encoder->setArgumentTable(render_table.table.get(), device_driver->render_stages());
		}

		if (render.pipeline != rp) {
			if (render.pipeline && render.pipeline->shader != rp->shader) {
				render.dirty.clear_flag(RenderState::DIRTY_PUSH);
				push_constant_binding = MetalPushConstantBinding();
			}
			render.dirty.set_flag((RenderState::DirtyFlag)(RenderState::DIRTY_PIPELINE | RenderState::DIRTY_RASTER));
			render.mark_uniforms_dirty();
			render.pipeline = rp;
			render.raster_state = rp->raster_state;
		}
	} else if (p->type == MDPipelineType::Compute) {
		DEV_ASSERT(type == MDCommandBufferStateType::Compute);
		MDComputePipeline *cp = (MDComputePipeline *)p;
		if (compute.pipeline != cp) {
			if (compute.pipeline && compute.pipeline->shader != cp->shader) {
				compute.dirty.clear_flag(ComputeState::DIRTY_PUSH);
				push_constant_binding = MetalPushConstantBinding();
			}
			compute.dirty.set_flag(ComputeState::DIRTY_PIPELINE);
			compute.mark_uniforms_dirty();
			compute.pipeline = cp;
		}
	}
}

void MDCommandBuffer::mark_push_constants_dirty() {
	switch (type) {
		case MDCommandBufferStateType::Render:
			render.dirty.set_flag(RenderState::DirtyFlag::DIRTY_PUSH);
			break;
		case MDCommandBufferStateType::Compute:
			compute.dirty.set_flag(ComputeState::DirtyFlag::DIRTY_PUSH);
			break;
		default:
			break;
	}
}

void MDCommandBuffer::reset() {
	push_constant_binding = MetalPushConstantBinding();
	push_constant_data_len = 0;
	type = MDCommandBufferStateType::None;
}

#pragma mark - Encoders

MTL4::ComputeCommandEncoder *MDCommandBuffer::_ensure_blit_encoder() {
	switch (type) {
		case MDCommandBufferStateType::None:
			break;
		case MDCommandBufferStateType::Render:
			render_end_pass();
			break;
		case MDCommandBufferStateType::InlineRender:
			_end_inline_render();
			break;
		case MDCommandBufferStateType::Compute:
			_end_compute_dispatch();
			break;
		case MDCommandBufferStateType::Blit:
			return blit.encoder.get();
	}

	type = MDCommandBufferStateType::Blit;
	blit.encoder = NS::RetainPtr(command_buffer()->computeCommandEncoder());
	_fence_wait(blit.encoder.get());
	return blit.encoder.get();
}

MTL4::RenderCommandEncoder *MDCommandBuffer::_new_render_encoder(MTL4::RenderPassDescriptor *p_desc) {
	_close_encoder();
	MTL4::RenderCommandEncoder *enc = command_buffer()->renderCommandEncoder(p_desc);
	_fence_wait(enc);
	return enc;
}

void MDCommandBuffer::_set_inline_render_encoder(MTL4::RenderCommandEncoder *p_encoder) {
	DEV_ASSERT(p_encoder != nullptr);
	DEV_ASSERT(!render.encoder);
	DEV_ASSERT(!inline_render.encoder);
	type = MDCommandBufferStateType::InlineRender;
	inline_render.encoder = NS::RetainPtr(p_encoder);
}

void MDCommandBuffer::_end_inline_render() {
	DEV_ASSERT(type == MDCommandBufferStateType::InlineRender);
	_pop_active_encoder_labels();
	_fence_update(inline_render.encoder.get());
	inline_render.encoder->endEncoding();
	inline_render.reset();
	reset();
}

void MDCommandBuffer::_end_blit() {
	DEV_ASSERT(type == MDCommandBufferStateType::Blit);
	_pop_active_encoder_labels();
	_fence_update(blit.encoder.get());
	blit.encoder->endEncoding();
	blit.reset();
	reset();
}

void MDCommandBuffer::_end_compute_dispatch() {
	DEV_ASSERT(type == MDCommandBufferStateType::Compute);
	_pop_active_encoder_labels();
	_fence_update(compute.encoder.get());
	compute.end_encoding();
	compute.reset();
	reset();
}

#pragma mark - Transfer

void MDCommandBuffer::resolve_texture(RDD::TextureID p_src_texture, RDD::TextureLayout p_src_texture_layout, uint32_t p_src_layer, uint32_t p_src_mipmap, RDD::TextureID p_dst_texture, RDD::TextureLayout p_dst_texture_layout, uint32_t p_dst_layer, uint32_t p_dst_mipmap) {
	MTL::Texture *src_tex = rid::get<RDM::TextureInfo>(p_src_texture)->texture.get();
	MTL::Texture *dst_tex = rid::get<RDM::TextureInfo>(p_dst_texture)->texture.get();

	NS::SharedPtr<MTL4::RenderPassDescriptor> desc = NS::TransferPtr(MTL4::RenderPassDescriptor::alloc()->init());
	MTL::RenderPassColorAttachmentDescriptor *ca = desc->colorAttachments()->object(0);
	ca->setLoadAction(MTL::LoadActionLoad);
	ca->setStoreAction(MTL::StoreActionMultisampleResolve);
	ca->setTexture(src_tex);
	ca->setResolveTexture(dst_tex);
	ca->setLevel(p_src_mipmap);
	ca->setSlice(p_src_layer);
	ca->setResolveLevel(p_dst_mipmap);
	ca->setResolveSlice(p_dst_layer);
	MTL4::RenderCommandEncoder *enc = _new_render_encoder(desc.get());
	enc->setLabel(MTLSTR("Resolve Image"));
	_set_inline_render_encoder(enc);
}

// Clears one texture by empty render passes, over the given levels and layers.
template <typename F>
static void _clear_by_passes(MDCommandBuffer *p_cb, MTL4::RenderPassDescriptor *p_desc, MTL::Texture *p_tex, const RDD::TextureSubresourceRange &p_subresources, const MetalFeatures &p_features, F &&p_set_level_layer) {
	uint32_t mip_start = p_subresources.base_mipmap;
	uint32_t mip_end = mip_start + p_subresources.mipmap_count;
	NS::UInteger level_count = p_tex->mipmapLevelCount();
	bool is3D = p_tex->textureType() == MTL::TextureType3D;
	uint32_t layer_start = is3D ? 0 : p_subresources.base_layer;
	uint32_t layer_count = p_subresources.layer_count;
	bool all_layers = (p_features.layeredRendering && p_tex->sampleCount() == 1) || p_features.multisampleLayeredRendering;

	for (uint32_t mip = mip_start; mip < mip_end; mip++) {
		ERR_FAIL_INDEX_MSG(mip, level_count, "mip level out of range");
		if (is3D) {
			layer_count = _mip_size(p_tex, mip).depth;
		}
		uint32_t layer_end = layer_start + layer_count;
		if (all_layers) {
			p_set_level_layer(mip, layer_start, is3D);
			p_desc->setRenderTargetArrayLength(layer_count);
			p_cb->_clear_pass(p_desc, mip + 1 == mip_end);
		} else {
			for (uint32_t layer = layer_start; layer < layer_end; layer++) {
				p_set_level_layer(mip, layer, is3D);
				p_cb->_clear_pass(p_desc, mip + 1 == mip_end && layer + 1 == layer_end);
			}
		}
	}
}

void MDCommandBuffer::_clear_pass(MTL4::RenderPassDescriptor *p_desc, bool p_last) {
	MTL4::RenderCommandEncoder *enc = _new_render_encoder(p_desc);
	enc->setLabel(MTLSTR("Clear Image"));
	if (p_last) {
		_set_inline_render_encoder(enc);
	} else {
		_fence_update(enc);
		enc->endEncoding();
	}
}

void MDCommandBuffer::clear_color_texture(RDD::TextureID p_texture, RDD::TextureLayout p_texture_layout, const Color &p_color, const RDD::TextureSubresourceRange &p_subresources) {
	MTL::Texture *src_tex = rid::get<RDM::TextureInfo>(p_texture)->texture.get();
	if (src_tex->parentTexture()) {
		src_tex = src_tex->parentTexture();
	}
	PixelFormats &pf = device_driver->get_pixel_formats();
	if (pf.isDepthFormat(src_tex->pixelFormat()) || pf.isStencilFormat(src_tex->pixelFormat())) {
		ERR_FAIL_MSG("invalid: depth or stencil texture format");
	}
	if (!p_subresources.aspect.has_flag(RDD::TEXTURE_ASPECT_COLOR_BIT)) {
		return;
	}

	NS::SharedPtr<MTL4::RenderPassDescriptor> desc = NS::TransferPtr(MTL4::RenderPassDescriptor::alloc()->init());
	MTL::RenderPassColorAttachmentDescriptor *ca = desc->colorAttachments()->object(0);
	ca->setTexture(src_tex);
	ca->setLoadAction(MTL::LoadActionClear);
	ca->setStoreAction(MTL::StoreActionStore);
	ca->setClearColor(MTL::ClearColor(p_color.r, p_color.g, p_color.b, p_color.a));

	_clear_by_passes(this, desc.get(), src_tex, p_subresources, device_driver->get_device_properties().features, [&](uint32_t p_level, uint32_t p_layer, bool p_3d) {
		ca->setLevel(p_level);
		if (p_3d) {
			ca->setDepthPlane(p_layer);
		} else {
			ca->setSlice(p_layer);
		}
	});
}

void MDCommandBuffer::clear_depth_stencil_texture(RDD::TextureID p_texture, RDD::TextureLayout p_texture_layout, float p_depth, uint8_t p_stencil, const RDD::TextureSubresourceRange &p_subresources) {
	MTL::Texture *src_tex = rid::get<RDM::TextureInfo>(p_texture)->texture.get();
	if (src_tex->parentTexture()) {
		src_tex = src_tex->parentTexture();
	}
	PixelFormats &pf = device_driver->get_pixel_formats();
	bool is_depth_format = pf.isDepthFormat(src_tex->pixelFormat());
	bool is_stencil_format = pf.isStencilFormat(src_tex->pixelFormat());
	if (!is_depth_format && !is_stencil_format) {
		ERR_FAIL_MSG("invalid: color texture format");
	}
	bool clear_depth = is_depth_format && p_subresources.aspect.has_flag(RDD::TEXTURE_ASPECT_DEPTH_BIT);
	bool clear_stencil = is_stencil_format && p_subresources.aspect.has_flag(RDD::TEXTURE_ASPECT_STENCIL_BIT);
	if (!clear_depth && !clear_stencil) {
		return;
	}

	NS::SharedPtr<MTL4::RenderPassDescriptor> desc = NS::TransferPtr(MTL4::RenderPassDescriptor::alloc()->init());
	MTL::RenderPassDepthAttachmentDescriptor *da = desc->depthAttachment();
	MTL::RenderPassStencilAttachmentDescriptor *sa = desc->stencilAttachment();
	if (clear_depth) {
		da->setTexture(src_tex);
		da->setLoadAction(MTL::LoadActionClear);
		da->setStoreAction(MTL::StoreActionStore);
		da->setClearDepth(p_depth);
	}
	if (clear_stencil) {
		sa->setTexture(src_tex);
		sa->setLoadAction(MTL::LoadActionClear);
		sa->setStoreAction(MTL::StoreActionStore);
		sa->setClearStencil(p_stencil);
	}

	_clear_by_passes(this, desc.get(), src_tex, p_subresources, device_driver->get_device_properties().features, [&](uint32_t p_level, uint32_t p_layer, bool p_3d) {
		if (clear_depth) {
			da->setLevel(p_level);
			if (p_3d) {
				da->setDepthPlane(p_layer);
			} else {
				da->setSlice(p_layer);
			}
		}
		if (clear_stencil) {
			sa->setLevel(p_level);
			if (p_3d) {
				sa->setDepthPlane(p_layer);
			} else {
				sa->setSlice(p_layer);
			}
		}
	});
}

void MDCommandBuffer::clear_buffer(RDD::BufferID p_buffer, uint64_t p_offset, uint64_t p_size) {
	MTL4::ComputeCommandEncoder *enc = _ensure_blit_encoder();
	const RDM::BufferInfo *buffer = (const RDM::BufferInfo *)p_buffer.id;
	enc->fillBuffer(buffer->buffer.get(), NS::Range(p_offset, p_size), 0);
}

void MDCommandBuffer::copy_buffer(RDD::BufferID p_src_buffer, RDD::BufferID p_dst_buffer, VectorView<RDD::BufferCopyRegion> p_regions) {
	const RDM::BufferInfo *src = (const RDM::BufferInfo *)p_src_buffer.id;
	const RDM::BufferInfo *dst = (const RDM::BufferInfo *)p_dst_buffer.id;
	MTL4::ComputeCommandEncoder *enc = _ensure_blit_encoder();
	for (uint32_t i = 0; i < p_regions.size(); i++) {
		const RDD::BufferCopyRegion &region = p_regions[i];
		enc->copyFromBuffer(src->buffer.get(), region.src_offset, dst->buffer.get(), region.dst_offset, region.size);
	}
}

void MDCommandBuffer::copy_texture(RDD::TextureID p_src_texture, RDD::TextureID p_dst_texture, VectorView<RDD::TextureCopyRegion> p_regions) {
	MTL::Texture *src = rid::get<RDM::TextureInfo>(p_src_texture)->texture.get();
	MTL::Texture *dst = rid::get<RDM::TextureInfo>(p_dst_texture)->texture.get();

	MTL4::ComputeCommandEncoder *enc = _ensure_blit_encoder();
	PixelFormats &pf = device_driver->get_pixel_formats();

	MTL::PixelFormat src_fmt = src->pixelFormat();
	bool src_is_compressed = pf.getFormatType(src_fmt) == MTLFormatType::Compressed;
	MTL::PixelFormat dst_fmt = dst->pixelFormat();
	bool dst_is_compressed = pf.getFormatType(dst_fmt) == MTLFormatType::Compressed;

	if (src->sampleCount() != dst->sampleCount() || pf.getBytesPerBlock(src_fmt) != pf.getBytesPerBlock(dst_fmt)) {
		ERR_FAIL_MSG("Cannot copy between incompatible pixel formats, such as formats of different pixel sizes, or between images with different sample counts.");
	}
	if ((src_fmt != dst_fmt) && (src_is_compressed || dst_is_compressed)) {
		ERR_FAIL_MSG("not implemented: copy with intermediate buffer");
	}

	NS::SharedPtr<MTL::Texture> src_view;
	if (src_fmt != dst_fmt) {
		src_view = NS::TransferPtr(src->newTextureView(dst_fmt));
		src = src_view.get();
		// A view is a new resource: keep it alive until the buffer completes. Views share
		// their parent's allocation, which the residency set holds.
		retain_resource((CFTypeRef)src);
	}

	for (uint32_t i = 0; i < p_regions.size(); i++) {
		RDD::TextureCopyRegion region = p_regions[i];
		MTL::Size extent = MTLSizeFromVector3i(region.size);
		uint32_t src_level = region.src_subresources.mipmap;
		uint32_t src_base_layer = region.src_subresources.base_layer;
		MTL::Size src_extent = _mip_size(src, src_level);
		uint32_t dst_level = region.dst_subresources.mipmap;
		uint32_t dst_base_layer = region.dst_subresources.base_layer;
		MTL::Size dst_extent = _mip_size(dst, dst_level);

		if (src_extent == extent && dst_extent == extent) {
			enc->copyFromTexture(src, src_base_layer, src_level, dst, dst_base_layer, dst_level, region.src_subresources.layer_count, 1);
		} else {
			MTL::Origin src_origin = MTLOriginFromVector3i(region.src_offset);
			MTL::Size src_size = clampMTLSize(extent, src_origin, src_extent);
			uint32_t layer_count = 0;
			if ((src->textureType() == MTL::TextureType3D) != (dst->textureType() == MTL::TextureType3D)) {
				layer_count = extent.depth;
				src_size.depth = 1;
			} else {
				layer_count = region.src_subresources.layer_count;
			}
			MTL::Origin dst_origin = MTLOriginFromVector3i(region.dst_offset);

			for (uint32_t layer = 0; layer < layer_count; layer++) {
				if ((src->textureType() == MTL::TextureType3D) == (dst->textureType() == MTL::TextureType3D)) {
					enc->copyFromTexture(src, src_base_layer + layer, src_level, src_origin, src_size, dst, dst_base_layer + layer, dst_level, dst_origin);
				} else if (src->textureType() == MTL::TextureType3D) {
					enc->copyFromTexture(src, src_base_layer, src_level, MTL::Origin(src_origin.x, src_origin.y, src_origin.z + layer), src_size, dst, dst_base_layer + layer, dst_level, dst_origin);
				} else {
					enc->copyFromTexture(src, src_base_layer + layer, src_level, src_origin, src_size, dst, dst_base_layer, dst_level, MTL::Origin(dst_origin.x, dst_origin.y, dst_origin.z + layer));
				}
			}
		}
	}
}

void MDCommandBuffer::copy_buffer_to_texture(RDD::BufferID p_src_buffer, RDD::TextureID p_dst_texture, VectorView<RDD::BufferTextureCopyRegion> p_regions) {
	_copy_texture_buffer(CopySource::Buffer, p_dst_texture, p_src_buffer, p_regions);
}

void MDCommandBuffer::copy_texture_to_buffer(RDD::TextureID p_src_texture, RDD::BufferID p_dst_buffer, VectorView<RDD::BufferTextureCopyRegion> p_regions) {
	_copy_texture_buffer(CopySource::Texture, p_src_texture, p_dst_buffer, p_regions);
}

void MDCommandBuffer::_copy_texture_buffer(CopySource p_source, RDD::TextureID p_texture, RDD::BufferID p_buffer, VectorView<RDD::BufferTextureCopyRegion> p_regions) {
	const RDM::BufferInfo *buffer = (const RDM::BufferInfo *)p_buffer.id;
	MTL::Texture *texture = rid::get<RDM::TextureInfo>(p_texture)->texture.get();

	MTL4::ComputeCommandEncoder *enc = _ensure_blit_encoder();

	PixelFormats &pf = device_driver->get_pixel_formats();
	MTL::PixelFormat fmt = texture->pixelFormat();

	MTL::BlitOption options = MTL::BlitOptionNone;
	if (pf.isPVRTCFormat(fmt)) {
		options |= MTL::BlitOptionRowLinearPVRTC;
	}

	for (uint32_t i = 0; i < p_regions.size(); i++) {
		RDD::BufferTextureCopyRegion region = p_regions[i];

		uint32_t mip_level = region.texture_subresource.mipmap;
		MTL::Origin txt_origin = MTL::Origin(region.texture_offset.x, region.texture_offset.y, region.texture_offset.z);
		MTL::Size src_extent = _mip_size(texture, mip_level);
		MTL::Size txt_size = clampMTLSize(MTL::Size(region.texture_region_size.x, region.texture_region_size.y, region.texture_region_size.z), txt_origin, src_extent);

		uint32_t img_w = region.texture_region_size.x;
		uint32_t img_h = region.texture_region_size.y;
		NS::UInteger bytes_per_row = pf.getBytesPerRow(fmt, img_w);
		NS::UInteger bytes_per_img = pf.getBytesPerLayer(fmt, bytes_per_row, img_h);

		MTL::BlitOption blit_options = options;
		if (pf.isDepthFormat(fmt) && pf.isStencilFormat(fmt)) {
			if (region.texture_subresource.aspect == RDD::TEXTURE_ASPECT_DEPTH) {
				if (pf.getBytesPerTexel(fmt) != 4) {
					bytes_per_row -= img_w;
					bytes_per_img -= img_w * img_h;
				}
				blit_options |= MTL::BlitOptionDepthFromDepthStencil;
			} else if (region.texture_subresource.aspect == RDD::TEXTURE_ASPECT_STENCIL) {
				bytes_per_row = img_w;
				bytes_per_img = img_w * img_h;
				blit_options |= MTL::BlitOptionStencilFromDepthStencil;
			}
		}
		if (!isArrayTexture(texture->textureType())) {
			bytes_per_img = 0;
		}

		if (p_source == CopySource::Buffer) {
			enc->copyFromBuffer(buffer->buffer.get(), region.buffer_offset, bytes_per_row, bytes_per_img, txt_size, texture, region.texture_subresource.layer, mip_level, txt_origin, blit_options);
		} else {
			enc->copyFromTexture(texture, region.texture_subresource.layer, mip_level, txt_origin, txt_size, buffer->buffer.get(), region.buffer_offset, bytes_per_row, bytes_per_img, blit_options);
		}
	}
}

#pragma mark - Acceleration Structures

MTL4::ComputeCommandEncoder *MDCommandBuffer::_begin_acceleration_structure_encoder() {
	// Builds share the blit encoder: same encoder kind on Metal 4, and a level's commands are independent.
	return _ensure_blit_encoder();
}

void MDCommandBuffer::_end_acceleration_structure_encoder(MTL4::ComputeCommandEncoder *p_enc) {
}

static _FORCE_INLINE_ MTL4::BufferRange _range(MTL::Buffer *p_buffer, NS::UInteger p_offset, uint64_t p_length = UINT64_MAX) {
	if (p_buffer == nullptr) {
		return MTL4::BufferRange::Make(0, 0);
	}
	uint64_t length = p_length == UINT64_MAX ? p_buffer->length() - p_offset : p_length;
	return MTL4::BufferRange::Make(p_buffer->gpuAddress() + p_offset, length);
}

static bool _is_kind(NS::Object *p_object, const char *p_class) {
	return ((bool (*)(id, SEL, Class))objc_msgSend)((id)p_object, sel_registerName("isKindOfClass:"), objc_lookUpClass(p_class));
}

NS::SharedPtr<MTL4::AccelerationStructureDescriptor> MTL4::to_mtl4_descriptor(MTL::AccelerationStructureDescriptor *p_descriptor) {
	NS::Object *obj = (NS::Object *)p_descriptor;
	if (_is_kind(obj, "MTLInstanceAccelerationStructureDescriptor")) {
		MTL::InstanceAccelerationStructureDescriptor *src = (MTL::InstanceAccelerationStructureDescriptor *)p_descriptor;
		NS::SharedPtr<MTL4::InstanceAccelerationStructureDescriptor> d = NS::TransferPtr(MTL4::InstanceAccelerationStructureDescriptor::alloc()->init());
		d->setUsage(src->usage());
		d->setInstanceDescriptorType(src->instanceDescriptorType());
		d->setInstanceDescriptorStride(src->instanceDescriptorStride());
		d->setInstanceCount(src->instanceCount());
		d->setInstanceDescriptorBuffer(_range(src->instanceDescriptorBuffer(), src->instanceDescriptorBufferOffset(), uint64_t(src->instanceDescriptorStride()) * MAX(src->instanceCount(), (NS::UInteger)1)));
		return NS::SharedPtr<MTL4::AccelerationStructureDescriptor>(NS::RetainPtr((MTL4::AccelerationStructureDescriptor *)d.get()));
	}

	MTL::PrimitiveAccelerationStructureDescriptor *src = (MTL::PrimitiveAccelerationStructureDescriptor *)p_descriptor;
	NS::Array *geometries = src->geometryDescriptors();
	LocalVector<NS::Object *> out;
	out.reserve(geometries ? geometries->count() : 0);
	for (NS::UInteger i = 0; geometries && i < geometries->count(); i++) {
		NS::Object *g = geometries->object(i);
		if (_is_kind(g, "MTLAccelerationStructureBoundingBoxGeometryDescriptor")) {
			MTL::AccelerationStructureBoundingBoxGeometryDescriptor *b = (MTL::AccelerationStructureBoundingBoxGeometryDescriptor *)g;
			MTL4::AccelerationStructureBoundingBoxGeometryDescriptor *o = MTL4::AccelerationStructureBoundingBoxGeometryDescriptor::alloc()->init();
			o->setBoundingBoxBuffer(_range(b->boundingBoxBuffer(), b->boundingBoxBufferOffset(), uint64_t(b->boundingBoxStride()) * b->boundingBoxCount()));
			o->setBoundingBoxStride(b->boundingBoxStride());
			o->setBoundingBoxCount(b->boundingBoxCount());
			o->setOpaque(b->opaque());
			o->setAllowDuplicateIntersectionFunctionInvocation(b->allowDuplicateIntersectionFunctionInvocation());
			o->setIntersectionFunctionTableOffset(b->intersectionFunctionTableOffset());
			out.push_back(o);
			continue;
		}
		MTL::AccelerationStructureTriangleGeometryDescriptor *t = (MTL::AccelerationStructureTriangleGeometryDescriptor *)g;
		MTL4::AccelerationStructureTriangleGeometryDescriptor *o = MTL4::AccelerationStructureTriangleGeometryDescriptor::alloc()->init();
		o->setVertexBuffer(_range(t->vertexBuffer(), t->vertexBufferOffset()));
		o->setVertexStride(t->vertexStride());
		o->setVertexFormat(t->vertexFormat());
		if (t->indexBuffer()) {
			o->setIndexBuffer(_range(t->indexBuffer(), t->indexBufferOffset()));
			o->setIndexType(t->indexType());
		}
		o->setTriangleCount(t->triangleCount());
		if (t->transformationMatrixBuffer()) {
			o->setTransformationMatrixBuffer(_range(t->transformationMatrixBuffer(), t->transformationMatrixBufferOffset(), 48));
			o->setTransformationMatrixLayout(t->transformationMatrixLayout());
		}
		o->setOpaque(t->opaque());
		o->setAllowDuplicateIntersectionFunctionInvocation(t->allowDuplicateIntersectionFunctionInvocation());
		o->setIntersectionFunctionTableOffset(t->intersectionFunctionTableOffset());
		out.push_back(o);
	}
	NS::SharedPtr<MTL4::PrimitiveAccelerationStructureDescriptor> d = NS::TransferPtr(MTL4::PrimitiveAccelerationStructureDescriptor::alloc()->init());
	d->setUsage(src->usage());
	d->setGeometryDescriptors(NS::Array::array(out.ptr(), out.size()));
	for (NS::Object *o : out) {
		o->release();
	}
	return NS::SharedPtr<MTL4::AccelerationStructureDescriptor>(NS::RetainPtr((MTL4::AccelerationStructureDescriptor *)d.get()));
}

void MDCommandBuffer::build_acceleration_structure(MTL::AccelerationStructure *p_acceleration_structure, MTL::AccelerationStructureDescriptor *p_descriptor, MTL::Buffer *p_scratch, NS::UInteger p_scratch_offset, bool p_refit, MTL::Buffer *p_compacted_size) {
	NS::SharedPtr<MTL4::AccelerationStructureDescriptor> desc = to_mtl4_descriptor(p_descriptor);
	MTL4::ComputeCommandEncoder *enc = _begin_acceleration_structure_encoder();
	MTL4::BufferRange scratch = _range(p_scratch, p_scratch_offset);
	if (p_refit) {
		enc->refitAccelerationStructure(p_acceleration_structure, desc.get(), p_acceleration_structure, scratch);
	} else {
		enc->buildAccelerationStructure(p_acceleration_structure, desc.get(), scratch);
	}
	if (p_compacted_size) {
		// Unlike Metal 3, commands of an MTL4 encoder may overlap: order the size after the build.
		enc->barrierAfterEncoderStages(MTL::StageAccelerationStructure, MTL::StageAccelerationStructure, MTL4::VisibilityOptionDevice);
		enc->writeCompactedAccelerationStructureSize(p_acceleration_structure, _range(p_compacted_size, 0, sizeof(uint64_t)));
	}
	_end_acceleration_structure_encoder(enc);
}

void MDCommandBuffer::compact_acceleration_structure(MTL::AccelerationStructure *p_source, MTL::AccelerationStructure *p_destination) {
	MTL4::ComputeCommandEncoder *enc = _begin_acceleration_structure_encoder();
	enc->copyAndCompactAccelerationStructure(p_source, p_destination);
	_end_acceleration_structure_encoder(enc);
}

#pragma mark - Render Commands

void MDCommandBuffer::render_bind_uniform_sets(VectorView<RDD::UniformSetID> p_uniform_sets, RDD::ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);

	if (uint32_t new_size = p_first_set_index + p_set_count; render.uniform_sets.size() < new_size) {
		uint32_t s = render.uniform_sets.size();
		render.uniform_sets.resize(new_size);
		std::fill(&render.uniform_sets[s], render.uniform_sets.end().operator->(), nullptr);
	}

	const MDShader *shader = (const MDShader *)p_shader.id;
	DynamicOffsetLayout layout = shader->dynamic_offset_layout;

	for (uint32_t i = 0; i < p_set_count && render.dynamic_offsets != 0; i++) {
		uint32_t set_index = p_first_set_index + i;
		uint32_t count = layout.get_count(set_index);
		if (count > 0) {
			uint32_t shift = layout.get_offset_index_shift(set_index);
			uint32_t mask = ((1u << (count * 4u)) - 1u) << shift;
			render.dynamic_offsets &= ~mask;
		}
	}
	render.dynamic_offsets |= p_dynamic_offsets;

	for (size_t i = 0; i < p_set_count; ++i) {
		MDUniformSet *set = (MDUniformSet *)(p_uniform_sets[i].id);
		uint32_t index = p_first_set_index + i;
		if (render.uniform_sets[index] != set || layout.get_count(index) > 0) {
			render.dirty.set_flag(RenderState::DIRTY_UNIFORMS);
			render.uniform_set_mask |= 1ULL << index;
			render.uniform_sets[index] = set;
		}
	}
}

void MDCommandBuffer::render_clear_attachments(VectorView<RDD::AttachmentClear> p_attachment_clears, VectorView<Rect2i> p_rects) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);

	const MDSubpass &subpass = render.get_subpass();

	uint32_t vertex_count = p_rects.size() * 6 * subpass.view_count;
	simd::float4 *vertices = ALLOCA_ARRAY(simd::float4, vertex_count);
	simd::float4 clear_colors[ClearAttKey::ATTACHMENT_COUNT];

	Size2i size = render.frameBuffer->size;
	Rect2i render_area = render.clip_to_render_area({ { 0, 0 }, size });
	size = Size2i(render_area.position.x + render_area.size.width, render_area.position.y + render_area.size.height);
	_populate_vertices(vertices, size, p_rects);

	ClearAttKey key;
	key.sample_count = render.pass->get_sample_count();
	if (subpass.view_count > 1) {
		key.enable_layered_rendering();
	}

	float depth_value = 0;
	uint32_t stencil_value = 0;

	for (uint32_t i = 0; i < p_attachment_clears.size(); i++) {
		const RDD::AttachmentClear &attClear = p_attachment_clears[i];
		uint32_t attachment_index;
		if (attClear.aspect.has_flag(RDD::TEXTURE_ASPECT_COLOR_BIT)) {
			attachment_index = attClear.color_attachment;
		} else {
			attachment_index = subpass.depth_stencil_reference.attachment;
		}

		const MDAttachment &mda = render.pass->attachments[attachment_index];
		if (attClear.aspect.has_flag(RDD::TEXTURE_ASPECT_COLOR_BIT)) {
			key.set_color_format(attachment_index, mda.format);
			clear_colors[attachment_index] = simd_make_float4(attClear.value.color.r, attClear.value.color.g, attClear.value.color.b, attClear.value.color.a);
		}
		if (attClear.aspect.has_flag(RDD::TEXTURE_ASPECT_DEPTH_BIT)) {
			key.set_depth_format(mda.format);
			depth_value = attClear.value.depth;
		}
		if (attClear.aspect.has_flag(RDD::TEXTURE_ASPECT_STENCIL_BIT)) {
			key.set_stencil_format(mda.format);
			stencil_value = attClear.value.stencil;
		}
	}
	clear_colors[ClearAttKey::DEPTH_INDEX] = simd_make_float4(depth_value);

	MTL4::RenderCommandEncoder *enc = render.encoder.get();
	MDResourceCache &cache = device_driver->get_resource_cache();

	enc->pushDebugGroup(MTLSTR("ClearAttachments"));
	enc->setRenderPipelineState(cache.get_clear_render_pipeline_state(key, nullptr));

	MDRenderPipeline::RasterState clear_state = render.encoder_raster;
	clear_state.depth_stencil = cache.get_depth_stencil_state(key.is_depth_enabled(), key.is_stencil_enabled());
	clear_state.cull_mode = MTL::CullModeNone;
	clear_state.fill_mode = MTL::TriangleFillModeFill;
	clear_state.depth_bias = MDRenderPipeline::RasterState::DepthBias();
	clear_state.stencil.enabled = true;
	clear_state.stencil.front_reference = stencil_value;
	clear_state.stencil.back_reference = stencil_value;
	clear_state.apply(enc, render.encoder_raster);

	enc->setViewport(MTL::Viewport{ 0, 0, (double)size.width, (double)size.height, 0.0, 1.0 });
	enc->setScissorRect(MTL::ScissorRect{ 0, 0, (NS::UInteger)size.width, (NS::UInteger)size.height });

	// One table serves both stages: the colors in slot 0, the vertices in the attribute slot.
	render_table.set_address(_push_bytes(clear_colors, sizeof(clear_colors)), 0);
	render_table.set_address(_push_bytes(vertices, vertex_count * sizeof(vertices[0])), device_driver->get_metal_buffer_index_for_vertex_attribute_binding(VERT_CONTENT_BUFFER_INDEX));

	enc->drawPrimitives(MTL::PrimitiveTypeTriangle, (NS::UInteger)0, vertex_count);
	enc->popDebugGroup();

	render.dirty.set_flag((RenderState::DirtyFlag)(RenderState::DIRTY_PIPELINE | RenderState::DIRTY_RASTER | RenderState::DIRTY_PUSH));
	render_table.invalidate();
	render.mark_uniforms_dirty();
	render.mark_viewport_dirty();
	render.mark_scissors_dirty();
	render.mark_vertex_dirty();
}

void MDCommandBuffer::_render_set_dirty_state() {
	_render_bind_uniform_sets();

	if (render.dirty.has_flag(RenderState::DIRTY_PUSH) && push_constant_data_len > 0) {
		if (push_constant_binding.has(RDD::SHADER_STAGE_VERTEX) || push_constant_binding.has(RDD::SHADER_STAGE_FRAGMENT) ||
				push_constant_binding.has(RDD::SHADER_STAGE_TASK) || push_constant_binding.has(RDD::SHADER_STAGE_MESH)) {
			render_table.set_address(_push_bytes(push_constant_data, push_constant_data_len), push_constant_binding.get_binding());
		}
	}

	const MDSubpass &subpass = render.get_subpass();
	if (subpass.view_count > 1) {
		uint32_t view_range[2] = { 0, subpass.view_count };
		render_table.set_address(_push_bytes(view_range, sizeof(view_range)), VIEW_MASK_BUFFER_INDEX);
	}

	if (render.dirty.has_flag(RenderState::DIRTY_PIPELINE)) {
		render.encoder->setRenderPipelineState(render.pipeline->state.get());
	}

	if (render.dirty.has_flag(RenderState::DIRTY_VIEWPORT)) {
		render.encoder->setViewports(reinterpret_cast<const MTL::Viewport *>(render.viewports.ptr()), render.viewports.size());
	}

	if (render.dirty.has_flag(RenderState::DIRTY_RASTER)) {
		if (render.raster_state.blend.enabled && render.blend_constants.has_value()) {
			render.raster_state.blend.set_color(*render.blend_constants);
		}
		render.raster_state.apply(render.encoder.get(), render.encoder_raster);
	}

	if (render.dirty.has_flag(RenderState::DIRTY_SCISSOR) && !render.scissors.is_empty()) {
		size_t len = render.scissors.size();
		MTL::ScissorRect *rects = ALLOCA_ARRAY(MTL::ScissorRect, len);
		for (size_t i = 0; i < len; i++) {
			rects[i] = render.clip_to_render_area(render.scissors[i]);
		}
		render.encoder->setScissorRects(rects, len);
	}

	if (render.dirty.has_flag(RenderState::DIRTY_VERTEX)) {
		uint32_t count = render.vertex_addresses.size();
		if (count > 0) {
			uint32_t first = device_driver->get_metal_buffer_index_for_vertex_attribute_binding(count - 1);
			for (uint32_t i = 0; i < count; i++) {
				render_table.set_address(render.vertex_addresses[i], first + i);
			}
		}
	}

	render.dirty.clear();
}

void MDCommandBuffer::_render_bind_uniform_sets() {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	if (!render.dirty.has_flag(RenderState::DIRTY_UNIFORMS)) {
		return;
	}
	render.dirty.clear_flag(RenderState::DIRTY_UNIFORMS);
	uint64_t set_uniforms = render.uniform_set_mask;
	render.uniform_set_mask = 0;

	MDRenderShader *shader = render.pipeline->shader;
	const uint32_t dynamic_offsets = render.dynamic_offsets;

	while (set_uniforms != 0) {
		uint32_t index = (uint32_t)__builtin_ctzll(set_uniforms);
		set_uniforms &= (set_uniforms - 1);
		MDUniformSet *set = render.uniform_sets[index];
		if (set == nullptr || index >= (uint32_t)shader->sets.size()) {
			continue;
		}
		if (shader->uses_argument_buffers) {
			_bind_uniforms_argument_buffers(set, shader, render_table, index, dynamic_offsets);
		} else {
			_bind_uniforms_direct(set, shader, render_table, index, dynamic_offsets);
		}
	}
}

void MDCommandBuffer::render_begin_pass(RDD::RenderPassID p_render_pass, RDD::FramebufferID p_frameBuffer, RDD::CommandBufferType p_cmd_buffer_type, const Rect2i &p_rect, VectorView<RDD::RenderPassClearValue> p_clear_values) {
	DEV_ASSERT(command_buffer());
	end();

	MDRenderPass *pass = (MDRenderPass *)(p_render_pass.id);
	MDFrameBuffer *fb = (MDFrameBuffer *)(p_frameBuffer.id);

	type = MDCommandBufferStateType::Render;
	render.pass = pass;
	render.current_subpass = nullptr;
	render.render_area = p_rect;
	render.clear_values.resize(p_clear_values.size());
	for (uint32_t i = 0; i < p_clear_values.size(); i++) {
		render.clear_values[i] = p_clear_values[i];
	}
	render.is_rendering_entire_area = (p_rect.position == Point2i(0, 0)) && p_rect.size == fb->size;
	render.frameBuffer = fb;
	render_next_subpass();
}

void MDCommandBuffer::render_next_subpass() {
	DEV_ASSERT(command_buffer());

	MDSubpass *prev_subpass = render.current_subpass;
	if (prev_subpass != nullptr) {
		_end_render_pass();
		_fence_wait_current_level = true;
	}

	render.current_subpass = (prev_subpass == nullptr) ? &render.pass->subpasses[0] : prev_subpass + 1;

	const MDFrameBuffer &fb = *render.frameBuffer;
	const MDRenderPass &pass = *render.pass;
	const MDSubpass &subpass = render.get_subpass();

	NS::SharedPtr<MTL4::RenderPassDescriptor> desc = NS::TransferPtr(MTL4::RenderPassDescriptor::alloc()->init());
	if (subpass.view_count > 1) {
		desc->setRenderTargetArrayLength(subpass.view_count);
	}

	PixelFormats &pf = device_driver->get_pixel_formats();

	uint32_t attachmentCount = 0;
	for (uint32_t i = 0; i < subpass.color_references.size(); i++) {
		uint32_t idx = subpass.color_references[i].attachment;
		if (idx == RDD::AttachmentReference::UNUSED) {
			continue;
		}
		attachmentCount += 1;
		MTL::RenderPassColorAttachmentDescriptor *ca = desc->colorAttachments()->object(i);

		uint32_t resolveIdx = subpass.resolve_references.is_empty() ? RDD::AttachmentReference::UNUSED : subpass.resolve_references[i].attachment;
		bool has_resolve = resolveIdx != RDD::AttachmentReference::UNUSED;
		bool can_resolve = true;
		if (has_resolve) {
			MTL::Texture *resolve_tex = fb.get_texture(resolveIdx);
			can_resolve = flags::all(pf.getCapabilities(resolve_tex->pixelFormat()), kMTLFmtCapsResolve);
			if (can_resolve) {
				ca->setResolveTexture(resolve_tex);
			} else {
				CRASH_NOW_MSG("unimplemented: using a texture format that is not supported for resolve");
			}
		}

		const MDAttachment &attachment = pass.attachments[idx];
		MTL::Texture *tex = fb.get_texture(idx);
		ERR_FAIL_NULL_MSG(tex, "Frame buffer color texture is null.");
		if ((attachment.type & MDAttachmentType::Color)) {
			if (attachment.configureDescriptor(ca, pf, subpass, tex, render.is_rendering_entire_area, has_resolve, can_resolve, false)) {
				Color clearColor = render.clear_values[idx].color;
				ca->setClearColor(MTL::ClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a));
			}
		}
	}

	if (subpass.depth_stencil_reference.attachment != RDD::AttachmentReference::UNUSED) {
		attachmentCount += 1;
		uint32_t idx = subpass.depth_stencil_reference.attachment;
		const MDAttachment &attachment = pass.attachments[idx];
		MTL::Texture *tex = fb.get_texture(idx);
		ERR_FAIL_NULL_MSG(tex, "Frame buffer depth / stencil texture is null.");
		if (attachment.type & MDAttachmentType::Depth) {
			MTL::RenderPassDepthAttachmentDescriptor *da = desc->depthAttachment();
			uint32_t resolveIdx = subpass.depth_resolve_reference.attachment;
			bool has_resolve = resolveIdx != RDD::AttachmentReference::UNUSED;
			bool can_resolve = true;
			if (has_resolve) {
				MTL::Texture *resolve_tex = fb.get_texture(resolveIdx);
				can_resolve = flags::all(pf.getCapabilities(resolve_tex->pixelFormat()), kMTLFmtCapsResolve);
				if (can_resolve) {
					da->setResolveTexture(resolve_tex);
				} else {
					CRASH_NOW_MSG("unimplemented: using a texture format that is not supported for resolve");
				}
			}
			if (attachment.configureDescriptor(da, pf, subpass, tex, render.is_rendering_entire_area, has_resolve, can_resolve, false)) {
				da->setClearDepth(render.clear_values[idx].depth);
			}
		}
		if (attachment.type & MDAttachmentType::Stencil) {
			MTL::RenderPassStencilAttachmentDescriptor *sa = desc->stencilAttachment();
			if (attachment.configureDescriptor(sa, pf, subpass, tex, render.is_rendering_entire_area, false, false, true)) {
				sa->setClearStencil(render.clear_values[idx].stencil);
			}
		}
	}

	desc->setRasterizationRateMap(fb.rasterization_rate_map);
	desc->setRenderTargetWidth(MAX((NS::UInteger)MIN(render.render_area.position.x + render.render_area.size.width, fb.size.width), 1u));
	desc->setRenderTargetHeight(MAX((NS::UInteger)MIN(render.render_area.position.y + render.render_area.size.height, fb.size.height), 1u));

	if (attachmentCount == 0) {
		render.desc = desc;
	} else {
		render.encoder = NS::RetainPtr(command_buffer()->renderCommandEncoder(desc.get()));
		render.encoder_raster = MDRenderPipeline::RasterState();
		_fence_wait(render.encoder.get());
		render_table.invalidate();
		render.encoder->setArgumentTable(render_table.table.get(), device_driver->render_stages());

		if (!render.is_rendering_entire_area) {
			_render_clear_render_area();
		}
		render.dirty.set_flag(RenderState::DIRTY_ALL);
	}
}

void MDCommandBuffer::render_draw(uint32_t p_vertex_count, uint32_t p_instance_count, uint32_t p_base_vertex, uint32_t p_first_instance) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	ERR_FAIL_NULL_MSG(render.pipeline, "No pipeline set for render command buffer.");
	_render_set_dirty_state();
	const MDSubpass &subpass = render.get_subpass();
	if (subpass.view_count > 1) {
		p_instance_count *= subpass.view_count;
	}
	render.encoder->drawPrimitives(render.pipeline->raster_state.render_primitive, p_base_vertex, p_vertex_count, p_instance_count, p_first_instance);
}

void MDCommandBuffer::render_draw_mesh_tasks(uint32_t p_x, uint32_t p_y, uint32_t p_z) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	ERR_FAIL_NULL_MSG(render.pipeline, "No pipeline set for render command buffer.");
	const MDRenderShader *shader = render.pipeline->shader;
	ERR_FAIL_COND_MSG(shader == nullptr || !shader->mesh, "The bound pipeline has no mesh stage.");
	_render_set_dirty_state();
	render.encoder->drawMeshThreadgroups(MTL::Size(p_x, p_y, p_z), shader->task_threads, shader->mesh_threads);
}

void MDCommandBuffer::render_bind_vertex_buffers(uint32_t p_binding_count, const RDD::BufferID *p_buffers, const uint64_t *p_offsets, uint64_t p_dynamic_offsets) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	render.vertex_addresses.resize(p_binding_count);
	// Bindings are assigned in descending slot order, so the list is reversed.
	for (uint32_t i = 0; i < p_binding_count; i += 1) {
		const RDM::BufferInfo *buf_info = (const RDM::BufferInfo *)p_buffers[p_binding_count - i - 1].id;
		NS::UInteger dynamic_offset = 0;
		if (buf_info->is_dynamic()) {
			const MetalBufferDynamicInfo *dyn_buf = (const MetalBufferDynamicInfo *)buf_info;
			uint64_t frame_idx = p_dynamic_offsets & 0x3;
			p_dynamic_offsets >>= 2;
			dynamic_offset = frame_idx * dyn_buf->size_bytes;
		}
		render.vertex_addresses[i] = buf_info->buffer->gpuAddress() + dynamic_offset + p_offsets[p_binding_count - i - 1];
	}
	render.dirty.set_flag(RenderState::DIRTY_VERTEX);
}

void MDCommandBuffer::render_bind_index_buffer(RDD::BufferID p_buffer, RDD::IndexBufferFormat p_format, uint64_t p_offset) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	const RDM::BufferInfo *buffer = (const RDM::BufferInfo *)p_buffer.id;
	render.index_buffer = buffer->buffer.get();
	render.index_type = p_format == RDD::IndexBufferFormat::INDEX_BUFFER_FORMAT_UINT16 ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32;
	render.index_offset = p_offset;
}

void MDCommandBuffer::render_draw_indexed(uint32_t p_index_count, uint32_t p_instance_count, uint32_t p_first_index, int32_t p_vertex_offset, uint32_t p_first_instance) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	ERR_FAIL_NULL_MSG(render.pipeline, "No pipeline set for render command buffer.");
	_render_set_dirty_state();
	const MDSubpass &subpass = render.get_subpass();
	if (subpass.view_count > 1) {
		p_instance_count *= subpass.view_count;
	}
	uint32_t index_size = render.index_type == MTL::IndexTypeUInt16 ? sizeof(uint16_t) : sizeof(uint32_t);
	uint64_t offset = render.index_offset + uint64_t(p_first_index) * index_size;
	render.encoder->drawIndexedPrimitives(render.pipeline->raster_state.render_primitive, p_index_count, render.index_type, render.index_buffer->gpuAddress() + offset, render.index_buffer->length() - offset, p_instance_count, p_vertex_offset, p_first_instance);
}

void MDCommandBuffer::render_draw_indexed_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	ERR_FAIL_NULL_MSG(render.pipeline, "No pipeline set for render command buffer.");
	_render_set_dirty_state();
	const RDM::BufferInfo *indirect = (const RDM::BufferInfo *)p_indirect_buffer.id;
	uint64_t address = indirect->buffer->gpuAddress() + p_offset;
	uint64_t index_address = render.index_buffer->gpuAddress() + render.index_offset;
	uint64_t index_length = render.index_buffer->length() - render.index_offset;
	for (uint32_t i = 0; i < p_draw_count; i++) {
		render.encoder->drawIndexedPrimitives(render.pipeline->raster_state.render_primitive, render.index_type, index_address, index_length, address);
		address += p_stride;
	}
}

void MDCommandBuffer::render_draw_indexed_indirect_count(RDD::BufferID p_indirect_buffer, uint64_t p_offset, RDD::BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) {
	ERR_FAIL_MSG("not implemented");
}

void MDCommandBuffer::render_draw_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	ERR_FAIL_NULL_MSG(render.pipeline, "No pipeline set for render command buffer.");
	_render_set_dirty_state();
	const RDM::BufferInfo *indirect = (const RDM::BufferInfo *)p_indirect_buffer.id;
	uint64_t address = indirect->buffer->gpuAddress() + p_offset;
	for (uint32_t i = 0; i < p_draw_count; i++) {
		render.encoder->drawPrimitives(render.pipeline->raster_state.render_primitive, address);
		address += p_stride;
	}
}

void MDCommandBuffer::render_draw_indirect_count(RDD::BufferID p_indirect_buffer, uint64_t p_offset, RDD::BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) {
	ERR_FAIL_MSG("not implemented");
}

void MDCommandBuffer::render_end_pass() {
	DEV_ASSERT(type == MDCommandBufferStateType::Render);
	_pop_active_encoder_labels();
	_fence_update(render.encoder.get());
	render.end_encoding();
	render.reset();
	reset();
}

void MDCommandBuffer::RenderState::reset() {
	encoder_raster = MDRenderPipeline::RasterState();
	pass = nullptr;
	frameBuffer = nullptr;
	pipeline = nullptr;
	current_subpass = nullptr;
	render_area = {};
	is_rendering_entire_area = false;
	desc.reset();
	encoder.reset();
	index_buffer = nullptr;
	index_type = MTL::IndexTypeUInt16;
	dirty = DIRTY_NONE;
	uniform_sets.clear();
	dynamic_offsets = 0;
	uniform_set_mask = 0;
	clear_values.clear();
	viewports.clear();
	scissors.clear();
	blend_constants.reset();
	vertex_addresses.clear();
}

void MDCommandBuffer::RenderState::end_encoding() {
	if (!encoder) {
		return;
	}
	encoder->endEncoding();
	encoder.reset();
}

#pragma mark - Compute

void MDCommandBuffer::ComputeState::end_encoding() {
	if (!encoder) {
		return;
	}
	encoder->endEncoding();
	encoder.reset();
}

void MDCommandBuffer::ComputeState::reset() {
	pipeline = nullptr;
	encoder.reset();
	dirty = DIRTY_NONE;
	uniform_sets.clear();
	dynamic_offsets = 0;
	uniform_set_mask = 0;
}

void MDCommandBuffer::compute_begin_pass() {
	ERR_FAIL_COND_MSG(type == MDCommandBufferStateType::Render, "Compute pass cannot begin while a render pass is active.");
	if (type == MDCommandBufferStateType::InlineRender) {
		_end_inline_render();
	} else if (type == MDCommandBufferStateType::Blit) {
		_end_blit();
	}
	type = MDCommandBufferStateType::Compute;
	if (!compute.encoder) {
		compute.encoder = NS::RetainPtr(command_buffer()->computeCommandEncoder());
		_fence_wait(compute.encoder.get());
		compute_table.invalidate();
		compute.encoder->setArgumentTable(compute_table.table.get());
	}
}

void MDCommandBuffer::compute_end_pass() {
	if (type == MDCommandBufferStateType::Compute) {
		_end_compute_dispatch();
	}
}

void MDCommandBuffer::_compute_set_dirty_state() {
	if (compute.dirty.has_flag(ComputeState::DIRTY_PIPELINE)) {
		compute.encoder->setComputePipelineState(compute.pipeline->state.get());
	}
	_compute_bind_uniform_sets();
	if (compute.dirty.has_flag(ComputeState::DIRTY_PUSH) && push_constant_data_len > 0 && push_constant_binding.has(RDD::SHADER_STAGE_COMPUTE)) {
		compute_table.set_address(_push_bytes(push_constant_data, push_constant_data_len), push_constant_binding.get_binding());
	}
	compute.dirty.clear();
}

void MDCommandBuffer::_compute_bind_uniform_sets() {
	DEV_ASSERT(type == MDCommandBufferStateType::Compute);
	if (!compute.dirty.has_flag(ComputeState::DIRTY_UNIFORMS)) {
		return;
	}
	compute.dirty.clear_flag(ComputeState::DIRTY_UNIFORMS);
	uint64_t set_uniforms = compute.uniform_set_mask;
	compute.uniform_set_mask = 0;

	MDComputeShader *shader = compute.pipeline->shader;
	const uint32_t dynamic_offsets = compute.dynamic_offsets;

	while (set_uniforms != 0) {
		uint32_t index = (uint32_t)__builtin_ctzll(set_uniforms);
		set_uniforms &= (set_uniforms - 1);
		MDUniformSet *set = compute.uniform_sets[index];
		if (set == nullptr || index >= (uint32_t)shader->sets.size()) {
			continue;
		}
		if (shader->uses_argument_buffers) {
			if (shader->sets[index].active_stages.has_flag(RDD::SHADER_STAGE_COMPUTE_BIT)) {
				_bind_uniforms_argument_buffers(set, shader, compute_table, index, dynamic_offsets);
			}
		} else {
			_bind_uniforms_direct(set, shader, compute_table, index, dynamic_offsets);
		}
	}
}

void MDCommandBuffer::compute_bind_uniform_sets(VectorView<RDD::UniformSetID> p_uniform_sets, RDD::ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) {
	DEV_ASSERT(type == MDCommandBufferStateType::Compute);

	if (uint32_t new_size = p_first_set_index + p_set_count; compute.uniform_sets.size() < new_size) {
		uint32_t s = compute.uniform_sets.size();
		compute.uniform_sets.resize(new_size);
		std::fill(&compute.uniform_sets[s], compute.uniform_sets.end().operator->(), nullptr);
	}

	const MDShader *shader = (const MDShader *)p_shader.id;
	DynamicOffsetLayout layout = shader->dynamic_offset_layout;

	for (uint32_t i = 0; i < p_set_count && compute.dynamic_offsets != 0; i++) {
		uint32_t set_index = p_first_set_index + i;
		uint32_t count = layout.get_count(set_index);
		if (count > 0) {
			uint32_t shift = layout.get_offset_index_shift(set_index);
			uint32_t mask = ((1u << (count * 4u)) - 1u) << shift;
			compute.dynamic_offsets &= ~mask;
		}
	}
	compute.dynamic_offsets |= p_dynamic_offsets;

	for (size_t i = 0; i < p_set_count; ++i) {
		MDUniformSet *set = (MDUniformSet *)(p_uniform_sets[i].id);
		uint32_t index = p_first_set_index + i;
		if (compute.uniform_sets[index] != set || layout.get_count(index) > 0) {
			compute.dirty.set_flag(ComputeState::DIRTY_UNIFORMS);
			compute.uniform_set_mask |= 1ULL << index;
			compute.uniform_sets[index] = set;
		}
	}
}

void MDCommandBuffer::compute_dispatch(uint32_t p_x_groups, uint32_t p_y_groups, uint32_t p_z_groups) {
	DEV_ASSERT(type == MDCommandBufferStateType::Compute);
	_compute_set_dirty_state();
	compute.encoder->dispatchThreadgroups(MTL::Size(p_x_groups, p_y_groups, p_z_groups), compute.pipeline->compute_state.local);
}

void MDCommandBuffer::compute_dispatch_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset) {
	DEV_ASSERT(type == MDCommandBufferStateType::Compute);
	_compute_set_dirty_state();
	const RDM::BufferInfo *indirect = (const RDM::BufferInfo *)p_indirect_buffer.id;
	compute.encoder->dispatchThreadgroups(indirect->buffer->gpuAddress() + p_offset, compute.pipeline->compute_state.local);
}

#pragma mark - Uniform Sets

void MDCommandBuffer::_bind_uniforms_argument_buffers(MDUniformSet *p_set, MDShader *p_shader, MDArgumentTable &p_table, uint32_t p_set_index, uint32_t p_dynamic_offsets) {
	DEV_ASSERT(p_shader->uses_argument_buffers);
	const UniformSet &shader_set = p_shader->sets[p_set_index];

	if (!shader_set.dynamic_uniforms.is_empty()) {
		uint32_t buffer_size = p_set->arg_buffer_data.size();
		Alloc alloc = allocate_arg_buffer(buffer_size);
		memcpy(alloc.ptr, p_set->arg_buffer_data.ptr(), buffer_size);

		uint64_t *ptr = (uint64_t *)alloc.ptr;
		DynamicOffsetLayout layout = p_shader->dynamic_offset_layout;
		uint32_t dynamic_index = 0;
		for (uint32_t i : shader_set.dynamic_uniforms) {
			const RDD::BoundUniform &uniform = p_set->uniforms[i];
			const UniformInfo &ui = shader_set.uniforms[i];
			uint32_t shift = layout.get_offset_index_shift(p_set_index, dynamic_index);
			dynamic_index++;
			uint32_t frame_idx = (p_dynamic_offsets >> shift) & 0xf;
			const MetalBufferDynamicInfo *buf_info = (const MetalBufferDynamicInfo *)uniform.ids[0].id;
			*(uint64_t *)(ptr + ui.arg_buffer.buffer) = buf_info->buffer.get()->gpuAddress() + frame_idx * buf_info->size_bytes;
		}
		p_table.set_address(alloc.gpu_address, p_set_index);
	} else {
		p_table.set_address(p_set->arg_buffer.buffer->gpuAddress(), p_set_index);
	}
}

void MDCommandBuffer::_bind_uniforms_direct(MDUniformSet *p_set, MDShader *p_shader, MDArgumentTable &p_table, uint32_t p_set_index, uint32_t p_dynamic_offsets) {
	DEV_ASSERT(!p_shader->uses_argument_buffers);

	const UniformSet &set = p_shader->sets[p_set_index];
	DynamicOffsetLayout layout = p_shader->dynamic_offset_layout;
	uint32_t dynamic_index = 0;

	for (uint32_t i = 0; i < MIN(p_set->uniforms.size(), set.uniforms.size()); i++) {
		const RDD::BoundUniform &uniform = p_set->uniforms[i];
		const UniformInfo::Indexes &indexes = set.uniforms[i].slot;

		uint32_t frame_idx = 0;
		if (uniform.is_dynamic()) {
			uint32_t shift = layout.get_offset_index_shift(p_set_index, dynamic_index);
			dynamic_index++;
			frame_idx = (p_dynamic_offsets >> shift) & 0xf;
		}

		switch (uniform.type) {
			case RDD::UNIFORM_TYPE_SAMPLER: {
				for (uint32_t j = 0; j < uniform.ids.size(); j++) {
					p_table.set_sampler(rid::get<MTL::SamplerState>(uniform.ids[j]), indexes.sampler + j);
				}
			} break;
			case RDD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE: {
				uint32_t count = uniform.ids.size() / 2;
				for (uint32_t j = 0; j < count; j++) {
					p_table.set_sampler(rid::get<MTL::SamplerState>(uniform.ids[j * 2 + 0]), indexes.sampler + j);
					p_table.set_texture(rid::get<RDM::TextureInfo>(uniform.ids[j * 2 + 1])->texture.get(), indexes.texture + j);
				}
			} break;
			case RDD::UNIFORM_TYPE_TEXTURE:
			case RDD::UNIFORM_TYPE_INPUT_ATTACHMENT: {
				for (uint32_t j = 0; j < uniform.ids.size(); j++) {
					p_table.set_texture(rid::get<RDM::TextureInfo>(uniform.ids[j])->texture.get(), indexes.texture + j);
				}
			} break;
			case RDD::UNIFORM_TYPE_IMAGE: {
				for (uint32_t j = 0; j < uniform.ids.size(); j++) {
					MTL::Texture *obj = rid::get<RDM::TextureInfo>(uniform.ids[j])->texture.get();
					p_table.set_texture(obj, indexes.texture + j);
					if (indexes.buffer != UINT32_MAX) {
						// Emulated atomic image access.
						MTL::Texture *tex = obj->parentTexture() ? obj->parentTexture() : obj;
						p_table.set_address(tex->buffer() ? tex->buffer()->gpuAddress() : 0, indexes.buffer + j);
					}
				}
			} break;
			case RDD::UNIFORM_TYPE_TEXTURE_BUFFER: {
				ERR_PRINT("not implemented: UNIFORM_TYPE_TEXTURE_BUFFER");
			} break;
			case RDD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE_BUFFER: {
				ERR_PRINT("not implemented: UNIFORM_TYPE_SAMPLER_WITH_TEXTURE_BUFFER");
			} break;
			case RDD::UNIFORM_TYPE_IMAGE_BUFFER: {
				CRASH_NOW_MSG("not implemented: UNIFORM_TYPE_IMAGE_BUFFER");
			} break;
			case RDD::UNIFORM_TYPE_UNIFORM_BUFFER:
			case RDD::UNIFORM_TYPE_STORAGE_BUFFER: {
				const RDM::BufferInfo *buf_info = (const RDM::BufferInfo *)uniform.ids[0].id;
				p_table.set_address(buf_info->buffer->gpuAddress(), indexes.buffer);
			} break;
			case RDD::UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC:
			case RDD::UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC: {
				const MetalBufferDynamicInfo *buf_info = (const MetalBufferDynamicInfo *)uniform.ids[0].id;
				p_table.set_address(buf_info->buffer->gpuAddress() + frame_idx * buf_info->size_bytes, indexes.buffer);
			} break;
			case RDD::UNIFORM_TYPE_ACCELERATION_STRUCTURE: {
				const RDM::AccelerationStructureInfo *as = (const RDM::AccelerationStructureInfo *)uniform.ids[0].id;
				p_table.set_resource(as->acceleration_structure->gpuResourceID(), indexes.buffer);
			} break;
			default: {
				DEV_ASSERT(false);
			}
		}
	}
}

GODOT_CLANG_WARNING_POP
