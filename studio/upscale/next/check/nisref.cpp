// nisref: the reference NIS picture for the correctness check of the ports. Runs the official,
// unmodified NIS_Main.glsl scaler (NVIDIA Image Scaling SDK v1.0.3, MIT, ../shaders/nis/) with the
// bindings, constants, coefficient textures, sampler and dispatch of the official VK sample
// (samples/VK/src/NVScaler.cpp, DeviceResources.cpp): b0 const_buffer (NVScalerUpdateConfig),
// b1 linear clamp sampler, b2 input, b3 output (rgba8), b4/b5 the fp16 coefficient textures.
//   nisref SPV IN.rgba IN_W IN_H OUT_W OUT_H SHARPNESS OUT.rgba [BLOCK_H]   (rgba8 raw files)
//   nisref cmp A.rgba B.rgba W H                                          max / mean / PSNR of RGB
// Checking only; not part of a game build.
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../shaders/nis/NIS_Config.h"

#define VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { std::fprintf(stderr, "%s failed %d\n", #x, r_); std::exit(2); } } while (0)

static std::vector<char> slurp(const char *f) {
	std::ifstream s(f, std::ios::binary | std::ios::ate);
	if (!s) { std::fprintf(stderr, "no %s\n", f); std::exit(3); }
	size_t n = s.tellg(); s.seekg(0); std::vector<char> v(n); s.read(v.data(), n); return v;
}

static int compare(const char *a, const char *b, uint32_t w, uint32_t h) {
	auto x = slurp(a), y = slurp(b);
	if (x.size() != size_t(w) * h * 4 || y.size() != x.size()) { std::fprintf(stderr, "sizes\n"); return 3; }
	double sum = 0, sq = 0; int most = 0; size_t over1 = 0, over2 = 0;
	for (size_t i = 0; i < x.size(); i++) {
		if (i % 4 == 3) continue;
		int d = std::abs(int(uint8_t(x[i])) - int(uint8_t(y[i])));
		most = std::max(most, d); sum += d; sq += double(d) * d; over1 += d > 1; over2 += d > 2;
	}
	const double n = double(w) * h * 3, mse = sq / n;
	std::printf("CMP max=%d mean=%.4f psnr=%.2f over1=%.5f%% over2=%.5f%%\n", most, sum / n, mse > 0 ? 10 * std::log10(255.0 * 255.0 / mse) : 999.0,
			100.0 * over1 / n, 100.0 * over2 / n);
	return 0;
}

struct Img { VkImage image{}; VkDeviceMemory memory{}; VkImageView view{}; };

