// upbench: time one upscale compute shader on a Vulkan device and save its output.
// SPDX-License-Identifier: MIT
//   upbench run SHADER.spv IN(.bmp|.half) OUT_W OUT_H PASS(0 easu,1 rcas) TILE(16|8) ITERS OUT.half [SHARP]
//   upbench cmp REF.half TEST.half [DIFF.bmp]   max / mean error in 8-bit steps, PSNR
//   upbench bmp IN.half OUT.bmp
// The interface is Godot's fsr_upscale.glsl: set 0 binding 0 a linear clamped sampler2D,
// set 1 binding 0 an rgba16f storage image, a 32-byte push constant block.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

// Vulkan entry points, from the loader or (UPBENCH_ICD=path) straight from a driver, as the
// no-device compile checks on the build machine have no loader.
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkCreateInstance vkCreateInstance;
static PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers;
static PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets;
static PFN_vkAllocateMemory vkAllocateMemory;
static PFN_vkBeginCommandBuffer vkBeginCommandBuffer;
static PFN_vkBindBufferMemory vkBindBufferMemory;
static PFN_vkBindImageMemory vkBindImageMemory;
static PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets;
static PFN_vkCmdBindPipeline vkCmdBindPipeline;
static PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage;
static PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer;
static PFN_vkCmdDispatch vkCmdDispatch;
static PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier;
static PFN_vkCmdPushConstants vkCmdPushConstants;
static PFN_vkCmdResetQueryPool vkCmdResetQueryPool;
static PFN_vkCmdWriteTimestamp vkCmdWriteTimestamp;
static PFN_vkCreateBuffer vkCreateBuffer;
static PFN_vkCreateCommandPool vkCreateCommandPool;
static PFN_vkCreateComputePipelines vkCreateComputePipelines;
static PFN_vkCreateDescriptorPool vkCreateDescriptorPool;
static PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout;
static PFN_vkCreateDevice vkCreateDevice;
static PFN_vkCreateFence vkCreateFence;
static PFN_vkCreateImage vkCreateImage;
static PFN_vkCreateImageView vkCreateImageView;
static PFN_vkCreatePipelineLayout vkCreatePipelineLayout;
static PFN_vkCreateQueryPool vkCreateQueryPool;
static PFN_vkCreateSampler vkCreateSampler;
static PFN_vkCreateShaderModule vkCreateShaderModule;
static PFN_vkDeviceWaitIdle vkDeviceWaitIdle;
static PFN_vkEndCommandBuffer vkEndCommandBuffer;
static PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
static PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements;
static PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr;
static PFN_vkGetDeviceQueue vkGetDeviceQueue;
static PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements;
static PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
static PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
static PFN_vkGetPhysicalDeviceProperties2 vkGetPhysicalDeviceProperties2;
static PFN_vkGetQueryPoolResults vkGetQueryPoolResults;
static PFN_vkMapMemory vkMapMemory;
static PFN_vkQueueSubmit vkQueueSubmit;
static PFN_vkResetCommandBuffer vkResetCommandBuffer;
static PFN_vkResetFences vkResetFences;
static PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets;
static PFN_vkWaitForFences vkWaitForFences;
static void load_global() {
	const char *icd = getenv("UPBENCH_ICD");
	void *lib = dlopen(icd ? icd : "libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!lib) { fprintf(stderr, "dlopen: %s\n", dlerror()); exit(2); }
	gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, icd ? "vk_icdGetInstanceProcAddr" : "vkGetInstanceProcAddr");
	vkCreateInstance = (PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance");
}
static void load_instance(VkInstance i) {
	vkAllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)gipa(i, "vkAllocateCommandBuffers");
	vkAllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)gipa(i, "vkAllocateDescriptorSets");
	vkAllocateMemory = (PFN_vkAllocateMemory)gipa(i, "vkAllocateMemory");
	vkBeginCommandBuffer = (PFN_vkBeginCommandBuffer)gipa(i, "vkBeginCommandBuffer");
	vkBindBufferMemory = (PFN_vkBindBufferMemory)gipa(i, "vkBindBufferMemory");
	vkBindImageMemory = (PFN_vkBindImageMemory)gipa(i, "vkBindImageMemory");
	vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)gipa(i, "vkCmdBindDescriptorSets");
	vkCmdBindPipeline = (PFN_vkCmdBindPipeline)gipa(i, "vkCmdBindPipeline");
	vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)gipa(i, "vkCmdCopyBufferToImage");
	vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)gipa(i, "vkCmdCopyImageToBuffer");
	vkCmdDispatch = (PFN_vkCmdDispatch)gipa(i, "vkCmdDispatch");
	vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)gipa(i, "vkCmdPipelineBarrier");
	vkCmdPushConstants = (PFN_vkCmdPushConstants)gipa(i, "vkCmdPushConstants");
	vkCmdResetQueryPool = (PFN_vkCmdResetQueryPool)gipa(i, "vkCmdResetQueryPool");
	vkCmdWriteTimestamp = (PFN_vkCmdWriteTimestamp)gipa(i, "vkCmdWriteTimestamp");
	vkCreateBuffer = (PFN_vkCreateBuffer)gipa(i, "vkCreateBuffer");
	vkCreateCommandPool = (PFN_vkCreateCommandPool)gipa(i, "vkCreateCommandPool");
	vkCreateComputePipelines = (PFN_vkCreateComputePipelines)gipa(i, "vkCreateComputePipelines");
	vkCreateDescriptorPool = (PFN_vkCreateDescriptorPool)gipa(i, "vkCreateDescriptorPool");
	vkCreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)gipa(i, "vkCreateDescriptorSetLayout");
	vkCreateDevice = (PFN_vkCreateDevice)gipa(i, "vkCreateDevice");
	vkCreateFence = (PFN_vkCreateFence)gipa(i, "vkCreateFence");
	vkCreateImage = (PFN_vkCreateImage)gipa(i, "vkCreateImage");
	vkCreateImageView = (PFN_vkCreateImageView)gipa(i, "vkCreateImageView");
	vkCreatePipelineLayout = (PFN_vkCreatePipelineLayout)gipa(i, "vkCreatePipelineLayout");
	vkCreateQueryPool = (PFN_vkCreateQueryPool)gipa(i, "vkCreateQueryPool");
	vkCreateSampler = (PFN_vkCreateSampler)gipa(i, "vkCreateSampler");
	vkCreateShaderModule = (PFN_vkCreateShaderModule)gipa(i, "vkCreateShaderModule");
	vkDeviceWaitIdle = (PFN_vkDeviceWaitIdle)gipa(i, "vkDeviceWaitIdle");
	vkEndCommandBuffer = (PFN_vkEndCommandBuffer)gipa(i, "vkEndCommandBuffer");
	vkEnumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices)gipa(i, "vkEnumeratePhysicalDevices");
	vkGetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)gipa(i, "vkGetBufferMemoryRequirements");
	vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)gipa(i, "vkGetDeviceProcAddr");
	vkGetDeviceQueue = (PFN_vkGetDeviceQueue)gipa(i, "vkGetDeviceQueue");
	vkGetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)gipa(i, "vkGetImageMemoryRequirements");
	vkGetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(i, "vkGetPhysicalDeviceMemoryProperties");
	vkGetPhysicalDeviceProperties = (PFN_vkGetPhysicalDeviceProperties)gipa(i, "vkGetPhysicalDeviceProperties");
	vkGetPhysicalDeviceProperties2 = (PFN_vkGetPhysicalDeviceProperties2)gipa(i, "vkGetPhysicalDeviceProperties2");
	vkGetQueryPoolResults = (PFN_vkGetQueryPoolResults)gipa(i, "vkGetQueryPoolResults");
	vkMapMemory = (PFN_vkMapMemory)gipa(i, "vkMapMemory");
	vkQueueSubmit = (PFN_vkQueueSubmit)gipa(i, "vkQueueSubmit");
	vkResetCommandBuffer = (PFN_vkResetCommandBuffer)gipa(i, "vkResetCommandBuffer");
	vkResetFences = (PFN_vkResetFences)gipa(i, "vkResetFences");
	vkUpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)gipa(i, "vkUpdateDescriptorSets");
	vkWaitForFences = (PFN_vkWaitForFences)gipa(i, "vkWaitForFences");
}

