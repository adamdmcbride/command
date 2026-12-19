// The Direct3D 12 back end (d3d12_backend.cpp) on a real device: WARP, Windows' own
// software adapter, so any Windows PC runs it, with or without a graphics card. Our
// list copies numbers through the GPU on the queue it was given, frame after frame;
// a compute queue is refused; all is let go. Windows only (compiled here with
// llvm-mingw; run it on a PC): upscale_d3d12_smoke.exe [--hardware]
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dxgi1_4.h>
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "../src/upscale.h"

static int checks = 0, failures = 0;
static void expect(bool ok, const std::string& what) {
	checks++;
	if (!ok) {
		failures++;
		std::printf("FAIL %s\n", what.c_str());
	}
}

static ID3D12Resource* buffer(ID3D12Device* device, D3D12_HEAP_TYPE heap, UINT64 size, D3D12_RESOURCE_STATES state) {
	D3D12_HEAP_PROPERTIES properties{};
	properties.Type = heap;
	D3D12_RESOURCE_DESC desc{};
	desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	desc.Width = size;
	desc.Height = 1;
	desc.DepthOrArraySize = 1;
	desc.MipLevels = 1;
	desc.SampleDesc.Count = 1;
	desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	ID3D12Resource* resource = nullptr;
	return SUCCEEDED(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&resource))) ? resource : nullptr;
}

int main(int argc, char** argv) {
	const bool hardware = argc > 1 && std::strcmp(argv[1], "--hardware") == 0;
	IDXGIFactory4* factory = nullptr;
	IDXGIAdapter* adapter = nullptr;
	ID3D12Device* device = nullptr;
	if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || (!hardware && FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)))) || FAILED(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
		std::printf("UPSCALE_D3D12_SMOKE_SKIPPED no Direct3D 12 device\n");
		return 0;
	}
	D3D12_COMMAND_QUEUE_DESC queue_desc{};
	queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
	ID3D12CommandQueue* queue = nullptr;
	expect(SUCCEEDED(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue))), "a queue");
	queue_desc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
	ID3D12CommandQueue* compute = nullptr;
	expect(SUCCEEDED(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&compute))), "a compute queue");

	upscale::Setup setup;
	setup.driver = "d3d12";
	setup.device = device;
	setup.queue = compute;
	expect(upscale::make_backend("d3d12")->open(setup).find("another kind") != std::string::npos, "a compute queue is refused");
	setup.queue = nullptr;
	expect(!upscale::make_backend("d3d12")->open(setup).empty(), "no queue, no list");
	setup.queue = queue;

	const UINT64 size = 4096;
	ID3D12Resource* upload = buffer(device, D3D12_HEAP_TYPE_UPLOAD, size, D3D12_RESOURCE_STATE_GENERIC_READ);
	ID3D12Resource* middle = buffer(device, D3D12_HEAP_TYPE_DEFAULT, size, D3D12_RESOURCE_STATE_COPY_DEST);
	ID3D12Resource* readback = buffer(device, D3D12_HEAP_TYPE_READBACK, size, D3D12_RESOURCE_STATE_COPY_DEST);
	expect(upload != nullptr && middle != nullptr && readback != nullptr, "buffers");
	{
		auto backend = upscale::make_backend("d3d12");
		expect(backend != nullptr && backend->open(setup).empty(), "the back end opens on the engine's queue");
		bool all = true;
		for (uint32_t frame = 0; frame < 12 && failures == 0; frame++) {
			uint32_t* in = nullptr;
			upload->Map(0, nullptr, reinterpret_cast<void**>(&in));
			for (uint32_t index = 0; index < size / 4; index++) {
				in[index] = frame * 100000u + index;
			}
			upload->Unmap(0, nullptr);
			void* list = nullptr;
			expect(backend->begin(&list).empty() && list != nullptr, "a list, frame " + std::to_string(frame));
			auto* commands = static_cast<ID3D12GraphicsCommandList*>(list);
			commands->CopyBufferRegion(middle, 0, upload, 0, size);
			D3D12_RESOURCE_BARRIER barrier{};
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			barrier.Transition.pResource = middle;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
			commands->ResourceBarrier(1, &barrier);
			commands->CopyBufferRegion(readback, 0, middle, 0, size);
			std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
			commands->ResourceBarrier(1, &barrier);
			expect(backend->submit().empty(), "handed over, frame " + std::to_string(frame));
			backend->wait();
			uint32_t* out = nullptr;
			D3D12_RANGE range{0, size_t(size)};
			readback->Map(0, &range, reinterpret_cast<void**>(&out));
			for (uint32_t index = 0; index < size / 4; index++) {
				all = all && out[index] == frame * 100000u + index;
			}
			D3D12_RANGE none{0, 0};
			readback->Unmap(0, &none);
		}
		expect(all, "what our lists did on the GPU is there, every frame");
		expect(device->GetDeviceRemovedReason() == S_OK, "the device lives");
	}
	for (IUnknown* one : {static_cast<IUnknown*>(upload), static_cast<IUnknown*>(middle), static_cast<IUnknown*>(readback), static_cast<IUnknown*>(compute), static_cast<IUnknown*>(queue)}) {
		if (one != nullptr) {
			one->Release();
		}
	}
	const ULONG left = device->Release();
	expect(left == 0, "all let go (" + std::to_string(left) + " left)");
	if (adapter != nullptr) {
		adapter->Release();
	}
	factory->Release();
	std::printf("UPSCALE_D3D12_SMOKE_%s checks=%d failures=%d adapter=%s\n", failures == 0 ? "PASS" : "FAIL", checks, failures, hardware ? "hardware" : "warp");
	return failures == 0 ? 0 : 1;
}
