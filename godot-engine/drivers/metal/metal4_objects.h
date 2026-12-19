/**************************************************************************/
/*  metal4_objects.h                                                      */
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

// The Metal 4 command model (MTL4CommandQueue, MTL4CommandBuffer with a command
// allocator, argument tables, residency sets, MTL4 encoders). Chosen per machine
// by RenderingContextDriverMetal: macOS 26 and a GPU in MTLGPUFamilyMetal4.
// It always runs in barriers mode: resources are made resident by the driver's
// residency set, and render graph levels are ordered by the level fences.

#include "drivers/metal/metal_objects_shared.h"
#include "drivers/metal/rendering_device_driver_metal.h"
#include "servers/rendering/rendering_device_driver.h"

#include <Metal/Metal.hpp>
#include <Metal/MTL4AccelerationStructure.hpp>

#include <initializer_list>
#include <optional>

namespace MTL4 {

using ::MDAttachment;
using ::MDAttachmentType;
using ::MDCommandBufferBase;
using ::MDCommandBufferStateType;
using ::MDFrameBuffer;
using ::MDRenderPass;
using ::MDRingBuffer;
using ::MDSubpass;
using ::RenderStateBase;

using ::DynamicOffsetLayout;
using ::MDComputePipeline;
using ::MDComputeShader;
using ::MDPipeline;
using ::MDPipelineType;
using ::MDRenderPipeline;
using ::MDRenderShader;
using ::MDShader;
using ::MDUniformSet;
using ::UniformInfo;
using ::UniformSet;

using RDM = ::RenderingDeviceDriverMetal;

// GPU timestamps in an MTL4 counter heap, resolved on the CPU.
class API_AVAILABLE(macos(26.0), ios(26.0), tvos(26.0), visionos(26.0)) QueryPool {
	NS::SharedPtr<MTL4::CounterHeap> heap;
	// A timestamp encoder needs one command of its own, or it may be elided with
	// its sample (as on the Metal 3 path); this is what it fills.
	NS::SharedPtr<MTL::Buffer> dummy;
	uint32_t count = 0;
	double ns_per_tick = 1.0;

	QueryPool() = default;

public:
	static QueryPool *create(MTL::Device *p_device, uint32_t p_count);

	MTL4::CounterHeap *get_heap() const { return heap.get(); }
	MTL::Buffer *get_dummy() const { return dummy.get(); }
	uint32_t get_count() const { return count; }
	void get_results(uint32_t p_count, uint64_t *r_results);
};

// One argument table per encoder kind. Bindings are captured by each draw or
// dispatch, so a table may be changed between them.
struct MDArgumentTable {
	NS::SharedPtr<MTL4::ArgumentTable> table;
	// Last values set, to skip redundant calls (0 = unset).
	LocalVector<uint64_t> buffers;
	LocalVector<uint64_t> textures;
	LocalVector<uint64_t> samplers;

	void create(MTL::Device *p_device, uint32_t p_max_buffers, uint32_t p_max_textures, uint32_t p_max_samplers, const char *p_label);
	void invalidate() {
		for (uint64_t &v : buffers) {
			v = 0;
		}
		for (uint64_t &v : textures) {
			v = 0;
		}
		for (uint64_t &v : samplers) {
			v = 0;
		}
	}
	_FORCE_INLINE_ void set_address(uint64_t p_address, uint32_t p_index) {
		if (p_index < buffers.size() && buffers[p_index] != p_address) {
			buffers[p_index] = p_address;
			table->setAddress(p_address, p_index);
		}
	}
	_FORCE_INLINE_ void set_resource(MTL::ResourceID p_id, uint32_t p_index) {
		// Acceleration structures: bound in a buffer slot by resource ID.
		uint64_t v = p_id._impl;
		if (p_index < buffers.size() && buffers[p_index] != v) {
			buffers[p_index] = v;
			table->setResource(p_id, p_index);
		}
	}
	_FORCE_INLINE_ void set_texture(MTL::Texture *p_texture, uint32_t p_index) {
		uint64_t v = p_texture ? p_texture->gpuResourceID()._impl : 0;
		if (p_index < textures.size() && textures[p_index] != v) {
			textures[p_index] = v;
			table->setTexture(MTL::ResourceID{ v }, p_index);
		}
	}
	_FORCE_INLINE_ void set_sampler(MTL::SamplerState *p_sampler, uint32_t p_index) {
		uint64_t v = p_sampler ? p_sampler->gpuResourceID()._impl : 0;
		if (p_index < samplers.size() && samplers[p_index] != v) {
			samplers[p_index] = v;
			table->setSamplerState(MTL::ResourceID{ v }, p_index);
		}
	}
};

class API_AVAILABLE(macos(26.0), ios(26.0), tvos(26.0), visionos(26.0)) MDCommandBuffer : public MDCommandBufferBase {
	friend class MDUniformSet;

