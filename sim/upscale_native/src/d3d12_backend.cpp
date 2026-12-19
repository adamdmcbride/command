// Command lists of our own on the engine's Direct3D 12 queue. Windows only.
// Compiled for Windows x86_64 and arm64 with llvm-mingw against mingw-w64's own headers;
// NOT RUN YET: tests/d3d12_smoke.cpp runs it on any Windows PC (WARP), see ups1b-STATUS.
#ifdef _WIN32
#include "upscale.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <windows.h>

#include <vector>

namespace upscale {

namespace {

template <class T>
void let_go(T*& one) {
	if (one != nullptr) {
		one->Release();
		one = nullptr;
	}
}

class D3D12 final : public Backend {
public:
	~D3D12() override {
		wait();
		let_go(list_);
		for (Slot& slot : slots_) {
			let_go(slot.allocator);
		}
		let_go(fence_);
		if (event_ != nullptr) {
			CloseHandle(event_);
		}
	}

	std::string open(const Setup& setup) override {
		device_ = static_cast<ID3D12Device*>(setup.device);
		queue_ = static_cast<ID3D12CommandQueue*>(setup.queue);
		if (device_ == nullptr || queue_ == nullptr) {
			return "the engine gives no Direct3D device";
		}
		const D3D12_COMMAND_LIST_TYPE type = queue_->GetDesc().Type;
		if (type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
			return "the engine's queue is of another kind";
		}
		slots_.resize(setup.frames + 1);
		for (Slot& slot : slots_) {
			if (FAILED(device_->CreateCommandAllocator(type, IID_PPV_ARGS(&slot.allocator)))) {
				return lost("no command allocator");
			}
		}
		if (FAILED(device_->CreateCommandList(0, type, slots_[0].allocator, nullptr, IID_PPV_ARGS(&list_))) || FAILED(list_->Close()) || FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) {
			return lost("no command list");
		}
		event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		return event_ != nullptr ? "" : "no event";
	}

	std::string begin(void** list) override {
		Slot& slot = slots_[at_];
		if (!until(slot.value) || FAILED(slot.allocator->Reset()) || FAILED(list_->Reset(slot.allocator, nullptr))) {
			return lost("no command list");
		}
		*list = list_;
		return {};
	}

	std::string submit() override {
		if (FAILED(list_->Close())) {
			return lost("its commands are not valid");
		}
		ID3D12CommandList* lists[] = {list_};
		queue_->ExecuteCommandLists(1, lists);
		slots_[at_].value = ++value_;
		at_ = (at_ + 1) % slots_.size();
		return FAILED(queue_->Signal(fence_, value_)) ? lost("no signal") : "";
	}

	void wait() override {
		if (fence_ != nullptr) {
			until(value_);
		}
	}

private:
	struct Slot {
		ID3D12CommandAllocator* allocator = nullptr;
		UINT64 value = 0;
	};

	bool until(UINT64 value) {
		if (fence_->GetCompletedValue() >= value) {
			return true;
		}
		return SUCCEEDED(fence_->SetEventOnCompletion(value, event_)) && WaitForSingleObject(event_, 2000) == WAIT_OBJECT_0;
	}

	std::string lost(const char* what) const { return device_ != nullptr && FAILED(device_->GetDeviceRemovedReason()) ? "device lost" : what; }

	ID3D12Device* device_ = nullptr;
	ID3D12CommandQueue* queue_ = nullptr;
	ID3D12GraphicsCommandList* list_ = nullptr;
	ID3D12Fence* fence_ = nullptr;
	HANDLE event_ = nullptr;
	std::vector<Slot> slots_;
	UINT64 value_ = 0;
	size_t at_ = 0;
};

}  // namespace

std::unique_ptr<Backend> make_d3d12() { return std::make_unique<D3D12>(); }

}  // namespace upscale
#endif