#define CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%s:%d %s -> %d\n", __FILE__, __LINE__, #x, r_); exit(2); } } while (0)

static uint16_t to_half(float f) {
	uint32_t x; memcpy(&x, &f, 4);
	uint32_t s = (x >> 16) & 0x8000, e = (x >> 23) & 0xff, m = x & 0x7fffff;
	if (e == 0xff) return s | 0x7c00 | (m ? 0x200 : 0);
	int ne = int(e) - 127 + 15;
	if (ne >= 31) return s | 0x7c00;
	if (ne <= 0) {
		if (ne < -10) return s;
		m |= 0x800000; int sh = 14 - ne; uint32_t r = m >> sh; uint32_t rem = m & ((1u << sh) - 1), half = 1u << (sh - 1);
		if (rem > half || (rem == half && (r & 1))) r++;
		return s | r;
	}
	uint32_t r = (ne << 10) | (m >> 13); uint32_t rem = m & 0x1fff;
	if (rem > 0x1000 || (rem == 0x1000 && (r & 1))) r++;
	return s | r;
}
static float from_half(uint16_t h) {
	uint32_t s = (h & 0x8000) << 16, e = (h >> 10) & 0x1f, m = h & 0x3ff, x;
	if (e == 0) { if (!m) x = s; else { e = 1; while (!(m & 0x400)) { m <<= 1; e--; } m &= 0x3ff; x = s | ((e + 112) << 23) | (m << 13); } }
	else if (e == 31) x = s | 0x7f800000 | (m << 13);
	else x = s | ((e + 112) << 23) | (m << 13);
	float f; memcpy(&f, &x, 4); return f;
}