	using Alloc = MDRingBuffer::Allocation;

	// Push constants, dynamic argument buffers and inline vertex data.
	MDRingBuffer _scratch;
	Alloc allocate_arg_buffer(uint32_t p_size) { return _scratch.allocate(p_size); }
	uint64_t _push_bytes(const void *p_data, uint32_t p_size);

	MTL4::CommandQueue *queue = nullptr;
	NS::SharedPtr<MTL4::CommandBuffer> commandBuffer;
	NS::SharedPtr<MTL4::CommandAllocator> command_allocator;
	bool state_begin = false;
	bool recording = false;

	MDArgumentTable render_table;
	MDArgumentTable compute_table;

	MTL4::CommandBuffer *command_buffer();

	void _fence_wait(MTL4::RenderCommandEncoder *p_enc);
	void _fence_wait(MTL4::ComputeCommandEncoder *p_enc);
	void _fence_update(MTL4::RenderCommandEncoder *p_enc);
	void _fence_update(MTL4::ComputeCommandEncoder *p_enc);

	void reset();

	void _end_compute_dispatch();
	void _end_inline_render();
	void _end_blit();
	void _close_encoder();
	MTL4::ComputeCommandEncoder *_begin_acceleration_structure_encoder();
	void _end_acceleration_structure_encoder(MTL4::ComputeCommandEncoder *p_enc);
	void _pop_active_encoder_labels();
	void _set_inline_render_encoder(MTL4::RenderCommandEncoder *p_encoder);
	MTL4::ComputeCommandEncoder *_ensure_blit_encoder();
	MTL4::RenderCommandEncoder *_new_render_encoder(MTL4::RenderPassDescriptor *p_desc);

public:
	/// One empty render pass of a texture clear; the last one stays open as the inline encoder.
	void _clear_pass(MTL4::RenderPassDescriptor *p_desc, bool p_last);

private:

	enum class CopySource {
		Buffer,
		Texture,
	};
	void _copy_texture_buffer(CopySource p_source, RDD::TextureID p_texture, RDD::BufferID p_buffer, VectorView<RDD::BufferTextureCopyRegion> p_regions);

	void _render_set_dirty_state();
	void _render_bind_uniform_sets();
	void _compute_set_dirty_state();
	void _compute_bind_uniform_sets();
	void _bind_uniforms_argument_buffers(MDUniformSet *p_set, MDShader *p_shader, MDArgumentTable &p_table, uint32_t p_set_index, uint32_t p_dynamic_offsets);
	void _bind_uniforms_direct(MDUniformSet *p_set, MDShader *p_shader, MDArgumentTable &p_table, uint32_t p_set_index, uint32_t p_dynamic_offsets);

protected:
	void mark_push_constants_dirty() override;
	RenderStateBase &get_render_state_base() override { return render; }
	uint32_t get_current_view_count() const override { return render.get_subpass().view_count; }
	MDRenderPass *get_render_pass() const override { return render.pass; }
	MDFrameBuffer *get_frame_buffer() const override { return render.frameBuffer; }
	const MDSubpass &get_current_subpass() const override { return render.get_subpass(); }
	LocalVector<RDD::RenderPassClearValue> &get_clear_values() override { return render.clear_values; }
	const Rect2i &get_render_area() const override { return render.render_area; }
	void end_render_encoding() override {
		_fence_update(render.encoder.get());
		render.end_encoding();
	}

public:
	struct RenderState : public RenderStateBase {
		MDRenderPass *pass = nullptr;
		MDFrameBuffer *frameBuffer = nullptr;
		MDRenderPipeline *pipeline = nullptr;
		LocalVector<RDD::RenderPassClearValue> clear_values;
		MDSubpass *current_subpass = nullptr;
		Rect2i render_area;
		bool is_rendering_entire_area = false;
		NS::SharedPtr<MTL4::RenderPassDescriptor> desc;
		NS::SharedPtr<MTL4::RenderCommandEncoder> encoder;
		MTL::Buffer *index_buffer = nullptr; // Owned by the RDD.
		MTL::IndexType index_type = MTL::IndexTypeUInt16;
		uint32_t index_offset = 0;
		LocalVector<uint64_t> vertex_addresses;

