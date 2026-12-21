#pragma once

// Runs checker_resolve.frag on a real Vulkan device: checks it against the CPU
// reference (resolve_ref.h) on the same inputs and times it beside a plain
// 720p -> 1080p bilinear pass (the current path's last step).
//   vk_resolve <dir with .spv files> [iterations]
// Loads the Vulkan loader at run time (VK_LOADER, else the usual names), so it
// builds with only the Vulkan headers. One line per result, then
// VK_RESOLVE PASS or VK_RESOLVE FAIL.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "resolve_ref.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>

using namespace cb;

namespace {

constexpr int W = 1920, H = 1080, HW = W / 2;

#define VK_FUNCS(X) \
	X(vkCreateInstance) X(vkEnumerateInstanceExtensionProperties) X(vkDestroyInstance) \
	X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) \
	X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceFormatProperties) X(vkCreateDevice) \
	X(vkEnumerateDeviceExtensionProperties) X(vkGetDeviceProcAddr) X(vkDestroyDevice)
#define VK_DEVICE_FUNCS(X) \
	X(vkGetDeviceQueue) X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkBindImageMemory) \
	X(vkCreateImageView) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) \
	X(vkCreateSampler) X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkCreateShaderModule) \
	X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkCreateGraphicsPipelines) X(vkCreateDescriptorPool) \
	X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) \
	X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) \
	X(vkCmdCopyImageToBuffer) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) \
	X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDraw) X(vkCmdWriteTimestamp) X(vkCmdResetQueryPool) \
	X(vkCreateQueryPool) X(vkGetQueryPoolResults) X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkDeviceWaitIdle)

#define DECLARE(name) PFN_##name name = nullptr;
VK_FUNCS(DECLARE)
VK_DEVICE_FUNCS(DECLARE)
PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;

#define CHECK(x) \
	do { \
		VkResult r_ = (x); \
		if (r_ != VK_SUCCESS) { \
			std::printf("VK_RESOLVE FAIL %s = %d\n", #x, int(r_)); \
			std::exit(1); \
		} \
	} while (0)

uint16_t to_half(float f) {
	uint32_t x;
	std::memcpy(&x, &f, 4);
	const uint32_t sign = (x >> 16) & 0x8000;
	int32_t e = int32_t((x >> 23) & 0xff) - 127 + 15;
	uint32_t m = x & 0x7fffff;
	if (e >= 31) return uint16_t(sign | 0x7c00);
	if (e <= 0) {
		if (e < -10) return uint16_t(sign);
		m |= 0x800000;
		const uint32_t shift = uint32_t(14 - e);
		uint32_t h = m >> shift;
		const uint32_t rem = m & ((1u << shift) - 1), half = 1u << (shift - 1);
		if (rem > half || (rem == half && (h & 1))) h++;
		return uint16_t(sign | h);
	}
	uint32_t h = (uint32_t(e) << 10) | (m >> 13);
	const uint32_t rem = m & 0x1fff;
	if (rem > 0x1000 || (rem == 0x1000 && (h & 1))) h++;
	return uint16_t(sign | h);
}
float from_half(uint16_t h) {
	const uint32_t sign = uint32_t(h & 0x8000) << 16;
	uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ff, x;
	if (e == 0) {
		if (m == 0) x = sign;
		else {
			e = 127 - 15 + 1;
			while (!(m & 0x400)) m <<= 1, e--;
			x = sign | (e << 23) | ((m & 0x3ff) << 13);
		}
	} else if (e == 31) x = sign | 0x7f800000 | (m << 13);
	else x = sign | ((e + 127 - 15) << 23) | (m << 13);
	float f;
	std::memcpy(&f, &x, 4);
	return f;
}
float q16(float f) { return from_half(to_half(f)); }

struct Vk {
	VkInstance instance{};
	VkPhysicalDevice gpu{};
	VkDevice device{};
	VkQueue queue{};
	uint32_t family = 0;
	VkPhysicalDeviceMemoryProperties mem{};
	VkPhysicalDeviceProperties props{};
	VkCommandPool pool{};

	uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) const {
		for (uint32_t i = 0; i < mem.memoryTypeCount; i++)
			if ((bits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & want) == want) return i;
		std::printf("VK_RESOLVE FAIL no memory type\n");
		std::exit(1);
	}
};