struct Picture { uint32_t w = 0, h = 0; std::vector<uint16_t> px; }; // RGBA half

static std::vector<uint8_t> slurp(const char *p) {
	std::ifstream f(p, std::ios::binary); if (!f) { fprintf(stderr, "cannot read %s\n", p); exit(2); }
	return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}
static Picture load(const char *p) {
	auto d = slurp(p); Picture pic; std::string s(p);
	if (s.size() > 4 && s.substr(s.size() - 4) == ".bmp") {
		uint32_t off, bpp; int32_t w, h; memcpy(&off, &d[10], 4); memcpy(&w, &d[18], 4); memcpy(&h, &d[22], 4); bpp = d[28] | (d[29] << 8);
		bool flip = h > 0; h = std::abs(h); pic.w = w; pic.h = h; pic.px.resize(size_t(w) * h * 4);
		uint32_t stride = ((w * bpp / 8) + 3) & ~3u;
		for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
			const uint8_t *q = &d[off + size_t(flip ? h - 1 - y : y) * stride + x * (bpp / 8)];
			uint16_t *o = &pic.px[(size_t(y) * w + x) * 4];
			o[0] = to_half(q[2] / 255.f); o[1] = to_half(q[1] / 255.f); o[2] = to_half(q[0] / 255.f); o[3] = to_half(1.f);
		}
		return pic;
	}
	memcpy(&pic.w, &d[0], 4); memcpy(&pic.h, &d[4], 4); pic.px.resize(size_t(pic.w) * pic.h * 4);
	memcpy(pic.px.data(), &d[8], pic.px.size() * 2); return pic;
}
static void save(const char *p, const Picture &pic) {
	FILE *f = fopen(p, "wb"); fwrite(&pic.w, 4, 1, f); fwrite(&pic.h, 4, 1, f); fwrite(pic.px.data(), 2, pic.px.size(), f); fclose(f);
}
static void save_bmp(const char *p, uint32_t w, uint32_t h, const std::vector<uint8_t> &rgb) {
	uint32_t stride = (w * 3 + 3) & ~3u, size = 54 + stride * h; std::vector<uint8_t> d(size, 0);
	d[0] = 'B'; d[1] = 'M'; memcpy(&d[2], &size, 4); uint32_t off = 54, hs = 40; memcpy(&d[10], &off, 4); memcpy(&d[14], &hs, 4);
	int32_t iw = w, ih = h; memcpy(&d[18], &iw, 4); memcpy(&d[22], &ih, 4); d[26] = 1; d[28] = 24;
	for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
		const uint8_t *q = &rgb[(size_t(y) * w + x) * 3]; uint8_t *o = &d[54 + size_t(h - 1 - y) * stride + x * 3];
		o[0] = q[2]; o[1] = q[1]; o[2] = q[0];
	}
	FILE *f = fopen(p, "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f);
}
static uint8_t byte_of(uint16_t h) { float v = std::clamp(from_half(h), 0.f, 1.f); return uint8_t(std::lround(v * 255.f)); }