		LocalVector<MDUniformSet *> uniform_sets;
		uint32_t dynamic_offsets = 0;
		uint64_t uniform_set_mask = 0;

		MDRenderPipeline::RasterState encoder_raster;
		MDRenderPipeline::RasterState raster_state;

		_FORCE_INLINE_ void reset();
		void end_encoding();

		_ALWAYS_INLINE_ const MDSubpass &get_subpass() const {
			DEV_ASSERT(current_subpass != nullptr);
			return *current_subpass;
		}

		_FORCE_INLINE_ void mark_viewport_dirty() {
			if (!viewports.is_empty()) {
				dirty.set_flag(DirtyFlag::DIRTY_VIEWPORT);
			}
		}
		_FORCE_INLINE_ void mark_scissors_dirty() {
			if (!scissors.is_empty()) {
				dirty.set_flag(DirtyFlag::DIRTY_SCISSOR);
			}
		}
		_FORCE_INLINE_ void mark_vertex_dirty() {
			if (!vertex_addresses.is_empty()) {
				dirty.set_flag(DirtyFlag::DIRTY_VERTEX);
			}
		}
		_FORCE_INLINE_ void mark_uniforms_dirty() {
			if (uniform_sets.is_empty()) {
				return;
			}
			for (uint32_t i = 0; i < uniform_sets.size(); i++) {
				if (uniform_sets[i] != nullptr) {
					uniform_set_mask |= 1ULL << i;
				}
			}
			dirty.set_flag(DirtyFlag::DIRTY_UNIFORMS);
		}

		MTL::ScissorRect clip_to_render_area(MTL::ScissorRect p_rect) const {
			uint32_t raLeft = render_area.position.x;
			uint32_t raRight = raLeft + render_area.size.width;
			uint32_t raBottom = render_area.position.y;
			uint32_t raTop = raBottom + render_area.size.height;
			p_rect.x = CLAMP(p_rect.x, raLeft, MAX(raRight - 1, raLeft));
			p_rect.y = CLAMP(p_rect.y, raBottom, MAX(raTop - 1, raBottom));
			p_rect.width = MIN(p_rect.width, raRight - p_rect.x);
			p_rect.height = MIN(p_rect.height, raTop - p_rect.y);
			return p_rect;
		}
		Rect2i clip_to_render_area(Rect2i p_rect) const {
			int32_t raLeft = render_area.position.x;
			int32_t raRight = raLeft + render_area.size.width;
			int32_t raBottom = render_area.position.y;
			int32_t raTop = raBottom + render_area.size.height;
			p_rect.position.x = CLAMP(p_rect.position.x, raLeft, MAX(raRight - 1, raLeft));
			p_rect.position.y = CLAMP(p_rect.position.y, raBottom, MAX(raTop - 1, raBottom));
			p_rect.size.width = MIN(p_rect.size.width, raRight - p_rect.position.x);
			p_rect.size.height = MIN(p_rect.size.height, raTop - p_rect.position.y);
			return p_rect;
		}
	} render;

