/**************************************************************************/
/*  rendering_device_driver_metal4.cpp                                    */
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

#include "rendering_device_driver_metal4.h"

#include "core/os/os.h"
#include "drivers/metal/rendering_context_driver_metal.h"

GODOT_CLANG_WARNING_PUSH_AND_IGNORE("-Wunguarded-availability-new")

namespace MTL4 {

#pragma mark - Fence

Error RenderingDeviceDriverMetal::Fence::wait(uint32_t p_timeout_ms) {
	if (unlikely(value == 0)) {
		WARN_PRINT_ONCE("Never signaled fence.");
		return OK;
	}
	if (!event->waitUntilSignaledValue(value, p_timeout_ms)) {
#ifdef DEBUG_ENABLED
		ERR_PRINT("timeout waiting for fence");
#endif
		return ERR_TIMEOUT;
	}
	return OK;
}

#pragma mark - Constructor / Destructor

RenderingDeviceDriverMetal::RenderingDeviceDriverMetal(RenderingContextDriverMetal *p_context_driver) :
		::RenderingDeviceDriverMetal(p_context_driver) {
}

RenderingDeviceDriverMetal::~RenderingDeviceDriverMetal() {
	for (MDCommandBuffer *cb : command_buffers) {
		memdelete(cb);
	}
	for (MTL::Heap *heap : resident_heaps) {
		heap->release();
	}
	resident_heaps.clear();
}

#pragma mark - Initialization

Error RenderingDeviceDriverMetal::_create_device() {
	Error err = ::RenderingDeviceDriverMetal::_create_device();
	ERR_FAIL_COND_V(err, err);

	NS::SharedPtr<MTL4::CommandQueueDescriptor> queue_desc = NS::TransferPtr(MTL4::CommandQueueDescriptor::alloc()->init());
	queue_desc->setLabel(MTLSTR("Godot Main Command Queue (Metal 4)"));
	NS::Error *queue_error = nullptr;
	device_queue = NS::TransferPtr(device->newMTL4CommandQueue(queue_desc.get(), &queue_error));
	ERR_FAIL_NULL_V(device_queue.get(), ERR_CANT_CREATE);

	NS::SharedPtr<MTL::ResidencySetDescriptor> desc = NS::TransferPtr(MTL::ResidencySetDescriptor::alloc()->init());
	desc->setLabel(MTLSTR("Godot Resident Resources"));
	desc->setInitialCapacity(1024);
	NS::Error *error = nullptr;
	main_residency_set = NS::TransferPtr(device->newResidencySet(desc.get(), &error));
	ERR_FAIL_NULL_V_MSG(main_residency_set.get(), ERR_CANT_CREATE, "Metal 4: could not create the residency set.");
	device_queue->addResidencySet(main_residency_set.get());

	return OK;
}

void RenderingDeviceDriverMetal::_resolve_sync_mode() {
	// No hazard tracking exists in Metal 4.
	sync_mode = Barriers;
	base_hazard_tracking = MTL::ResourceHazardTrackingModeUntracked;
	timestamp_queries_supported = true;
}

Error RenderingDeviceDriverMetal::initialize(uint32_t p_device_index, uint32_t p_frame_count) {
	Error err = _initialize(p_device_index, p_frame_count);
	ERR_FAIL_COND_V(err, err);
	print_line("Metal 4 command model (GODOT_MTL_API=3 selects Metal 3).");
	return OK;
}

MTL4::Compiler *RenderingDeviceDriverMetal::get_mtl4_compiler() {
	if (!compiler) {
		NS::SharedPtr<MTL4::CompilerDescriptor> desc = NS::TransferPtr(MTL4::CompilerDescriptor::alloc()->init());
		NS::Error *error = nullptr;
		compiler = NS::TransferPtr(device->newCompiler(desc.get(), &error));
		ERR_FAIL_NULL_V_MSG(compiler.get(), nullptr, "Metal 4: could not create a compiler.");
	}
	return compiler.get();
}

#pragma mark - Residency

void RenderingDeviceDriverMetal::add_residency_set_to_main_queue(MTL::ResidencySet *p_set) {
	if (p_set) {
		device_queue->addResidencySet(p_set);
	}
}

void RenderingDeviceDriverMetal::remove_residency_set_to_main_queue(MTL::ResidencySet *p_set) {
	if (p_set) {
		device_queue->removeResidencySet(p_set);
	}
}

void RenderingDeviceDriverMetal::_sync_residency() {
	MutexLock lock(residency_mutex);
	if (allocator->get_heap_generation() != resident_heap_generation) {
		LocalVector<MTL::Heap *> heaps;
		resident_heap_generation = allocator->get_heaps(heaps);
		HashSet<MTL::Heap *> live;
		for (MTL::Heap *heap : heaps) {
			live.insert(heap);
			if (!resident_heaps.has(heap)) {
				heap->retain();
				resident_heaps.insert(heap);
				main_residency_set->addAllocation(heap);
			}
		}
		LocalVector<MTL::Heap *> gone;
		for (MTL::Heap *heap : resident_heaps) {
			if (!live.has(heap)) {
				gone.push_back(heap);
			}
		}
		for (MTL::Heap *heap : gone) {
			main_residency_set->removeAllocation(heap);
			resident_heaps.erase(heap);
		}
		main_residency_set->commit();
		for (MTL::Heap *heap : gone) {
			heap->release();
		}
		residency_dirty = false;
	} else if (residency_dirty) {
		main_residency_set->commit();
		residency_dirty = false;
	}
}

#pragma mark - Fences

RDD::FenceID RenderingDeviceDriverMetal::fence_create() {
	MTL::SharedEvent *event = device->newSharedEvent();
	ERR_FAIL_NULL_V_MSG(event, FenceID(), "Couldn't create Metal shared event.");
	return FenceID(memnew(Fence(NS::TransferPtr(event))));
}

Error RenderingDeviceDriverMetal::fence_wait(FenceID p_fence) {
	return ((Fence *)(p_fence.id))->wait(2000);
}

void RenderingDeviceDriverMetal::fence_free(FenceID p_fence) {
	memdelete((Fence *)(p_fence.id));
}

#pragma mark - Semaphores

RDD::SemaphoreID RenderingDeviceDriverMetal::semaphore_create() {
	return SemaphoreID(memnew(Semaphore(NS::TransferPtr(device->newEvent()))));
}

void RenderingDeviceDriverMetal::semaphore_free(SemaphoreID p_semaphore) {
	memdelete((Semaphore *)(p_semaphore.id));
}

#pragma mark - Command Queues

RDD::CommandQueueID RenderingDeviceDriverMetal::command_queue_create(CommandQueueFamilyID p_cmd_queue_family, bool p_identify_as_main_queue) {
	return CommandQueueID(1);
}

Error RenderingDeviceDriverMetal::command_queue_execute_and_present(CommandQueueID p_cmd_queue, VectorView<SemaphoreID> p_wait_sem, VectorView<CommandBufferID> p_cmd_buffers, VectorView<SemaphoreID> p_cmd_sem, FenceID p_cmd_fence, VectorView<SwapChainID> p_swap_chains) {
	uint32_t size = p_cmd_buffers.size();
	if (size == 0) {
		return OK;
	}

	_sync_residency();

	for (uint32_t i = 0; i < p_wait_sem.size(); i++) {
		Semaphore *sem = (Semaphore *)p_wait_sem[i].id;
		device_queue->wait(sem->event.get(), sem->value);
	}

	// Drawables rendered into by these buffers: the queue waits for each before the work.
	MTL::Drawable **drawables = ALLOCA_ARRAY(MTL::Drawable *, MAX(p_swap_chains.size(), 1u));
	RenderingContextDriverMetal::Surface **surfaces = ALLOCA_ARRAY(RenderingContextDriverMetal::Surface *, MAX(p_swap_chains.size(), 1u));
	for (uint32_t i = 0; i < p_swap_chains.size(); i++) {
		SwapChain *swap_chain = (SwapChain *)(p_swap_chains[i].id);
		surfaces[i] = (RenderingContextDriverMetal::Surface *)(swap_chain->surface);
		drawables[i] = surfaces[i]->next_drawable();
		if (drawables[i]) {
			device_queue->wait(drawables[i]);
		}
	}

	const MTL4::CommandBuffer **list = ALLOCA_ARRAY(const MTL4::CommandBuffer *, size);
	uint32_t count = 0;
	for (uint32_t i = 0; i < size; i++) {
		MDCommandBuffer *cmd_buffer = (MDCommandBuffer *)(p_cmd_buffers[i].id);
		MTL4::CommandBuffer *cb = cmd_buffer->finish();
		cmd_buffer->advance_sync_level();
		if (cb) {
			list[count++] = cb;
		}
	}
	if (count > 0) {
		device_queue->commit(list, count);
	}

	Fence *fence = (Fence *)(p_cmd_fence.id);
	if (fence != nullptr) {
		fence->value++;
		device_queue->signalEvent(fence->event.get(), fence->value);
	}

	for (uint32_t i = 0; i < p_swap_chains.size(); i++) {
		if (drawables[i]) {
			device_queue->signalDrawable(drawables[i]);
			if (surfaces[i]->vsync_mode != DisplayServerEnums::VSYNC_DISABLED) {
				drawables[i]->presentAfterMinimumDuration(surfaces[i]->present_minimum_duration);
			} else {
				drawables[i]->present();
			}
		}
	}

	for (uint32_t i = 0; i < p_cmd_sem.size(); i++) {
		Semaphore *sem = (Semaphore *)p_cmd_sem[i].id;
		sem->value++;
		device_queue->signalEvent(sem->event.get(), sem->value);
	}

	if (p_swap_chains.size() > 0) {
		MTL::CaptureScope *scope = device_scope.get();
		scope->endScope();
		scope->beginScope();
	}

	return OK;
}

void RenderingDeviceDriverMetal::command_queue_free(CommandQueueID p_cmd_queue) {
}

#pragma mark - Command Pools

RDD::CommandPoolID RenderingDeviceDriverMetal::command_pool_create(CommandQueueFamilyID p_cmd_queue_family, CommandBufferType p_cmd_buffer_type) {
	DEV_ASSERT(p_cmd_buffer_type == COMMAND_BUFFER_TYPE_PRIMARY);
	return CommandPoolID(p_cmd_queue_family.id);
}

bool RenderingDeviceDriverMetal::command_pool_reset(CommandPoolID p_cmd_pool) {
	return true;
}

void RenderingDeviceDriverMetal::command_pool_free(CommandPoolID p_cmd_pool) {
}

#pragma mark - Timestamp

RDD::QueryPoolID RenderingDeviceDriverMetal::timestamp_query_pool_create(uint32_t p_query_count) {
	if (timestamp_queries_supported) {
		if (QueryPool *pool = QueryPool::create(device, p_query_count)) {
			_residency_add(pool->get_dummy());
			return QueryPoolID(pool);
		}
		WARN_PRINT_ONCE("Metal 4: could not create a timestamp counter heap; GPU timestamps are unavailable.");
		timestamp_queries_supported = false;
	}
	return ::RenderingDeviceDriverMetal::timestamp_query_pool_create(p_query_count);
}

void RenderingDeviceDriverMetal::timestamp_query_pool_free(QueryPoolID p_pool_id) {
	if (!timestamp_queries_supported) {
		return ::RenderingDeviceDriverMetal::timestamp_query_pool_free(p_pool_id);
	}
	QueryPool *pool = (QueryPool *)(p_pool_id.id);
	_residency_remove(pool->get_dummy());
	memdelete(pool);
}

void RenderingDeviceDriverMetal::timestamp_query_pool_get_results(QueryPoolID p_pool_id, uint32_t p_query_count, uint64_t *r_results) {
	if (!timestamp_queries_supported) {
		return ::RenderingDeviceDriverMetal::timestamp_query_pool_get_results(p_pool_id, p_query_count, r_results);
	}
	((QueryPool *)(p_pool_id.id))->get_results(p_query_count, r_results);
}

uint64_t RenderingDeviceDriverMetal::timestamp_query_result_to_time(uint64_t p_result) {
	return p_result; // Converted to nanoseconds in get_results.
}

void RenderingDeviceDriverMetal::command_timestamp_write(CommandBufferID p_cmd_buffer, QueryPoolID p_pool_id, uint32_t p_index) {
	if (!timestamp_queries_supported) {
		return ::RenderingDeviceDriverMetal::command_timestamp_write(p_cmd_buffer, p_pool_id, p_index);
	}
	((MDCommandBuffer *)(p_cmd_buffer.id))->timestamp_write((QueryPool *)(p_pool_id.id), p_index);
}

#pragma mark - Command Buffers

RDD::CommandBufferID RenderingDeviceDriverMetal::command_buffer_create(CommandPoolID p_cmd_pool) {
	// Transfer workers record concurrently and are ordered by semaphores, so they use no level fences.
	MDLevelFences *level_fences = p_cmd_pool.id == COMMAND_QUEUE_FAMILY_GRAPHICS_BIT ? &main_level_fences : nullptr;
	MDCommandBuffer *obj = memnew(MDCommandBuffer(device_queue.get(), this, level_fences));
	command_buffers.push_back(obj);
	return CommandBufferID(obj);
}

} // namespace MTL4

GODOT_CLANG_WARNING_POP
