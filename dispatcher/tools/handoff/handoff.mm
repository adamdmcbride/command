// What it costs on this Mac to hand a 1600 x 900 half-float picture from one drawing interface to another and back,
// against doing both steps where the picture is. Wall time from the first submit to the last finish, the middle of
// 200, a few seconds. dispatcher/tools/handoff/run.sh builds and runs it. docs/DISPATCHER.md, "Handing over".
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#define VK_USE_PLATFORM_METAL_EXT
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mach/mach_time.h>
#include <vector>

static const int W = 1600, H = 900, N = 200;

static double now() { static mach_timebase_info_data_t t; if (!t.denom) mach_timebase_info(&t); return mach_absolute_time() * (double)t.numer / t.denom / 1e6; }
static void die(const char *what) { printf("HANDOFF_FAILED %s\n", what); exit(1); }
#define VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { printf("%d ", r_); die(#x); } } while (0)

static double middle(std::function<void()> f, double *low = nullptr, double *high = nullptr) {
	std::vector<double> v;
	for (int i = 0; i < 20; i++) f();
	for (int i = 0; i < N; i++) { double t = now(); f(); v.push_back(now() - t); }
	std::sort(v.begin(), v.end());
	if (low) *low = v[N / 10];
	if (high) *high = v[N * 9 / 10];
	return v[N / 2];
}

