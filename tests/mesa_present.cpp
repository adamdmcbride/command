// M5 Metal 4 pixel test. Run with the metal-cpp headers, Metal and Foundation.
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#include <Metal/Metal.hpp>
#include "../engine/mesa_present.h"
#include <cstdint>
#include <cstdio>
#include <vector>

static NS::String *name(const char *text) {
	return NS::String::string(text, NS::UTF8StringEncoding);
}

static bool check(MTL::Device *device, MTL::Library *shader, MTL::PixelFormat format, bool opaque) {
	constexpr unsigned w = 257, h = 127;
	std::vector<uint32_t> expected(w * h), actual(w * h);
	for (unsigned i = 0; i < w * h; ++i)
		expected[i] = i * 0x9e3779b9u;
	auto desc = MTL::TextureDescriptor::texture2DDescriptor(format, w, h, false);
	desc->setStorageMode(MTL::StorageModeShared);
	desc->setUsage(MTL::TextureUsageShaderRead);
	auto src = NS::TransferPtr(device->newTexture(desc));
	desc->setUsage(MTL::TextureUsageRenderTarget);
	auto dst = NS::TransferPtr(device->newTexture(desc));
	if (!src || !dst) return false;
	auto region = MTL::Region::Make2D(0, 0, w, h);
	src->replaceRegion(region, 0, expected.data(), w * sizeof(uint32_t));
	if (opaque)
		for (auto &pixel : expected) pixel |= 0xff000000u;

	auto vertex = NS::TransferPtr(shader->newFunction(name("present_vertex")));
	auto fragment = NS::TransferPtr(shader->newFunction(name(opaque ? "present_opaque" : "present_rgba")));
	auto pipeline = NS::TransferPtr(MTL::RenderPipelineDescriptor::alloc()->init());
	pipeline->setVertexFunction(vertex.get());
	pipeline->setFragmentFunction(fragment.get());
	pipeline->colorAttachments()->object(0)->setPixelFormat(format);
	NS::Error *error = nullptr;
	auto state = NS::TransferPtr(device->newRenderPipelineState(pipeline.get(), &error));
	if (!state) return false;

	const uint64_t id = src->gpuResourceID()._impl;
	auto args = NS::TransferPtr(device->newBuffer(&id, sizeof(id), MTL::ResourceStorageModeShared));
	auto td = NS::TransferPtr(MTL4::ArgumentTableDescriptor::alloc()->init());
	td->setMaxBufferBindCount(1);
	auto table = NS::TransferPtr(device->newArgumentTable(td.get(), &error));
	auto rd = NS::TransferPtr(MTL::ResidencySetDescriptor::alloc()->init());
	auto resources = NS::TransferPtr(device->newResidencySet(rd.get(), &error));
	auto queue = NS::TransferPtr(device->newMTL4CommandQueue());
	auto allocator = NS::TransferPtr(device->newCommandAllocator());
	auto commands = NS::TransferPtr(device->newCommandBuffer());
	auto done = NS::TransferPtr(device->newSharedEvent());
	if (!args || !table || !resources || !queue || !allocator || !commands || !done) return false;
	table->setAddress(args->gpuAddress(), 0);
	resources->addAllocation(src.get());
	resources->addAllocation(dst.get());
	resources->addAllocation(args.get());
	resources->commit();
	queue->addResidencySet(resources.get());
	commands->beginCommandBuffer(allocator.get());
	auto pass = NS::TransferPtr(MTL4::RenderPassDescriptor::alloc()->init());
	auto color = pass->colorAttachments()->object(0);
	color->setTexture(dst.get());
	color->setLoadAction(MTL::LoadActionDontCare);
	color->setStoreAction(MTL::StoreActionStore);
	auto encoder = commands->renderCommandEncoder(pass.get());
	if (!encoder) return false;
	encoder->setRenderPipelineState(state.get());
	encoder->setArgumentTable(table.get(), MTL::RenderStageFragment);
	encoder->setViewport(MTL::Viewport{0, 0, w, h, 0, 1});
	encoder->drawPrimitives(MTL::PrimitiveTypeTriangle, 0, 3);
	encoder->endEncoding();
	commands->endCommandBuffer();
	const MTL4::CommandBuffer *list[] = {commands.get()};
	queue->commit(list, 1);
	queue->signalEvent(done.get(), 1);
	if (!done->waitUntilSignaledValue(1, 5000)) return false;
	dst->getBytes(actual.data(), w * sizeof(uint32_t), region, 0);
	unsigned errors = 0;
	for (unsigned i = 0; i < w * h; ++i) errors += actual[i] != expected[i];
	std::printf("format=%lu opaque=%d pixels=%u different=%u\n", (unsigned long)format, opaque, w * h, errors);
	return errors == 0;
}

int main() {
	auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
	auto device = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
	if (!device) return 1;
	NS::Error *error = nullptr;
	auto lib = NS::TransferPtr(device->newLibrary(name(command_present_shader), nullptr, &error));
	if (!lib) {
		if (error) std::fprintf(stderr, "%s\n", error->localizedDescription()->utf8String());
		return 1;
	}
	for (auto format : {MTL::PixelFormatBGRA8Unorm, MTL::PixelFormatBGRA8Unorm_sRGB})
		for (bool opaque : {true, false})
			if (!check(device.get(), lib.get(), format, opaque)) return 1;
	return 0;
}