	struct ComputeState {
		MDComputePipeline *pipeline = nullptr;
		NS::SharedPtr<MTL4::ComputeCommandEncoder> encoder;
		// clang-format off
		enum DirtyFlag: uint16_t {
			DIRTY_NONE     = 0,
			DIRTY_PIPELINE = 1 << 0,
			DIRTY_UNIFORMS = 1 << 1,
			DIRTY_PUSH     = 1 << 2,
			DIRTY_ALL      = (1 << 3) - 1,
		};
		// clang-format on
		BitField<DirtyFlag> dirty = DIRTY_NONE;

		LocalVector<MDUniformSet *> uniform_sets;
		uint32_t dynamic_offsets = 0;
		uint64_t uniform_set_mask = 0;

		_FORCE_INLINE_ void reset();
		void end_encoding();

		_FORCE_INLINE_ void mark_uniforms_dirty() {
			if (uniform_sets.is_empty()) {
				return;
			}
			for (uint32_t i = 0; i < uniform_sets.size(); i++) {
				if (uniform_sets[i] != nullptr) {
					uniform_set_mask |= 1ULL << i;
				}
			}
			dirty.set_flag(DirtyFlag::DIRTY_UNIFORMS);
		}
	} compute;

	struct {
		NS::SharedPtr<MTL4::RenderCommandEncoder> encoder;
		_FORCE_INLINE_ void reset() { encoder.reset(); }
	} inline_render;

	// Blits run on an MTL4 compute encoder.
	struct {
		NS::SharedPtr<MTL4::ComputeCommandEncoder> encoder;
		_FORCE_INLINE_ void reset() { encoder.reset(); }
	} blit;

	_FORCE_INLINE_ MTL4::CommandBuffer *get_command_buffer() const { return commandBuffer.get(); }
	/// The command buffer, recording (begun if it was not): for passes encoded outside the driver, such as MetalFX.
	MTL4::CommandBuffer *recording_command_buffer() { return command_buffer(); }
	bool is_metal4() const override { return true; }
	_FORCE_INLINE_ bool is_recording() const { return recording; }
	/// Ends recording (endCommandBuffer) without committing; returns the buffer to commit, or nullptr if it recorded nothing.
	MTL4::CommandBuffer *finish();

	void _begin() override;
	void _commit() override;
	void _end() override;

	void bind_pipeline(RDD::PipelineID p_pipeline) override;

#pragma mark - Render Commands

	void render_bind_uniform_sets(VectorView<RDD::UniformSetID> p_uniform_sets, RDD::ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) override;
	void render_clear_attachments(VectorView<RDD::AttachmentClear> p_attachment_clears, VectorView<Rect2i> p_rects) override;
	void render_begin_pass(RDD::RenderPassID p_render_pass, RDD::FramebufferID p_frameBuffer, RDD::CommandBufferType p_cmd_buffer_type, const Rect2i &p_rect, VectorView<RDD::RenderPassClearValue> p_clear_values) override;
	void render_next_subpass() override;
	void render_draw(uint32_t p_vertex_count, uint32_t p_instance_count, uint32_t p_base_vertex, uint32_t p_first_instance) override;
	void render_draw_mesh_tasks(uint32_t p_x, uint32_t p_y, uint32_t p_z) override;
	void render_bind_vertex_buffers(uint32_t p_binding_count, const RDD::BufferID *p_buffers, const uint64_t *p_offsets, uint64_t p_dynamic_offsets) override;
	void render_bind_index_buffer(RDD::BufferID p_buffer, RDD::IndexBufferFormat p_format, uint64_t p_offset) override;
	void render_draw_indexed(uint32_t p_index_count, uint32_t p_instance_count, uint32_t p_first_index, int32_t p_vertex_offset, uint32_t p_first_instance) override;
	void render_draw_indexed_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) override;
	void render_draw_indexed_indirect_count(RDD::BufferID p_indirect_buffer, uint64_t p_offset, RDD::BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) override;
	void render_draw_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) override;
	void render_draw_indirect_count(RDD::BufferID p_indirect_buffer, uint64_t p_offset, RDD::BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) override;
	void render_end_pass() override;