static int cmp(int argc, char **argv) {
	Picture a = load(argv[2]), b = load(argv[3]);
	if (a.w != b.w || a.h != b.h) { fprintf(stderr, "size differs\n"); return 2; }
	double sum = 0, sq = 0, maxe = 0; size_t over1 = 0, over2 = 0, n = 0, maxbyte = 0, bytes_diff = 0, worst = 0;
	std::vector<uint8_t> diff(size_t(a.w) * a.h * 3);
	for (size_t i = 0; i < size_t(a.w) * a.h; ++i) {
		double pe = 0;
		for (int c = 0; c < 3; ++c) {
			double fa = std::clamp(from_half(a.px[i * 4 + c]), 0.f, 1.f), fb = std::clamp(from_half(b.px[i * 4 + c]), 0.f, 1.f);
			double e = std::fabs(fa - fb) * 255.0; sum += e; sq += e * e; if (e > maxe) { maxe = e; worst = i; } pe = std::max(pe, e); ++n;
			size_t bd = size_t(std::abs(int(byte_of(a.px[i * 4 + c])) - int(byte_of(b.px[i * 4 + c]))));
			maxbyte = std::max(maxbyte, bd); bytes_diff += bd != 0;
			diff[i * 3 + c] = uint8_t(std::min(255.0, e * 32.0));
		}
		over1 += pe > 1.0; over2 += pe > 2.0;
	}
	double mse = sq / n, psnr = mse > 0 ? 10 * std::log10(255.0 * 255.0 / mse) : INFINITY;
	printf("CMP max=%.3f mean=%.4f psnr=%.2f px_over1=%zu px_over2=%zu bytes_differ=%zu/%zu max_byte=%zu worst=%zu,%zu\n", maxe, sum / n, psnr, over1, over2, bytes_diff, n, maxbyte, worst % a.w, worst / a.w);
	if (argc > 4) save_bmp(argv[4], a.w, a.h, diff);
	return 0;
}
static int to_bmp(char **argv) {
	Picture a = load(argv[2]); std::vector<uint8_t> rgb(size_t(a.w) * a.h * 3);
	for (size_t i = 0; i < size_t(a.w) * a.h; ++i) for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = byte_of(a.px[i * 4 + c]);
	save_bmp(argv[3], a.w, a.h, rgb); return 0;
}

struct Vk {
	VkInstance inst; VkPhysicalDevice phys; VkDevice dev; VkQueue q; uint32_t qf = 0; VkPhysicalDeviceMemoryProperties mem;
	uint32_t type(uint32_t bits, VkMemoryPropertyFlags want) {
		for (uint32_t i = 0; i < mem.memoryTypeCount; ++i) if ((bits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & want) == want) return i;
		fprintf(stderr, "no memory type\n"); exit(2);
	}
};