struct Image {
	VkImage image{};
	VkImageView view{};
	VkFormat format{};
	int w = 0, h = 0;
	uint32_t texel = 0;
};

struct Buffer {
	VkBuffer buffer{};
	void *data = nullptr;
};

Image make_image(Vk &vk, int w, int h, VkFormat format, uint32_t texel, VkImageUsageFlags usage) {
	Image im;
	im.w = w, im.h = h, im.format = format, im.texel = texel;
	VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	ci.imageType = VK_IMAGE_TYPE_2D;
	ci.format = format;
	ci.extent = {uint32_t(w), uint32_t(h), 1};
	ci.mipLevels = 1;
	ci.arrayLayers = 1;
	ci.samples = VK_SAMPLE_COUNT_1_BIT;
	ci.tiling = VK_IMAGE_TILING_OPTIMAL;
	ci.usage = usage;
	CHECK(vkCreateImage(vk.device, &ci, nullptr, &im.image));
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(vk.device, im.image, &req);
	VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	ai.allocationSize = req.size;
	ai.memoryTypeIndex = vk.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	VkDeviceMemory memory;
	CHECK(vkAllocateMemory(vk.device, &ai, nullptr, &memory));
	CHECK(vkBindImageMemory(vk.device, im.image, memory, 0));
	VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	vi.image = im.image;
	vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vi.format = format;
	vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	CHECK(vkCreateImageView(vk.device, &vi, nullptr, &im.view));
	return im;
}

Buffer make_buffer(Vk &vk, size_t size, VkBufferUsageFlags usage) {
	Buffer b;
	VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	ci.size = size;
	ci.usage = usage;
	CHECK(vkCreateBuffer(vk.device, &ci, nullptr, &b.buffer));
	VkMemoryRequirements req;
	vkGetBufferMemoryRequirements(vk.device, b.buffer, &req);
	VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	ai.allocationSize = req.size;
	ai.memoryTypeIndex = vk.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	VkDeviceMemory memory;
	CHECK(vkAllocateMemory(vk.device, &ai, nullptr, &memory));
	CHECK(vkBindBufferMemory(vk.device, b.buffer, memory, 0));
	CHECK(vkMapMemory(vk.device, memory, 0, VK_WHOLE_SIZE, 0, &b.data));
	return b;
}