#pragma mark - Compute Commands

	void compute_begin_pass() override;
	void compute_end_pass() override;
	void compute_bind_uniform_sets(VectorView<RDD::UniformSetID> p_uniform_sets, RDD::ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) override;
	void compute_dispatch(uint32_t p_x_groups, uint32_t p_y_groups, uint32_t p_z_groups) override;
	void compute_dispatch_indirect(RDD::BufferID p_indirect_buffer, uint64_t p_offset) override;

#pragma mark - Transfer

	void resolve_texture(RDD::TextureID p_src_texture, RDD::TextureLayout p_src_texture_layout, uint32_t p_src_layer, uint32_t p_src_mipmap, RDD::TextureID p_dst_texture, RDD::TextureLayout p_dst_texture_layout, uint32_t p_dst_layer, uint32_t p_dst_mipmap) override;
	void clear_color_texture(RDD::TextureID p_texture, RDD::TextureLayout p_texture_layout, const Color &p_color, const RDD::TextureSubresourceRange &p_subresources) override;
	void clear_depth_stencil_texture(RDD::TextureID p_texture, RDD::TextureLayout p_texture_layout, float p_depth, uint8_t p_stencil, const RDD::TextureSubresourceRange &p_subresources) override;
	void clear_buffer(RDD::BufferID p_buffer, uint64_t p_offset, uint64_t p_size) override;
	void copy_buffer(RDD::BufferID p_src_buffer, RDD::BufferID p_dst_buffer, VectorView<RDD::BufferCopyRegion> p_regions) override;
	void build_acceleration_structure(MTL::AccelerationStructure *p_acceleration_structure, MTL::AccelerationStructureDescriptor *p_descriptor, MTL::Buffer *p_scratch, NS::UInteger p_scratch_offset, bool p_refit, MTL::Buffer *p_compacted_size = nullptr) override;
	void compact_acceleration_structure(MTL::AccelerationStructure *p_source, MTL::AccelerationStructure *p_destination) override;
	void copy_texture(RDD::TextureID p_src_texture, RDD::TextureID p_dst_texture, VectorView<RDD::TextureCopyRegion> p_regions) override;
	void copy_buffer_to_texture(RDD::BufferID p_src_buffer, RDD::TextureID p_dst_texture, VectorView<RDD::BufferTextureCopyRegion> p_regions) override;
	void copy_texture_to_buffer(RDD::TextureID p_src_texture, RDD::BufferID p_dst_buffer, VectorView<RDD::BufferTextureCopyRegion> p_regions) override;

#pragma mark - Timestamp

	void timestamp_write(QueryPool *p_pool, uint32_t p_index);

#pragma mark - Synchronization

	void pipeline_barrier(BitField<RDD::PipelineStageBits> p_src_stages, BitField<RDD::PipelineStageBits> p_dst_stages, VectorView<RDD::MemoryAccessBarrier> p_memory_barriers, VectorView<RDD::BufferBarrier> p_buffer_barriers, VectorView<RDD::TextureBarrier> p_texture_barriers, VectorView<RDD::AccelerationStructureBarrier> p_acceleration_structure_barriers) override;

#pragma mark - Debugging

	void begin_label(const char *p_label_name, const Color &p_color) override;
	void end_label() override;

	MDCommandBuffer(MTL4::CommandQueue *p_queue, ::RenderingDeviceDriverMetal *p_device_driver, MDLevelFences *p_level_fences = nullptr);
	~MDCommandBuffer() override;
};

/// Translates a Metal 3 acceleration-structure descriptor (as the driver keeps
/// them) into its Metal 4 form, which names buffers by GPU address.
NS::SharedPtr<MTL4::AccelerationStructureDescriptor> to_mtl4_descriptor(MTL::AccelerationStructureDescriptor *p_descriptor) API_AVAILABLE(macos(26.0), ios(26.0), tvos(26.0), visionos(26.0));

} // namespace MTL4