int main(int argc, char **argv) {
	if (argc == 6 && !std::strcmp(argv[1], "cmp")) return compare(argv[2], argv[3], std::stoul(argv[4]), std::stoul(argv[5]));
	if (argc < 9) { std::fprintf(stderr, "usage: nisref SPV IN.rgba IN_W IN_H OUT_W OUT_H SHARPNESS OUT.rgba [BLOCK_H]\n"); return 1; }
	const uint32_t iw = std::stoul(argv[3]), ih = std::stoul(argv[4]), ow = std::stoul(argv[5]), oh = std::stoul(argv[6]);
	const uint32_t block_w = 32, block_h = argc > 9 ? std::stoul(argv[9]) : 24;
	NISConfig config{};
	if (!NVScalerUpdateConfig(config, std::stof(argv[7]), 0, 0, iw, ih, iw, ih, 0, 0, ow, oh, ow, oh, NISHDRMode::None)) return 4;
	auto input = slurp(argv[2]); if (input.size() != size_t(iw) * ih * 4) { std::fprintf(stderr, "input size\n"); return 3; }
	auto code = slurp(argv[1]);

	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_2; app.pApplicationName = "nisref";
	VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo = &app;
#ifdef __APPLE__
	const char *iext[] = {"VK_KHR_portability_enumeration", "VK_KHR_get_physical_device_properties2"};
	ic.flags = 0x00000001; ic.enabledExtensionCount = 2; ic.ppEnabledExtensionNames = iext;
#endif
	VkInstance inst; VK(vkCreateInstance(&ic, nullptr, &inst));
	uint32_t n = 1; VkPhysicalDevice phys; vkEnumeratePhysicalDevices(inst, &n, &phys); if (!n) return 3;
	VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(phys, &pr);
	VkPhysicalDeviceFeatures have; vkGetPhysicalDeviceFeatures(phys, &have);
	VkPhysicalDeviceShaderFloat16Int8Features f16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
	VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f2.pNext = &f16; vkGetPhysicalDeviceFeatures2(phys, &f2);
	std::printf("device=%s float16=%u write_without_format=%u shared=%u\n", pr.deviceName, f16.shaderFloat16, have.shaderStorageImageWriteWithoutFormat,
			pr.limits.maxComputeSharedMemorySize);
	f16.shaderInt8 = VK_FALSE;
	VkPhysicalDeviceFeatures want{}; want.shaderStorageImageWriteWithoutFormat = have.shaderStorageImageWriteWithoutFormat; f2.features = want;
	std::vector<const char *> dext;
	uint32_t ne = 0; vkEnumerateDeviceExtensionProperties(phys, nullptr, &ne, nullptr);
	std::vector<VkExtensionProperties> exts(ne); vkEnumerateDeviceExtensionProperties(phys, nullptr, &ne, exts.data());
	for (auto &e : exts) if (!std::strcmp(e.extensionName, "VK_KHR_portability_subset")) dext.push_back("VK_KHR_portability_subset");
	float prio = 1; VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qc.queueCount = 1; qc.pQueuePriorities = &prio;
	VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dc.pNext = &f2; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qc;
	dc.enabledExtensionCount = dext.size(); dc.ppEnabledExtensionNames = dext.data();
	VkDevice dev; VK(vkCreateDevice(phys, &dc, nullptr, &dev)); VkQueue q; vkGetDeviceQueue(dev, 0, 0, &q);
	VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
	auto type = [&](uint32_t bits, VkMemoryPropertyFlags want_) {
		for (uint32_t t = 0; t < mp.memoryTypeCount; t++) if ((bits >> t & 1) && (mp.memoryTypes[t].propertyFlags & want_) == want_) return t;
		std::fprintf(stderr, "no memory type\n"); std::exit(4);
	};
	VkCommandPoolCreateInfo cpc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; cpc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	VkCommandPool pool; VK(vkCreateCommandPool(dev, &cpc, nullptr, &pool));
	VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = pool; ca.commandBufferCount = 1;
	VkCommandBuffer cb; VK(vkAllocateCommandBuffers(dev, &ca, &cb));
	VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence fence; VK(vkCreateFence(dev, &fci, nullptr, &fence));
	auto begin = [&] { VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; VK(vkBeginCommandBuffer(cb, &bi)); };
	auto submit = [&] {
		VK(vkEndCommandBuffer(cb)); VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
		VK(vkQueueSubmit(q, 1, &si, fence)); VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, ~0ull)); VK(vkResetFences(dev, 1, &fence));
	};
	auto buffer = [&](VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer &b, VkDeviceMemory &m, void **map) {
		VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bc.size = size; bc.usage = usage; VK(vkCreateBuffer(dev, &bc, nullptr, &b));
		VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, b, &r);
		VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = r.size;
		ai.memoryTypeIndex = type(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
		VK(vkAllocateMemory(dev, &ai, nullptr, &m)); VK(vkBindBufferMemory(dev, b, m, 0)); VK(vkMapMemory(dev, m, 0, size, 0, map));
	};
	auto barrier = [&] {
		VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
	};
	// an image in GENERAL, filled from bytes (or not)
	auto image = [&](uint32_t w, uint32_t h, VkFormat f, size_t texel, const void *bytes, VkImageUsageFlags usage) {
		Img im;
		VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; c.imageType = VK_IMAGE_TYPE_2D; c.format = f; c.extent = {w, h, 1}; c.mipLevels = 1; c.arrayLayers = 1;
		c.samples = VK_SAMPLE_COUNT_1_BIT; c.tiling = VK_IMAGE_TILING_OPTIMAL; c.usage = usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		VK(vkCreateImage(dev, &c, nullptr, &im.image));
		VkMemoryRequirements r; vkGetImageMemoryRequirements(dev, im.image, &r);
		VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = r.size; ai.memoryTypeIndex = type(r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
		VK(vkAllocateMemory(dev, &ai, nullptr, &im.memory)); VK(vkBindImageMemory(dev, im.image, im.memory, 0));
		VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vc.image = im.image; vc.viewType = VK_IMAGE_VIEW_TYPE_2D; vc.format = f;
		vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; VK(vkCreateImageView(dev, &vc, nullptr, &im.view));
		const size_t size = size_t(w) * h * texel;
		VkBuffer b; VkDeviceMemory m; void *map; buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, b, m, &map);
		if (bytes) std::memcpy(map, bytes, size); else std::memset(map, 0, size);
		begin();
		VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; ib.image = im.image;
		ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
		VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {w, h, 1};
		vkCmdCopyBufferToImage(cb, b, im.image, VK_IMAGE_LAYOUT_GENERAL, 1, &cp); barrier(); submit();
		vkDestroyBuffer(dev, b, nullptr); vkFreeMemory(dev, m, nullptr);
		return im;
	};
	Img in = image(iw, ih, VK_FORMAT_R8G8B8A8_UNORM, 4, input.data(), VK_IMAGE_USAGE_SAMPLED_BIT);
	Img out = image(ow, oh, VK_FORMAT_R8G8B8A8_UNORM, 4, nullptr, VK_IMAGE_USAGE_STORAGE_BIT);
	Img cs = image(kFilterSize / 4, kPhaseCount, VK_FORMAT_R16G16B16A16_SFLOAT, 8, coef_scale_fp16, VK_IMAGE_USAGE_SAMPLED_BIT);
	Img cu = image(kFilterSize / 4, kPhaseCount, VK_FORMAT_R16G16B16A16_SFLOAT, 8, coef_usm_fp16, VK_IMAGE_USAGE_SAMPLED_BIT);
	VkBuffer ubo; VkDeviceMemory ubo_mem; void *ubo_map; buffer(sizeof config, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, ubo, ubo_mem, &ubo_map);
	std::memcpy(ubo_map, &config, sizeof config);
	VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; // as DeviceResources.cpp
	sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sci.minLod = -1000; sci.maxLod = 1000; sci.maxAnisotropy = 1;
	VkSampler sampler; VK(vkCreateSampler(dev, &sci, nullptr, &sampler));
	VkDescriptorSetLayoutBinding bl[6] = {
		{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
		{2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
		{4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
	VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; lc.bindingCount = 6; lc.pBindings = bl;
	VkDescriptorSetLayout layout; VK(vkCreateDescriptorSetLayout(dev, &lc, nullptr, &layout));
	VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; plc.setLayoutCount = 1; plc.pSetLayouts = &layout;
	VkPipelineLayout pl; VK(vkCreatePipelineLayout(dev, &plc, nullptr, &pl));
	VkDescriptorPoolSize ps[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
	VkDescriptorPoolCreateInfo dpc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpc.maxSets = 1; dpc.poolSizeCount = 4; dpc.pPoolSizes = ps;
	VkDescriptorPool dp; VK(vkCreateDescriptorPool(dev, &dpc, nullptr, &dp));
	VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = dp; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout;
	VkDescriptorSet set; VK(vkAllocateDescriptorSets(dev, &sa, &set));
	VkDescriptorBufferInfo bi{ubo, 0, sizeof config};
	VkDescriptorImageInfo ii[5] = {{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, in.view, VK_IMAGE_LAYOUT_GENERAL},
		{VK_NULL_HANDLE, out.view, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, cs.view, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, cu.view, VK_IMAGE_LAYOUT_GENERAL}};
	VkWriteDescriptorSet wr[6];
	for (int i = 0; i < 6; i++) {
		wr[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; wr[i].dstSet = set; wr[i].dstBinding = i; wr[i].descriptorCount = 1; wr[i].descriptorType = bl[i].descriptorType;
		if (i == 0) wr[i].pBufferInfo = &bi; else wr[i].pImageInfo = &ii[i - 1];
	}
	vkUpdateDescriptorSets(dev, 6, wr, 0, nullptr);
	VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; sm.codeSize = code.size(); sm.pCode = (const uint32_t *)code.data();
	VkShaderModule mod; VK(vkCreateShaderModule(dev, &sm, nullptr, &mod));
	VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
	cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main"}; cpi.layout = pl;
	VkPipeline pipe; VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipe));
	const size_t out_size = size_t(ow) * oh * 4;
	VkBuffer rb; VkDeviceMemory rm; void *rmap; buffer(out_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, rb, rm, &rmap);
	begin();
	vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
	vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, nullptr);
	vkCmdDispatch(cb, uint32_t(std::ceil(ow / float(block_w))), uint32_t(std::ceil(oh / float(block_h))), 1); // as NVScaler::dispatch
	barrier();
	VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {ow, oh, 1};
	vkCmdCopyImageToBuffer(cb, out.image, VK_IMAGE_LAYOUT_GENERAL, rb, 1, &cp); barrier();
	submit();
	std::ofstream(argv[8], std::ios::binary).write((const char *)rmap, out_size);
	std::printf("NISREF_DONE %ux%u -> %ux%u blocks %ux%u\n", iw, ih, ow, oh, block_w, block_h);
	return 0;
}