void barrier(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
		VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
	VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	b.srcAccessMask = src;
	b.dstAccessMask = dst;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = image;
	b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

VkCommandBuffer begin(Vk &vk) {
	VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	ai.commandPool = vk.pool;
	ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	ai.commandBufferCount = 1;
	VkCommandBuffer cb;
	CHECK(vkAllocateCommandBuffers(vk.device, &ai, &cb));
	VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	CHECK(vkBeginCommandBuffer(cb, &bi));
	return cb;
}

void submit(Vk &vk, VkCommandBuffer cb) {
	CHECK(vkEndCommandBuffer(cb));
	VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	si.commandBufferCount = 1;
	si.pCommandBuffers = &cb;
	CHECK(vkQueueSubmit(vk.queue, 1, &si, VK_NULL_HANDLE));
	CHECK(vkQueueWaitIdle(vk.queue));
}

void upload(Vk &vk, Image &im, const void *bytes) {
	const size_t size = size_t(im.w) * im.h * im.texel;
	Buffer staging = make_buffer(vk, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
	std::memcpy(staging.data, bytes, size);
	VkCommandBuffer cb = begin(vk);
	barrier(cb, im.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	VkBufferImageCopy region{};
	region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	region.imageExtent = {uint32_t(im.w), uint32_t(im.h), 1};
	vkCmdCopyBufferToImage(cb, staging.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	barrier(cb, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
	submit(vk, cb);
}

std::vector<uint32_t> read_spv(const std::string &path) {
	FILE *f = std::fopen(path.c_str(), "rb");
	if (!f) {
		std::printf("VK_RESOLVE FAIL cannot read %s\n", path.c_str());
		std::exit(1);
	}
	std::fseek(f, 0, SEEK_END);
	const long n = std::ftell(f);
	std::fseek(f, 0, SEEK_SET);
	std::vector<uint32_t> words(size_t(n) / 4);
	if (std::fread(words.data(), 1, size_t(n), f) != size_t(n)) std::exit(1);
	std::fclose(f);
	return words;
}

VkShaderModule module(Vk &vk, const std::string &path) {
	const std::vector<uint32_t> code = read_spv(path);
	VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	ci.codeSize = code.size() * 4;
	ci.pCode = code.data();
	VkShaderModule m;
	CHECK(vkCreateShaderModule(vk.device, &ci, nullptr, &m));
	return m;
}

struct Push {
	int32_t size[2];
	int32_t frame, pattern, history, hist_filter;
	float depth_tol, still, clamp_pad;
};

double psnr(const std::vector<Vec3> &a, const std::vector<Vec3> &b, float *max_diff = nullptr) {
	double se = 0;
	float md = 0;
	for (size_t i = 0; i < a.size(); i++) {
		const float d[3] = {std::clamp(a[i].r, 0.f, 1.f) - std::clamp(b[i].r, 0.f, 1.f), std::clamp(a[i].g, 0.f, 1.f) - std::clamp(b[i].g, 0.f, 1.f),
				std::clamp(a[i].b, 0.f, 1.f) - std::clamp(b[i].b, 0.f, 1.f)};
		for (float e : d) se += double(e) * e, md = std::max(md, std::fabs(e));
	}
	if (max_diff) *max_diff = md;
	const double mse = se / (3.0 * a.size());
	return mse <= 1e-12 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

} // namespace

static int run_resolve(int argc, char **argv, bool label_pattern) {
	const std::string dir = argc > 1 ? argv[1] : ".";
	const int iterations = argc > 2 ? std::max(10, std::atoi(argv[2])) : 200;

	// ---- Vulkan setup ----
	const char *names[] = {std::getenv("VK_LOADER"), "libvulkan.so.1", "libvulkan.1.dylib", "libvulkan.dylib"};
	void *lib = nullptr;
	for (const char *n : names)
		if (n && (lib = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
	if (!lib) {
		std::printf("VK_RESOLVE FAIL no Vulkan loader (set VK_LOADER)\n");
		return 1;
	}
	vkGetInstanceProcAddr = PFN_vkGetInstanceProcAddr(dlsym(lib, "vkGetInstanceProcAddr"));
	if (!vkGetInstanceProcAddr) {
		std::printf("VK_RESOLVE FAIL loader missing vkGetInstanceProcAddr\n");
		return 1;
	}
	vkCreateInstance = PFN_vkCreateInstance(vkGetInstanceProcAddr(nullptr, "vkCreateInstance"));
	vkEnumerateInstanceExtensionProperties =
			PFN_vkEnumerateInstanceExtensionProperties(vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceExtensionProperties"));
	if (!vkCreateInstance || !vkEnumerateInstanceExtensionProperties) {
		std::printf("VK_RESOLVE FAIL missing Vulkan instance entry points\n");
		return 1;
	}
	Vk vk;
	uint32_t n_ext = 0;
	vkEnumerateInstanceExtensionProperties(nullptr, &n_ext, nullptr);
	std::vector<VkExtensionProperties> exts(n_ext);
	vkEnumerateInstanceExtensionProperties(nullptr, &n_ext, exts.data());
	std::vector<const char *> inst_ext;
	bool portability = false;
	for (auto &e : exts)
		if (!std::strcmp(e.extensionName, "VK_KHR_portability_enumeration")) portability = true;
	if (portability) inst_ext.push_back("VK_KHR_portability_enumeration");
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app.pApplicationName = "checkerboard resolve";
	app.apiVersion = VK_API_VERSION_1_1;
	VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	ici.pApplicationInfo = &app;
	ici.enabledExtensionCount = uint32_t(inst_ext.size());
	ici.ppEnabledExtensionNames = inst_ext.data();
	if (portability) ici.flags |= 0x00000001; // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
	CHECK(vkCreateInstance(&ici, nullptr, &vk.instance));
#define LOAD(name) name = PFN_##name(vkGetInstanceProcAddr(vk.instance, #name));
	VK_FUNCS(LOAD)
	uint32_t n_gpu = 0;
	vkEnumeratePhysicalDevices(vk.instance, &n_gpu, nullptr);
	if (!n_gpu) {
		std::printf("VK_RESOLVE FAIL no Vulkan device\n");
		return 1;
	}
	std::vector<VkPhysicalDevice> gpus(n_gpu);
	vkEnumeratePhysicalDevices(vk.instance, &n_gpu, gpus.data());
	vk.gpu = gpus[std::getenv("VK_DEVICE") ? std::atoi(std::getenv("VK_DEVICE")) % n_gpu : 0];
	vkGetPhysicalDeviceProperties(vk.gpu, &vk.props);
	vkGetPhysicalDeviceMemoryProperties(vk.gpu, &vk.mem);
	uint32_t n_fam = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(vk.gpu, &n_fam, nullptr);
	std::vector<VkQueueFamilyProperties> fams(n_fam);
	vkGetPhysicalDeviceQueueFamilyProperties(vk.gpu, &n_fam, fams.data());
	bool timestamps = false;
	for (uint32_t i = 0; i < n_fam; i++)
		if (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
			vk.family = i;
			timestamps = fams[i].timestampValidBits > 0;
			break;
		}
	uint32_t n_dext = 0;
	vkEnumerateDeviceExtensionProperties(vk.gpu, nullptr, &n_dext, nullptr);
	std::vector<VkExtensionProperties> dexts(n_dext);
	vkEnumerateDeviceExtensionProperties(vk.gpu, nullptr, &n_dext, dexts.data());
	std::vector<const char *> dev_ext;
	for (auto &e : dexts)
		if (!std::strcmp(e.extensionName, "VK_KHR_portability_subset")) dev_ext.push_back("VK_KHR_portability_subset");
	const float priority = 1;
	VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	qci.queueFamilyIndex = vk.family;
	qci.queueCount = 1;
	qci.pQueuePriorities = &priority;
	VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	dci.queueCreateInfoCount = 1;
	dci.pQueueCreateInfos = &qci;
	dci.enabledExtensionCount = uint32_t(dev_ext.size());
	dci.ppEnabledExtensionNames = dev_ext.data();
	CHECK(vkCreateDevice(vk.gpu, &dci, nullptr, &vk.device));
#define LOAD_DEVICE(name) name = PFN_##name(vkGetDeviceProcAddr(vk.device, #name));
	VK_DEVICE_FUNCS(LOAD_DEVICE)
	vkGetDeviceQueue(vk.device, vk.family, 0, &vk.queue);
	VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	pci.queueFamilyIndex = vk.family;
	CHECK(vkCreateCommandPool(vk.device, &pci, nullptr, &vk.pool));
	std::printf("device %s, api %u.%u.%u, driver 0x%x\n", vk.props.deviceName, VK_API_VERSION_MAJOR(vk.props.apiVersion),
			VK_API_VERSION_MINOR(vk.props.apiVersion), VK_API_VERSION_PATCH(vk.props.apiVersion), vk.props.driverVersion);

	// ---- Inputs: a panning RTS scene, CPU resolve chain up to the last frame ----
	Scene scene;
	scene.pan_x = 4.25f;
	const int frames = 4;
	std::vector<Shot> full[frames];
	for (int f = 0; f < frames; f++) full[f] = scene.render(W, H, f);
	std::vector<Vec3> low(size_t(1280) * 720);
	{
		const std::vector<Shot> l = scene.render(1280, 720, frames - 1);
		for (size_t i = 0; i < l.size(); i++) low[i] = l[i].color;
	}

	const VkImageUsageFlags sampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	Image cur = make_image(vk, HW, H, VK_FORMAT_R16G16B16A16_SFLOAT, 8, sampled);
	Image cur_motion = make_image(vk, HW, H, VK_FORMAT_R16G16_SFLOAT, 4, sampled);
	Image prev = make_image(vk, W, H, VK_FORMAT_R16G16B16A16_SFLOAT, 8, sampled);
	Image low_image = make_image(vk, 1280, 720, VK_FORMAT_R16G16B16A16_SFLOAT, 8, sampled);
	Image out = make_image(vk, W, H, VK_FORMAT_R16G16B16A16_SFLOAT, 8,
			VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

	VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
	sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
	sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	sci.maxLod = 0;
	VkSampler nearest, linear;
	CHECK(vkCreateSampler(vk.device, &sci, nullptr, &nearest));
	sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
	CHECK(vkCreateSampler(vk.device, &sci, nullptr, &linear));

	VkDescriptorSetLayoutBinding bindings[3];
	for (uint32_t i = 0; i < 3; i++)
		bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	dl.bindingCount = 3;
	dl.pBindings = bindings;
	VkDescriptorSetLayout set_layout;
	CHECK(vkCreateDescriptorSetLayout(vk.device, &dl, nullptr, &set_layout));
	VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
	VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	plci.setLayoutCount = 1;
	plci.pSetLayouts = &set_layout;
	plci.pushConstantRangeCount = 1;
	plci.pPushConstantRanges = &pcr;
	VkPipelineLayout layout;
	CHECK(vkCreatePipelineLayout(vk.device, &plci, nullptr, &layout));

	VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6};
	VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
	dpci.maxSets = 2;
	dpci.poolSizeCount = 1;
	dpci.pPoolSizes = &ps;
	VkDescriptorPool dpool;
	CHECK(vkCreateDescriptorPool(vk.device, &dpci, nullptr, &dpool));
	VkDescriptorSetLayout layouts[2] = {set_layout, set_layout};
	VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	dsai.descriptorPool = dpool;
	dsai.descriptorSetCount = 2;
	dsai.pSetLayouts = layouts;
	VkDescriptorSet sets[2]; // 0: resolve, 1: bilinear upscale (binding 0 = the 720p frame)
	CHECK(vkAllocateDescriptorSets(vk.device, &dsai, sets));
	{
		const Image *ims[2][3] = {{&cur, &cur_motion, &prev}, {&low_image, &cur_motion, &prev}};
		const VkSampler smp[2][3] = {{nearest, nearest, linear}, {linear, nearest, linear}};
		VkDescriptorImageInfo info[6];
		VkWriteDescriptorSet wr[6];
		for (int s = 0; s < 2; s++)
			for (int i = 0; i < 3; i++) {
				info[s * 3 + i] = {smp[s][i], ims[s][i]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
				wr[s * 3 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
				wr[s * 3 + i].dstSet = sets[s];
				wr[s * 3 + i].dstBinding = uint32_t(i);
				wr[s * 3 + i].descriptorCount = 1;
				wr[s * 3 + i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
				wr[s * 3 + i].pImageInfo = &info[s * 3 + i];
			}
		vkUpdateDescriptorSets(vk.device, 6, wr, 0, nullptr);
	}

	VkAttachmentDescription att{};
	att.format = out.format;
	att.samples = VK_SAMPLE_COUNT_1_BIT;
	att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkSubpassDescription sub{};
	sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	sub.colorAttachmentCount = 1;
	sub.pColorAttachments = &ref;
	VkSubpassDependency dep{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0};
	VkRenderPassCreateInfo rpci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
	rpci.attachmentCount = 1;
	rpci.pAttachments = &att;
	rpci.subpassCount = 1;
	rpci.pSubpasses = &sub;
	rpci.dependencyCount = 1;
	rpci.pDependencies = &dep;
	VkRenderPass pass;
	CHECK(vkCreateRenderPass(vk.device, &rpci, nullptr, &pass));
	VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
	fci.renderPass = pass;
	fci.attachmentCount = 1;
	fci.pAttachments = &out.view;
	fci.width = W;
	fci.height = H;
	fci.layers = 1;
	VkFramebuffer fb;
	CHECK(vkCreateFramebuffer(vk.device, &fci, nullptr, &fb));

	auto pipeline = [&](const std::string &frag) {
		VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
		st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		st[0].module = module(vk, dir + "/fullscreen.vert.spv");
		st[0].pName = "main";
		st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		st[1].module = module(vk, dir + "/" + frag);
		st[1].pName = "main";
		VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
		VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
		ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		VkViewport viewport{0, 0, float(W), float(H), 0, 1};
		VkRect2D scissor{{0, 0}, {uint32_t(W), uint32_t(H)}};
		VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
		vp.viewportCount = 1;
		vp.pViewports = &viewport;
		vp.scissorCount = 1;
		vp.pScissors = &scissor;
		VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
		rs.cullMode = VK_CULL_MODE_NONE;
		rs.lineWidth = 1;
		VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
		ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineColorBlendAttachmentState cba{};
		cba.colorWriteMask = 0xf;
		VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
		cb.attachmentCount = 1;
		cb.pAttachments = &cba;
		VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
		gp.stageCount = 2;
		gp.pStages = st;
		gp.pVertexInputState = &vi;
		gp.pInputAssemblyState = &ia;
		gp.pViewportState = &vp;
		gp.pRasterizationState = &rs;
		gp.pMultisampleState = &ms;
		gp.pColorBlendState = &cb;
		gp.layout = layout;
		gp.renderPass = pass;
		VkPipeline p;
		CHECK(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &gp, nullptr, &p));
		return p;
	};
	VkPipeline resolve_pipe = pipeline("checker_resolve.frag.spv");
	VkPipeline upscale_pipe = pipeline("upscale_bilinear.frag.spv");

	Buffer readback = make_buffer(vk, size_t(W) * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
	const int repeats = 6, timed = 3; // timed: resolve bilinear, resolve Catmull-Rom, 720p bilinear upscale
	const uint32_t n_queries = uint32_t(repeats * timed * 2);
	VkQueryPool queries{};
	if (timestamps) {
		VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
		qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
		qpci.queryCount = n_queries;
		CHECK(vkCreateQueryPool(vk.device, &qpci, nullptr, &queries));
	}
	auto draw = [&](VkCommandBuffer cb, VkPipeline p, VkDescriptorSet set, const Push &push) {
		VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
		rbi.renderPass = pass;
		rbi.framebuffer = fb;
		rbi.renderArea = {{0, 0}, {uint32_t(W), uint32_t(H)}};
		vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
		vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
		vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push), &push);
		vkCmdDraw(cb, 3, 1, 0, 0);
		vkCmdEndRenderPass(cb);
	};
	auto pack_rgba = [](const std::vector<Vec3> &c, const std::vector<float> &a) {
		std::vector<uint16_t> v(c.size() * 4);
		for (size_t i = 0; i < c.size(); i++)
			v[i * 4] = to_half(c[i].r), v[i * 4 + 1] = to_half(c[i].g), v[i * 4 + 2] = to_half(c[i].b), v[i * 4 + 3] = to_half(a[i]);
		return v;
	};
	upload(vk, low_image, pack_rgba(low, std::vector<float>(low.size(), 1.0f)).data());

	bool pass_all = true;
	// The original timing log has no pattern label and always times checkerboard.
	const char *requested = label_pattern ? std::getenv("CB_TIME_PATTERN") : nullptr;
	const int time_pattern = requested ? std::atoi(requested) & 1 : 0;
	const char *prefix = !label_pattern ? "" : time_pattern ? "columns " : "checkerboard ";
	for (int pattern = 0; pattern < 2; pattern++) {
		// CPU chain on GPU-format (half) inputs, so both sides see the same numbers.
		// Frames before the last use the shader default (Catmull-Rom) history.
		Settings s;
		s.pattern = pattern;
		Frame fr;
		for (int f = 0; f < frames; f++) {
			pack(full[f], W, H, f, pattern, fr);
			for (Vec3 &c : fr.cur_color) c = {q16(c.r), q16(c.g), q16(c.b)};
			for (float &z : fr.cur_depth) z = q16(z);
			for (Vec2 &m : fr.cur_motion) m = {q16(m.x), q16(m.y)};
			if (f == frames - 1) break;
			s.history = f > 0;
			Output o = resolve(fr, s);
			for (Vec3 &c : o.color) c = {q16(c.r), q16(c.g), q16(c.b)};
			for (float &z : o.depth) z = q16(z);
			fr.prev_color = std::move(o.color);
			fr.prev_depth = std::move(o.depth);
		}
		s.history = true;
		upload(vk, cur, pack_rgba(fr.cur_color, fr.cur_depth).data());
		std::vector<uint16_t> rg(size_t(HW) * H * 2);
		for (size_t i = 0; i < fr.cur_motion.size(); i++) rg[i * 2] = to_half(fr.cur_motion[i].x), rg[i * 2 + 1] = to_half(fr.cur_motion[i].y);
		upload(vk, cur_motion, rg.data());
		upload(vk, prev, pack_rgba(fr.prev_color, fr.prev_depth).data());
		std::vector<Vec3> reference(size_t(W) * H);
		for (size_t i = 0; i < reference.size(); i++) reference[i] = full[frames - 1][i].color;

		for (int filter = 0; filter < 2; filter++) {
			s.hist_filter = filter;
			const Output expected = resolve(fr, s);
			const Push push{{W, H}, fr.frame, pattern, 1, filter, s.depth_tol, s.still, s.clamp_pad};
			VkCommandBuffer cb = begin(vk);
			draw(cb, resolve_pipe, sets[0], push);
			barrier(cb, out.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT);
			VkBufferImageCopy region{};
			region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			region.imageExtent = {uint32_t(W), uint32_t(H), 1};
			vkCmdCopyImageToBuffer(cb, out.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
			submit(vk, cb);
			std::vector<Vec3> got(size_t(W) * H);
			const uint16_t *px = static_cast<const uint16_t *>(readback.data);
			size_t off = 0, depth_off = 0;
			for (size_t i = 0; i < got.size(); i++) {
				got[i] = {from_half(px[i * 4]), from_half(px[i * 4 + 1]), from_half(px[i * 4 + 2])};
				const Vec3 &e = expected.color[i];
				off += std::max({std::fabs(got[i].r - e.r), std::fabs(got[i].g - e.g), std::fabs(got[i].b - e.b)}) > 2.0f / 255;
				depth_off += std::fabs(from_half(px[i * 4 + 3]) - q16(expected.depth[i])) > 1e-3f * expected.depth[i];
			}
			float max_diff = 0;
			const double match = psnr(got, expected.color, &max_diff);
			const double quality = psnr(got, reference);
			const bool ok = match >= 50 && off * 1000 < got.size() && depth_off * 1000 < got.size();
			pass_all = pass_all && ok;
			std::printf("%s, %s history: GPU vs CPU %.2f dB, max diff %.4f, %zu pixels > 2/255, %zu depths off; GPU vs 1080p %.2f dB\n",
					pattern == 0 ? "checkerboard" : "columns", filter ? "Catmull-Rom" : "bilinear", match, max_diff, off, depth_off, quality);
		}

		// Time the selected pattern: one timestamp pair around `iterations`
		// back-to-back passes (per-pass stamps are unreliable on tilers that merge
		// passes); 6 repeats, the first warms up; median and range.
		if (timestamps && pattern == time_pattern) {
			VkCommandBuffer cb = begin(vk);
			vkCmdResetQueryPool(cb, queries, 0, n_queries);
			for (int r = 0; r < repeats; r++)
				for (int k = 0; k < timed; k++) {
					const Push push{{W, H}, fr.frame, pattern, 1, k == 1 ? 1 : 0, s.depth_tol, s.still, s.clamp_pad};
					vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, uint32_t((r * timed + k) * 2));
					for (int i = 0; i < iterations; i++) draw(cb, k < 2 ? resolve_pipe : upscale_pipe, sets[k < 2 ? 0 : 1], push);
					vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, uint32_t((r * timed + k) * 2 + 1));
				}
			submit(vk, cb);
			std::vector<uint64_t> ts(n_queries);
			CHECK(vkGetQueryPoolResults(vk.device, queries, 0, n_queries, ts.size() * 8, ts.data(), 8,
					VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
			const char *names_t[timed] = {"resolve, bilinear history", "resolve, Catmull-Rom history", "720p bilinear upscale"};
			for (int k = 0; k < timed; k++) {
				std::vector<double> ms;
				for (int r = 1; r < repeats; r++)
					ms.push_back(double(ts[(r * timed + k) * 2 + 1] - ts[(r * timed + k) * 2]) * vk.props.limits.timestampPeriod * 1e-6 / iterations);
				std::sort(ms.begin(), ms.end());
				std::printf("time %s%s, 1920x1080 rgba16f: %.3f ms per pass (median of %zu x %d, range %.3f-%.3f)\n", prefix, names_t[k],
						ms[ms.size() / 2], ms.size(), iterations, ms.front(), ms.back());
			}
		} else if (!timestamps && pattern == time_pattern) {
			std::printf("time: device has no timestamps on the graphics queue\n");
		}
	}
	vkDeviceWaitIdle(vk.device);
	std::printf("%s\n", pass_all ? "VK_RESOLVE PASS" : "VK_RESOLVE FAIL");
	return pass_all ? 0 : 1;
}
