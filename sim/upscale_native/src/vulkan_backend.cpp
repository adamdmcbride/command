// Command buffers of our own on the engine's Vulkan queue.
#include "upscale.h"
#include "vulkan_minimal.h"

#include <type_traits>
#include <vector>

namespace upscale {

namespace {

using namespace vk_min;

class Vulkan final : public Backend {
public:
	~Vulkan() override {
		wait();
		for (Slot& slot : slots_) {
			if (slot.fence != 0) {
				destroy_fence_(device_, slot.fence, nullptr);
			}
		}
		if (pool_ != 0) {
			destroy_pool_(device_, pool_, nullptr);
		}
	}

	std::string open(const Setup& setup) override {
		device_ = setup.device;
		queue_ = setup.queue;
		const auto proc = reinterpret_cast<DeviceProc>(setup.device_proc);
		if (device_ == nullptr || queue_ == nullptr || proc == nullptr) {
			return "the engine gives no Vulkan device";
		}
		const auto take = [&](const char* name, auto& into) { return (into = reinterpret_cast<std::remove_reference_t<decltype(into)>>(proc(device_, name))) != nullptr; };
		int32_t (VKM_CALL * create_pool)(void*, const PoolInfo*, const void*, Handle*) = nullptr;
		int32_t (VKM_CALL * create_fence)(void*, const FenceInfo*, const void*, Handle*) = nullptr;
		int32_t (VKM_CALL * allocate)(void*, const AllocateInfo*, void**) = nullptr;
		if (!take("vkCreateCommandPool", create_pool) || !take("vkDestroyCommandPool", destroy_pool_) || !take("vkAllocateCommandBuffers", allocate) || !take("vkCreateFence", create_fence) || !take("vkDestroyFence", destroy_fence_) ||
				!take("vkWaitForFences", wait_) || !take("vkResetFences", reset_fences_) || !take("vkBeginCommandBuffer", begin_) || !take("vkEndCommandBuffer", end_) || !take("vkQueueSubmit", submit_) || !take("vkCmdPipelineBarrier", barrier_)) {
			return "its Vulkan lacks a command";
		}
		const PoolInfo pool{PoolInfoType, nullptr, ResetEach, setup.family};
		if (create_pool(device_, &pool, nullptr, &pool_) != Success) {
			return "no command pool";
		}
		slots_.resize(setup.frames + 1);
		for (Slot& slot : slots_) {
			const AllocateInfo list{AllocateInfoType, nullptr, pool_, 0, 1};
			const FenceInfo fence{FenceInfoType, nullptr, SignaledFence};
			if (allocate(device_, &list, &slot.list) != Success || create_fence(device_, &fence, nullptr, &slot.fence) != Success) {
				return "no command list";
			}
		}
		return {};
	}

	std::string begin(void** list) override {
		Slot& slot = slots_[at_];
		const BeginInfo info{BeginInfoType, nullptr, OneTime, nullptr};
		const int32_t waited = wait_(device_, 1, &slot.fence, 1, 2000000000ull);
		if (waited != Success || begin_(slot.list, &info) != Success) {
			return waited == DeviceLost ? "device lost" : "no command list";
		}
		// (after all that the engine handed over before, and before all that comes next)
		everything(slot.list);
		*list = slot.list;
		return {};
	}

	std::string submit() override {
		Slot& slot = slots_[at_];
		everything(slot.list);
		if (end_(slot.list) != Success) {
			return "its commands are not valid";
		}
		SubmitInfo info{};
		info.type = SubmitInfoType;
		info.lists = 1;
		info.list = &slot.list;
		reset_fences_(device_, 1, &slot.fence);
		const int32_t given = submit_(queue_, 1, &info, slot.fence);
		at_ = (at_ + 1) % slots_.size();
		return given == Success ? "" : given == DeviceLost ? "device lost" : "its commands were not taken";
	}

	void wait() override {
		for (Slot& slot : slots_) {
			if (slot.fence != 0) {
				wait_(device_, 1, &slot.fence, 1, 2000000000ull);
			}
		}
	}

private:
	struct Slot {
		void* list = nullptr;
		Handle fence = 0;
	};

	void everything(void* list) {
		const MemoryBarrier all{MemoryBarrierType, nullptr, MemoryRead | MemoryWrite, MemoryRead | MemoryWrite};
		barrier_(list, AllCommands, AllCommands, 0, 1, &all, 0, nullptr, 0, nullptr);
	}

	void* device_ = nullptr;
	void* queue_ = nullptr;
	Handle pool_ = 0;
	std::vector<Slot> slots_;
	size_t at_ = 0;
	void (VKM_CALL * destroy_pool_)(void*, Handle, const void*) = nullptr;
	void (VKM_CALL * destroy_fence_)(void*, Handle, const void*) = nullptr;
	int32_t (VKM_CALL * wait_)(void*, uint32_t, const Handle*, uint32_t, uint64_t) = nullptr;
	int32_t (VKM_CALL * reset_fences_)(void*, uint32_t, const Handle*) = nullptr;
	int32_t (VKM_CALL * begin_)(void*, const BeginInfo*) = nullptr;
	int32_t (VKM_CALL * end_)(void*) = nullptr;
	int32_t (VKM_CALL * submit_)(void*, uint32_t, const SubmitInfo*, Handle) = nullptr;
	void (VKM_CALL * barrier_)(void*, uint32_t, uint32_t, uint32_t, uint32_t, const MemoryBarrier*, uint32_t, const void*, uint32_t, const void*) = nullptr;
};

}  // namespace

std::unique_ptr<Backend> make_vulkan() { return std::make_unique<Vulkan>(); }

}  // namespace upscale