static int run(int argc, char **argv) {
	if (argc < 10) { fprintf(stderr, "run needs 8 arguments\n"); return 2; }
	const char *spv_path = argv[2]; Picture in = load(argv[3]);
	uint32_t ow = atoi(argv[4]), oh = atoi(argv[5]); int pass = atoi(argv[6]), tile = atoi(argv[7]), iters = atoi(argv[8]);
	const char *out_path = argv[9]; float sharp = argc > 10 ? atof(argv[10]) : 0.2f;
	Vk v{};
	VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion = VK_API_VERSION_1_2; ai.pApplicationName = "upbench";
	VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &ai;
	load_global();
	CHECK(vkCreateInstance(&ici, nullptr, &v.inst));
	load_instance(v.inst);
	uint32_t n = 1; VkResult er = vkEnumeratePhysicalDevices(v.inst, &n, &v.phys); if (er != VK_SUCCESS && er != VK_INCOMPLETE) CHECK(er);
	VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(v.phys, &pp); vkGetPhysicalDeviceMemoryProperties(v.phys, &v.mem);
	VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
	VkPhysicalDeviceProperties2 pp2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2}; pp2.pNext = &drv; vkGetPhysicalDeviceProperties2(v.phys, &pp2);
	printf("DEVICE %s | %s %s\n", pp.deviceName, drv.driverName, drv.driverInfo);
	float prio = 1; VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qci.queueCount = 1; qci.pQueuePriorities = &prio;
	VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; f12.shaderFloat16 = VK_TRUE; f12.shaderInt8 = VK_TRUE;
	VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES}; f11.storageBuffer16BitAccess = VK_TRUE; f11.pNext = &f12;
	VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR}; pe.pipelineExecutableInfo = VK_TRUE; pe.pNext = &f11;
	VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f2.features.shaderInt16 = VK_TRUE; f2.pNext = &pe;
	const char *exts[] = {"VK_KHR_pipeline_executable_properties", "VK_KHR_performance_query"};
	// claude-perf addition: UPB_COUNTERS=list|name,name,... adds a V3D performance-counter pass after the timing.
	const char *want = getenv("UPB_COUNTERS"); std::vector<uint32_t> cidx; std::vector<std::string> cname;
	VkPhysicalDevicePerformanceQueryFeaturesKHR pqf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PERFORMANCE_QUERY_FEATURES_KHR}; pqf.performanceCounterQueryPools = VK_TRUE;
	if (want) {
		pqf.pNext = f2.pNext; f2.pNext = &pqf;
		auto pEnum = (PFN_vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR)gipa(v.inst, "vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR");
		uint32_t nc = 0; pEnum(v.phys, 0, &nc, nullptr, nullptr);
		std::vector<VkPerformanceCounterKHR> cs(nc, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_KHR}); std::vector<VkPerformanceCounterDescriptionKHR> dsc(nc, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_DESCRIPTION_KHR});
		pEnum(v.phys, 0, &nc, cs.data(), dsc.data()); std::string w = std::string(",") + want + ",";
		for (uint32_t i = 0; i < nc; i++) { if (!strcmp(want, "list")) printf("COUNTER %u %s\n", i, dsc[i].name);
			else if (w.find("," + std::string(dsc[i].name) + ",") != std::string::npos) { cidx.push_back(i); cname.push_back(dsc[i].name); } }
		if (!strcmp(want, "list")) exit(0);
	}
	VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dci.pNext = &f2; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci; dci.enabledExtensionCount = want ? 2 : 1; dci.ppEnabledExtensionNames = exts;
	CHECK(vkCreateDevice(v.phys, &dci, nullptr, &v.dev)); vkGetDeviceQueue(v.dev, 0, 0, &v.q);
	VkDevice d = v.dev;

	auto image = [&](uint32_t w, uint32_t h, VkImageUsageFlags u, VkImage &img, VkDeviceMemory &m) {
		VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; c.imageType = VK_IMAGE_TYPE_2D; c.format = VK_FORMAT_R16G16B16A16_SFLOAT;
		c.extent = {w, h, 1}; c.mipLevels = 1; c.arrayLayers = 1; c.samples = VK_SAMPLE_COUNT_1_BIT; c.tiling = VK_IMAGE_TILING_OPTIMAL; c.usage = u;
		CHECK(vkCreateImage(d, &c, nullptr, &img)); VkMemoryRequirements r; vkGetImageMemoryRequirements(d, img, &r);
		VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = r.size; a.memoryTypeIndex = v.type(r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
		CHECK(vkAllocateMemory(d, &a, nullptr, &m)); CHECK(vkBindImageMemory(d, img, m, 0));
	};
	auto buffer = [&](VkDeviceSize s, VkBuffer &b, VkDeviceMemory &m, void **map) {
		VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; c.size = s; c.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		CHECK(vkCreateBuffer(d, &c, nullptr, &b)); VkMemoryRequirements r; vkGetBufferMemoryRequirements(d, b, &r);
		VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = r.size; a.memoryTypeIndex = v.type(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
		CHECK(vkAllocateMemory(d, &a, nullptr, &m)); CHECK(vkBindBufferMemory(d, b, m, 0)); CHECK(vkMapMemory(d, m, 0, s, 0, map));
	};
	VkImage src, dst; VkDeviceMemory srcm, dstm;
	image(in.w, in.h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, src, srcm);
	image(ow, oh, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, dst, dstm);
	VkDeviceSize up_size = VkDeviceSize(in.w) * in.h * 8, down_size = VkDeviceSize(ow) * oh * 8;
	VkBuffer upb, downb; VkDeviceMemory upm, downm; void *upp, *downp;
	buffer(up_size, upb, upm, &upp); buffer(down_size, downb, downm, &downp); memcpy(upp, in.px.data(), up_size);
	auto view = [&](VkImage img) { VkImageViewCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; c.image = img; c.viewType = VK_IMAGE_VIEW_TYPE_2D;
		c.format = VK_FORMAT_R16G16B16A16_SFLOAT; c.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; VkImageView iv; CHECK(vkCreateImageView(d, &c, nullptr, &iv)); return iv; };
	VkImageView srcv = view(src), dstv = view(dst);
	VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
	sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sci.maxLod = 0;
	VkSampler smp; CHECK(vkCreateSampler(d, &sci, nullptr, &smp));

	VkDescriptorSetLayoutBinding b0{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
	VkDescriptorSetLayoutBinding b1{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
	VkDescriptorSetLayout dsl[2]; VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; lci.bindingCount = 1;
	lci.pBindings = &b0; CHECK(vkCreateDescriptorSetLayout(d, &lci, nullptr, &dsl[0])); lci.pBindings = &b1; CHECK(vkCreateDescriptorSetLayout(d, &lci, nullptr, &dsl[1]));
	VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 32};
	VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; plci.setLayoutCount = 2; plci.pSetLayouts = dsl; plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &pcr;
	VkPipelineLayout pl; CHECK(vkCreatePipelineLayout(d, &plci, nullptr, &pl));
	VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
	VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpci.maxSets = 2; dpci.poolSizeCount = 2; dpci.pPoolSizes = ps;
	VkDescriptorPool dp; CHECK(vkCreateDescriptorPool(d, &dpci, nullptr, &dp));
	VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; dsai.descriptorPool = dp; dsai.descriptorSetCount = 2; dsai.pSetLayouts = dsl;
	VkDescriptorSet ds[2]; CHECK(vkAllocateDescriptorSets(d, &dsai, ds));
	VkDescriptorImageInfo ii0{smp, srcv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, ii1{VK_NULL_HANDLE, dstv, VK_IMAGE_LAYOUT_GENERAL};
	VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
	w[0].dstSet = ds[0]; w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii0;
	w[1].dstSet = ds[1]; w[1].descriptorCount = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[1].pImageInfo = &ii1;
	vkUpdateDescriptorSets(d, 2, w, 0, nullptr);

	auto code = slurp(spv_path);
	VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; smci.codeSize = code.size(); smci.pCode = (const uint32_t *)code.data();
	VkShaderModule sm; CHECK(vkCreateShaderModule(d, &smci, nullptr, &sm));
	VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
	cpci.flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR | VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
	cpci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}; cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cpci.stage.module = sm; cpci.stage.pName = "main"; cpci.layout = pl;
	VkPipeline pipe; CHECK(vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipe));
	{ // compiler statistics: instructions, threads, spills
		auto gpe = (PFN_vkGetPipelineExecutableStatisticsKHR)vkGetDeviceProcAddr(d, "vkGetPipelineExecutableStatisticsKHR");
		VkPipelineExecutableInfoKHR ei{VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR}; ei.pipeline = pipe; ei.executableIndex = 0;
		uint32_t sc = 0; if (gpe && gpe(d, &ei, &sc, nullptr) == VK_SUCCESS) {
			std::vector<VkPipelineExecutableStatisticKHR> st(sc, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR}); gpe(d, &ei, &sc, st.data());
			printf("STATS"); for (auto &s : st) { printf(" %s=", s.name); if (s.format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR) printf("%llu", (unsigned long long)s.value.u64);
				else if (s.format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR) printf("%lld", (long long)s.value.i64); else if (s.format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR) printf("%g", s.value.f64); else printf("?"); }
			printf("\n"); }
		// UPBENCH_IR=FILE writes the driver's internal representations (NIR, QPU) there.
		auto gir = (PFN_vkGetPipelineExecutableInternalRepresentationsKHR)vkGetDeviceProcAddr(d, "vkGetPipelineExecutableInternalRepresentationsKHR");
		uint32_t rc = 0; const char *ir_path = getenv("UPBENCH_IR");
		if (ir_path && gir && gir(d, &ei, &rc, nullptr) == VK_SUCCESS) {
			std::vector<VkPipelineExecutableInternalRepresentationKHR> ir(rc, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INTERNAL_REPRESENTATION_KHR});
			gir(d, &ei, &rc, ir.data());
			std::vector<std::vector<char>> text(rc);
			for (uint32_t i = 0; i < rc; ++i) { text[i].resize(ir[i].dataSize); ir[i].pData = text[i].data(); }
			gir(d, &ei, &rc, ir.data());
			FILE *f = fopen(ir_path, "w");
			for (uint32_t i = 0; i < rc; ++i) fprintf(f, "==== %s: %s\n%.*s\n", ir[i].name, ir[i].description, int(ir[i].dataSize), text[i].data());
			fclose(f);
		}
		if (getenv("UPBENCH_COMPILE_ONLY")) { vkDeviceWaitIdle(d); exit(0); }
	}

	VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; VkCommandPool cp; CHECK(vkCreateCommandPool(d, &cpi, nullptr, &cp));
	VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; cbai.commandPool = cp; cbai.commandBufferCount = 1;
	VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(d, &cbai, &cb));
	VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qpci.queryType = VK_QUERY_TYPE_TIMESTAMP; qpci.queryCount = 2 * iters;
	VkQueryPool qp; CHECK(vkCreateQueryPool(d, &qpci, nullptr, &qp));
	VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence fence; CHECK(vkCreateFence(d, &fci, nullptr, &fence));
	auto submit = [&]() { CHECK(vkEndCommandBuffer(cb)); VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
		CHECK(vkQueueSubmit(v.q, 1, &si, fence)); CHECK(vkWaitForFences(d, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(vkResetFences(d, 1, &fence)); CHECK(vkResetCommandBuffer(cb, 0)); };
	auto begin = [&]() { VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CHECK(vkBeginCommandBuffer(cb, &bi)); };
	auto barrier = [&](VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags sa, VkAccessFlags da, VkPipelineStageFlags ss, VkPipelineStageFlags dst_s) {
		VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.oldLayout = from; b.newLayout = to; b.srcAccessMask = sa; b.dstAccessMask = da;
		b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = img; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(cb, ss, dst_s, 0, 0, nullptr, 0, nullptr, 1, &b); };
	begin();
	barrier(src, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	VkBufferImageCopy bic{}; bic.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; bic.imageExtent = {in.w, in.h, 1};
	vkCmdCopyBufferToImage(cb, upb, src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
	barrier(src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
	barrier(dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
	submit();

	struct { float rw, rh, uw, uh, sharp; int32_t pass, p1, p2; } pc{float(in.w), float(in.h), float(ow), float(oh), sharp, pass, 0, 0};
	uint32_t gx = tile == 16 ? (ow + 15) / 16 : (ow + 7) / 8, gy = tile == 16 ? (oh + 15) / 16 : (oh + 7) / 8;
	std::vector<double> all;
	for (int round = 0; round < 6; ++round) { // round 0 warms up
		begin(); vkCmdResetQueryPool(cb, qp, 0, 2 * iters);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
		vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 2, ds, 0, nullptr);
		vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 32, &pc);
		for (int i = 0; i < iters; ++i) {
			vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 2 * i);
			vkCmdDispatch(cb, gx, gy, 1);
			vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 2 * i + 1);
			VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
			vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
		}
		submit();
		std::vector<uint64_t> ts(2 * iters);
		CHECK(vkGetQueryPoolResults(d, qp, 0, 2 * iters, ts.size() * 8, ts.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
		if (round) for (int i = 0; i < iters; ++i) all.push_back(double(ts[2 * i + 1] - ts[2 * i]) * pp.limits.timestampPeriod * 1e-6);
	}
	std::sort(all.begin(), all.end());
	auto at = [&](double f) { return all[std::min(all.size() - 1, size_t(f * all.size()))]; };
	printf("GPU_MS median=%.4f p10=%.4f p90=%.4f min=%.4f n=%zu dispatch=%ux%u out=%ux%u in=%ux%u\n", at(0.5), at(0.1), at(0.9), all.front(), all.size(), gx, gy, ow, oh, in.w, in.h);
	if (!cidx.empty()) {
		VkQueryPoolPerformanceCreateInfoKHR pci{VK_STRUCTURE_TYPE_QUERY_POOL_PERFORMANCE_CREATE_INFO_KHR}; pci.queueFamilyIndex = 0; pci.counterIndexCount = uint32_t(cidx.size()); pci.pCounterIndices = cidx.data();
		VkQueryPoolCreateInfo pq{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; pq.pNext = &pci; pq.queryType = VK_QUERY_TYPE_PERFORMANCE_QUERY_KHR; pq.queryCount = 1;
		VkQueryPool ppool; CHECK(vkCreateQueryPool(d, &pq, nullptr, &ppool));
		auto pPasses = (PFN_vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR)gipa(v.inst, "vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR");
		auto pAcq = (PFN_vkAcquireProfilingLockKHR)gipa(v.inst, "vkAcquireProfilingLockKHR");
		auto pBeginQ = (PFN_vkCmdBeginQuery)gipa(v.inst, "vkCmdBeginQuery"); auto pEndQ = (PFN_vkCmdEndQuery)gipa(v.inst, "vkCmdEndQuery");
		uint32_t passes = 1; pPasses(v.phys, &pci, &passes);
		VkAcquireProfilingLockInfoKHR li{VK_STRUCTURE_TYPE_ACQUIRE_PROFILING_LOCK_INFO_KHR}; li.timeout = UINT64_MAX; if (pAcq) pAcq(d, &li);
		for (uint32_t ps = 0; ps < passes; ++ps) {
			begin(); vkCmdResetQueryPool(cb, ppool, 0, 1); CHECK(vkEndCommandBuffer(cb));
			{ VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb; CHECK(vkQueueSubmit(v.q, 1, &si, fence)); CHECK(vkWaitForFences(d, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(vkResetFences(d, 1, &fence)); CHECK(vkResetCommandBuffer(cb, 0)); }
			begin(); pBeginQ(cb, ppool, 0, 0);
			vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
			vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 2, ds, 0, nullptr);
			vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 32, &pc);
			for (int i = 0; i < iters; ++i) { vkCmdDispatch(cb, gx, gy, 1);
				VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr); }
			pEndQ(cb, ppool, 0); CHECK(vkEndCommandBuffer(cb));
			VkPerformanceQuerySubmitInfoKHR pqs{VK_STRUCTURE_TYPE_PERFORMANCE_QUERY_SUBMIT_INFO_KHR}; pqs.counterPassIndex = ps;
			VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.pNext = &pqs; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
			CHECK(vkQueueSubmit(v.q, 1, &si, fence)); CHECK(vkWaitForFences(d, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(vkResetFences(d, 1, &fence)); CHECK(vkResetCommandBuffer(cb, 0));
		}
		std::vector<VkPerformanceCounterResultKHR> res(cidx.size());
		CHECK(vkGetQueryPoolResults(d, ppool, 0, 1, res.size() * sizeof(res[0]), res.data(), res.size() * sizeof(res[0]), VK_QUERY_RESULT_WAIT_BIT));
		printf("COUNTERS per_dispatch passes=%u", passes); for (size_t i = 0; i < res.size(); ++i) printf(" %s=%llu", cname[i].c_str(), (unsigned long long)(res[i].uint64 / iters)); printf("\n");
	}

	begin();
	barrier(dst, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	bic.imageExtent = {ow, oh, 1}; vkCmdCopyImageToBuffer(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, downb, 1, &bic);
	submit();
	Picture out; out.w = ow; out.h = oh; out.px.resize(size_t(ow) * oh * 4); memcpy(out.px.data(), downp, down_size); save(out_path, out);
	vkDeviceWaitIdle(d);
	return 0;
}

// upbench crop A.half B.half X Y OUT.bmp: A, B and |A-B| x32 side by side, 64x64 around X,Y, 4x larger.
static int crop(char **argv) {
	Picture a = load(argv[2]), b = load(argv[3]); const int cx = atoi(argv[4]), cy = atoi(argv[5]), r = 32, z = 4, side = 2 * r * z;
	std::vector<uint8_t> rgb(size_t(side) * 3 * side * 3);
	for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
		int px = std::clamp(cx - r + x / z, 0, int(a.w) - 1), py = std::clamp(cy - r + y / z, 0, int(a.h) - 1); size_t i = (size_t(py) * a.w + px) * 4;
		for (int c = 0; c < 3; ++c) {
			uint8_t va = byte_of(a.px[i + c]), vb = byte_of(b.px[i + c]);
			rgb[(size_t(y) * side * 3 + x) * 3 + c] = va; rgb[(size_t(y) * side * 3 + side + x) * 3 + c] = vb;
			rgb[(size_t(y) * side * 3 + 2 * side + x) * 3 + c] = uint8_t(std::min(255, std::abs(va - vb) * 32));
		}
	}
	save_bmp(argv[6], side * 3, side, rgb); return 0;
}

int main(int argc, char **argv) {
	if (argc > 6 && !strcmp(argv[1], "crop")) return crop(argv);
	if (argc > 3 && !strcmp(argv[1], "cmp")) return cmp(argc, argv);
	if (argc > 3 && !strcmp(argv[1], "bmp")) return to_bmp(argv);
	if (argc > 2 && !strcmp(argv[1], "run")) return run(argc, argv);
	fprintf(stderr, "upbench run|cmp|bmp ...\n"); return 2;
}