int main() { @autoreleasepool {
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_2;
	VkExportMetalObjectCreateInfoEXT wants[3];
	VkExportMetalObjectTypeFlagBitsEXT kinds[3] = {VK_EXPORT_METAL_OBJECT_TYPE_METAL_DEVICE_BIT_EXT, VK_EXPORT_METAL_OBJECT_TYPE_METAL_TEXTURE_BIT_EXT, VK_EXPORT_METAL_OBJECT_TYPE_METAL_SHARED_EVENT_BIT_EXT};
	for (int i = 0; i < 3; i++) wants[i] = {VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT, nullptr, kinds[i]};
	VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &app; ici.pNext = &wants[0];
	VkInstance inst; VK(vkCreateInstance(&ici, nullptr, &inst));
	uint32_t n = 1; VkPhysicalDevice phys; VkResult pr = vkEnumeratePhysicalDevices(inst, &n, &phys); if ((pr != VK_SUCCESS && pr != VK_INCOMPLETE) || !n) die("no Vulkan device");
	float prio = 1; VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qci.queueCount = 1; qci.pQueuePriorities = &prio;
	const char *exts[] = {VK_EXT_METAL_OBJECTS_EXTENSION_NAME};
	VkPhysicalDeviceTimelineSemaphoreFeatures tf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES}; tf.timelineSemaphore = VK_TRUE;
	VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dci.pNext = &tf; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci; dci.enabledExtensionCount = 1; dci.ppEnabledExtensionNames = exts;
	VkDevice dev; VK(vkCreateDevice(phys, &dci, nullptr, &dev));
	VkQueue queue; vkGetDeviceQueue(dev, 0, 0, &queue);
	auto exportObjects = (PFN_vkExportMetalObjectsEXT)vkGetDeviceProcAddr(dev, "vkExportMetalObjectsEXT");
	if (!exportObjects) die("no VK_EXT_metal_objects");

	VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.pNext = &wants[1]; ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R16G16B16A16_SFLOAT; ii.extent = {W, H, 1}; ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
	ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	VkImage img; VK(vkCreateImage(dev, &ii, nullptr, &img));
	VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, img, &mr);
	VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
	uint32_t type = 0; while (!((mr.memoryTypeBits >> type) & 1) || !(mp.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) if (++type >= mp.memoryTypeCount) die("no memory");
	VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, type}; VkDeviceMemory mem; VK(vkAllocateMemory(dev, &mai, nullptr, &mem)); VK(vkBindImageMemory(dev, img, mem, 0));

	VkSemaphoreTypeCreateInfo stci{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO}; stci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE; stci.pNext = &wants[2];
	VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &stci}; VkSemaphore sem; VK(vkCreateSemaphore(dev, &sci, nullptr, &sem));
	VkExportMetalSharedEventInfoEXT xe{VK_STRUCTURE_TYPE_EXPORT_METAL_SHARED_EVENT_INFO_EXT}; xe.semaphore = sem;
	VkExportMetalTextureInfoEXT xt{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT, &xe}; xt.image = img; xt.plane = VK_IMAGE_ASPECT_COLOR_BIT;
	VkExportMetalDeviceInfoEXT xd{VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT, &xt};
	VkExportMetalObjectsInfoEXT xo{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT, &xd}; exportObjects(dev, &xo);
	id<MTLDevice> mtl = xd.mtlDevice; id<MTLTexture> tex = xt.mtlTexture; id<MTLSharedEvent> event = xe.mtlSharedEvent;
	if (!mtl || !tex || !event) die("the Vulkan driver gave no Metal objects");
	printf("HANDOFF_MACHINE %s, macOS %s, %d x %d half floats (%.1f MB)\n", mtl.name.UTF8String, NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String, W, H, W * H * 8 / 1048576.0);

	// one step of work, as Vulkan commands and as a Metal compute pass
	VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; VkCommandPool pool; VK(vkCreateCommandPool(dev, &pci, nullptr, &pool));
	VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer cb; VK(vkAllocateCommandBuffers(dev, &cai, &cb));
	VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT; VK(vkBeginCommandBuffer(cb, &bi));
	VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.newLayout = VK_IMAGE_LAYOUT_GENERAL; b.image = img; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
	VkClearColorValue grey{{0.25f, 0.5f, 0.75f, 1}}; vkCmdClearColorImage(cb, img, VK_IMAGE_LAYOUT_GENERAL, &grey, 1, &b.subresourceRange);
	VK(vkEndCommandBuffer(cb));

	NSError *err = nil;
	id<MTLLibrary> lib = [mtl newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal; kernel void k(texture2d<half, access::read_write> t [[texture(0)]], uint2 p [[thread_position_in_grid]]) { t.write(t.read(p) * 0.5h + 0.1h, p); }" options:nil error:&err];
	if (!lib) die(err.localizedDescription.UTF8String);
	id<MTLComputePipelineState> pipe = [mtl newComputePipelineStateWithFunction:[lib newFunctionWithName:@"k"] error:&err]; if (!pipe) die("pipeline");
	id<MTLCommandQueue> q = [mtl newCommandQueue], q2 = [mtl newCommandQueue];
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:W height:H mipmapped:NO]; td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite; td.storageMode = MTLStorageModePrivate;
	id<MTLTexture> mine = [mtl newTextureWithDescriptor:td];
	id<MTLBuffer> through = [mtl newBufferWithLength:W * H * 8 options:MTLResourceStorageModeShared], back = [mtl newBufferWithLength:W * H * 8 options:MTLResourceStorageModeShared];
	// (the picture as it is when the image is used for storage only may be written by neither's compression: the same one is used throughout)
	if (!(tex.usage & MTLTextureUsageShaderWrite)) die("the Vulkan image cannot be written by Metal");

	auto pass = [&](id<MTLCommandBuffer> c, id<MTLTexture> t) {
		id<MTLComputeCommandEncoder> e = [c computeCommandEncoder]; [e setComputePipelineState:pipe]; [e setTexture:t atIndex:0];
		[e dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]; [e endEncoding]; };
	uint64_t value = 0;
	auto vk = [&](uint64_t wait, uint64_t signal) {
		VkTimelineSemaphoreSubmitInfo ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO}; ti.waitSemaphoreValueCount = wait ? 1 : 0; ti.pWaitSemaphoreValues = &wait; ti.signalSemaphoreValueCount = 1; ti.pSignalSemaphoreValues = &signal;
		VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &ti}; si.waitSemaphoreCount = wait ? 1 : 0; si.pWaitSemaphores = &sem; si.pWaitDstStageMask = &st; si.commandBufferCount = 1; si.pCommandBuffers = &cb; si.signalSemaphoreCount = 1; si.pSignalSemaphores = &sem;
		VK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); };
	auto vk_wait = [&](uint64_t v) { VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO}; wi.semaphoreCount = 1; wi.pSemaphores = &sem; wi.pValues = &v; VK(vkWaitSemaphores(dev, &wi, 5000000000ull)); };

	struct { const char *name; std::function<void()> f; } tests[] = {
		{"metal, three passes in one command buffer", [&] { @autoreleasepool { id<MTLCommandBuffer> c = [q commandBuffer]; pass(c, mine); pass(c, mine); pass(c, mine); [c commit]; [c waitUntilCompleted]; } }},
		{"metal to a second Metal queue and back (as MetalFX or Metal 4 beside Godot)", [&] { @autoreleasepool {
			uint64_t a = value + 1, d = value + 2; value += 2;
			id<MTLCommandBuffer> c = [q commandBuffer]; pass(c, mine); [c encodeSignalEvent:event value:a]; [c commit];
			id<MTLCommandBuffer> e = [q2 commandBuffer]; [e encodeWaitForEvent:event value:a]; pass(e, mine); [e encodeSignalEvent:event value:d]; [e commit];
			id<MTLCommandBuffer> g = [q commandBuffer]; [g encodeWaitForEvent:event value:d]; pass(g, mine); [g commit]; [g waitUntilCompleted]; } }},
		{"metal through the processor's memory and back", [&] { @autoreleasepool {
			id<MTLCommandBuffer> c = [q commandBuffer]; pass(c, mine); id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
			[e copyFromTexture:mine sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1) toBuffer:through destinationOffset:0 destinationBytesPerRow:W * 8 destinationBytesPerImage:W * H * 8]; [e endEncoding]; [c commit]; [c waitUntilCompleted];
			memcpy(back.contents, through.contents, W * H * 8);
			id<MTLCommandBuffer> d = [q commandBuffer]; id<MTLBlitCommandEncoder> f = [d blitCommandEncoder];
			[f copyFromBuffer:back sourceOffset:0 sourceBytesPerRow:W * 8 sourceBytesPerImage:W * H * 8 sourceSize:MTLSizeMake(W, H, 1) toTexture:mine destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)]; [f endEncoding]; pass(d, mine); pass(d, mine); [d commit]; [d waitUntilCompleted]; } }},
		{"vulkan (MoltenVK), three submits", [&] { vk(0, value + 1); vk(value + 1, value + 2); vk(value + 2, value + 3); value += 3; vk_wait(value); }},
		{"vulkan (MoltenVK) to Metal and back, the same texture", [&] { @autoreleasepool {
			uint64_t v = value; value += 3; vk(0, v + 1);
			id<MTLCommandBuffer> c = [q commandBuffer]; [c encodeWaitForEvent:event value:v + 1]; pass(c, tex); [c encodeSignalEvent:event value:v + 2]; [c commit];
			vk(v + 2, v + 3); vk_wait(v + 3); } }},
	};
	double base = 0;
	for (int round = 1; round <= 2; round++) for (int i = 0; i < 5; i++) {
		double lo, hi, ms = middle(tests[i].f, &lo, &hi);
		if (i == 0 || i == 3) base = ms;
		printf("HANDOFF round %d  %6.3f ms (%.3f to %.3f)  %+.3f  %s\n", round, ms, lo, hi, ms - base, tests[i].name);
	}
	// what Metal wrote is what Vulkan's image holds
	id<MTLCommandBuffer> c = [q commandBuffer]; pass(c, tex); id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
	[e copyFromTexture:tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1) toBuffer:through destinationOffset:0 destinationBytesPerRow:W * 8 destinationBytesPerImage:W * H * 8]; [e endEncoding]; [c commit]; [c waitUntilCompleted];
	__fp16 *p = (__fp16 *)through.contents; bool ok = std::abs(p[0] - 0.225f) < 0.01f && std::abs(p[2] - 0.475f) < 0.01f;
	printf("HANDOFF_%s Metal read Vulkan's own pixels (%.3f %.3f %.3f)\n", ok ? "OK" : "FAILED", (float)p[0], (float)p[1], (float)p[2]);
	return ok ? 0 : 1;
} }
