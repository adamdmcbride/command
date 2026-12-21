#pragma once

// Vulkan timestamp runner shared by upchain (temporal) and upchain_next.
// The extended runner supports the following options for the NIS experiments.
//   - comp ... groups=GX,GY        dispatch GX x GY groups (NIS works in 32 x 24 blocks), else W/8 x H/8;
//   - ... needs=shared:BYTES,float16  a chain whose pass needs more shared memory than the device has, or
//     half precision it lacks, prints "SKIP" instead of making an invalid pipeline (the Pi has 16 KiB);
//   - per N                        timed chains per repetition (default 10; slow passes on the Pi: fewer);
//   - shaderFloat16 and 16-bit storage enabled where the device has them (NIS half precision),
//     and a "caps" line (float16, shared memory, push constant bytes) so a refused pass is explained;
//   - on macOS, the portability bits MoltenVK needs (the correctness check on the M5).
// Measurement only; it is not part of a game build.
//
//   upchain_next SPEC [chain ...]      runs every chain in SPEC (or only those named)
//
// SPEC lines (# starts a comment):
//   image NAME W H FORMAT FILL          FORMAT rgba8 rgba16f r32f rg16f r32ui
//                                       FILL none | noise | depth | motion | file:PATH (rgba8 W*H*4, sRGB) | raw:PATH (the image's bytes)
//                                       a file into rgba16f is made linear and scaled by 2 (some light above 1)
//   reps N                              timed repetitions of each chain (default 9), 10 chains per repetition
//   rest MS                             a pause before each repetition (keeps a small machine cool)
//   warm N                              untimed chains before the ten timed ones, same submission (default 10)
//   warm_ms MS                          before that, the chain again and again for MS (the clocks come up)
//   per N                               timed chains per repetition (default 10, at most 10)
//   chain NAME
//   comp SPV W H sample=IMG:lin|near,... store=IMG,... push=v,v,... [groups=GX,GY]
//   frag SPV W H sample=... attach=IMG,... push=...
//   dump IMG PATH                       (inside a chain) raw bytes of IMG after the chain ran once
// Bindings: the samples first (binding 0, 1, ...), then the stores. Fragment passes draw one
// triangle over W x H into their attachments, in order, location 0, 1, ...
// Push values: plain numbers are floats; u12 is the uint 12. At most 32 values.
// Output per chain: "CHAIN name total_ms=median min_ms max_ms" and one "PASS" line per pass.
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include <unistd.h>

#define VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { std::fprintf(stderr, "%s failed %d\n", #x, r_); std::exit(2); } } while (0)

namespace {

std::vector<char> slurp(const std::string &f) {
	std::ifstream s(f, std::ios::binary | std::ios::ate);
	if (!s) { std::fprintf(stderr, "no %s\n", f.c_str()); std::exit(3); }
	size_t n = s.tellg(); s.seekg(0);
	std::vector<char> v(n); s.read(v.data(), n);
	return v;
}

std::vector<std::string> split(const std::string &s, char by) {
	std::vector<std::string> out; std::string part; std::istringstream in(s);
	while (std::getline(in, part, by)) if (!part.empty()) out.push_back(part);
	return out;
}

uint16_t half(float f) {
	uint32_t x; std::memcpy(&x, &f, 4);
	uint32_t sign = (x >> 16) & 0x8000; int e = int((x >> 23) & 0xff) - 127 + 15; uint32_t m = x & 0x7fffff;
	if (e <= 0) return uint16_t(sign);
	if (e >= 31) return uint16_t(sign | 0x7c00);
	return uint16_t(sign | (e << 10) | (m >> 13));
}

float linear(float s) { return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f); }

struct Format { VkFormat vk; size_t bytes; };
const std::map<std::string, Format> formats = {
	{"rgba8", {VK_FORMAT_R8G8B8A8_UNORM, 4}}, {"rgba16f", {VK_FORMAT_R16G16B16A16_SFLOAT, 8}},
	{"r32f", {VK_FORMAT_R32_SFLOAT, 4}}, {"rg16f", {VK_FORMAT_R16G16_SFLOAT, 4}}, {"r32ui", {VK_FORMAT_R32_UINT, 4}},
};

struct Image {
	std::string name, format; uint32_t w = 0, h = 0; Format f{};
	VkImage image{}; VkDeviceMemory memory{}; VkImageView view{};
};

struct Pass {
	bool fragment = false; std::string spv; uint32_t w = 0, h = 0;
	std::vector<std::pair<std::string, bool>> samples; // name, nearest
	std::vector<std::string> outputs;                  // stores or attachments
	std::vector<uint32_t> push;
	uint32_t groups_x = 0, groups_y = 0;                // 0: (w + 7) / 8 x (h + 7) / 8
	uint32_t need_shared = 0; bool need_f16 = false;
	VkShaderModule module{}; VkDescriptorSetLayout layout{}; VkPipelineLayout pipeline_layout{}; VkPipeline pipeline{};
	VkDescriptorSet set{}; VkRenderPass render_pass{}; VkFramebuffer framebuffer{};
};

struct Chain { std::string name; std::vector<Pass> passes; std::vector<std::pair<std::string, std::string>> dumps; };

struct Gpu {
	VkInstance instance{}; VkPhysicalDevice physical{}; VkDevice device{}; VkQueue queue{};
	VkPhysicalDeviceMemoryProperties memory{}; double period = 1; uint32_t valid_bits = 64;
	VkCommandPool pool{}; VkCommandBuffer cb{}; VkFence fence{}; VkSampler samplers[2]{}; VkDescriptorPool descriptors{};
	VkShaderModule vertex{};

	uint32_t type(uint32_t bits, VkMemoryPropertyFlags want) {
		for (uint32_t t = 0; t < memory.memoryTypeCount; t++)
			if ((bits >> t & 1) && (memory.memoryTypes[t].propertyFlags & want) == want) return t;
		std::fprintf(stderr, "no memory type\n"); std::exit(4);
	}
	void begin() {
		VK(vkResetCommandBuffer(cb, 0));
		VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		VK(vkBeginCommandBuffer(cb, &bi));
	}
	void submit() {
		VK(vkEndCommandBuffer(cb));
		VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
		VK(vkQueueSubmit(queue, 1, &si, fence)); VK(vkWaitForFences(device, 1, &fence, VK_TRUE, ~0ull)); VK(vkResetFences(device, 1, &fence));
	}
	void everything() { // all earlier work is done and visible before the next
		VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
	}
	VkShaderModule module(const std::vector<char> &code) {
		VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; sm.codeSize = code.size(); sm.pCode = (const uint32_t *)code.data();
		VkShaderModule m; VK(vkCreateShaderModule(device, &sm, nullptr, &m)); return m;
	}
	void buffer(VkDeviceSize size, VkBuffer &b, VkDeviceMemory &m, void **map) {
		VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bc.size = size; bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VK(vkCreateBuffer(device, &bc, nullptr, &b));
		VkMemoryRequirements r; vkGetBufferMemoryRequirements(device, b, &r);
		VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = r.size;
		ai.memoryTypeIndex = type(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
		VK(vkAllocateMemory(device, &ai, nullptr, &m)); VK(vkBindBufferMemory(device, b, m, 0)); VK(vkMapMemory(device, m, 0, size, 0, map));
	}
};

void make_image(Gpu &g, Image &im) {
	VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(g.physical, im.f.vk, &fp);
	const VkFormatFeatureFlags has = fp.optimalTilingFeatures;
	VkImageUsageFlags use = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	if (has & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) use |= VK_IMAGE_USAGE_SAMPLED_BIT;
	if (has & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) use |= VK_IMAGE_USAGE_STORAGE_BIT;
	if (has & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) use |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; c.imageType = VK_IMAGE_TYPE_2D; c.format = im.f.vk; c.extent = {im.w, im.h, 1};
	c.mipLevels = 1; c.arrayLayers = 1; c.samples = VK_SAMPLE_COUNT_1_BIT; c.tiling = VK_IMAGE_TILING_OPTIMAL; c.usage = use;
	VK(vkCreateImage(g.device, &c, nullptr, &im.image));
	VkMemoryRequirements r; vkGetImageMemoryRequirements(g.device, im.image, &r);
	VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = r.size; ai.memoryTypeIndex = g.type(r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	VK(vkAllocateMemory(g.device, &ai, nullptr, &im.memory)); VK(vkBindImageMemory(g.device, im.image, im.memory, 0));
	VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vc.image = im.image; vc.viewType = VK_IMAGE_VIEW_TYPE_2D; vc.format = im.f.vk;
	vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	VK(vkCreateImageView(g.device, &vc, nullptr, &im.view));
	std::printf("image %s %ux%u %s%s%s%s\n", im.name.c_str(), im.w, im.h, im.format.c_str(), use & VK_IMAGE_USAGE_SAMPLED_BIT ? " sampled" : "",
			use & VK_IMAGE_USAGE_STORAGE_BIT ? " storage" : "", use & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ? " attachment" : "");
}

// Every image lives in GENERAL: sampled, stored and drawn into without layout changes.
void fill_image(Gpu &g, Image &im, const std::string &fill) {
	const size_t n = size_t(im.w) * im.h, size = n * im.f.bytes;
	std::vector<uint8_t> data(size, 0);
	std::mt19937 rng(1234);
	std::uniform_real_distribution<float> u(0.f, 1.f);
	std::vector<uint8_t> file;
	if (fill.rfind("raw:", 0) == 0) { // the image's own bytes
		auto f = slurp(fill.substr(4));
		if (f.size() != size) { std::fprintf(stderr, "%s: wrong size\n", fill.c_str()); std::exit(3); }
		std::memcpy(data.data(), f.data(), size);
	} else if (fill.rfind("file:", 0) == 0) {
		auto f = slurp(fill.substr(5));
		if (f.size() != n * 4) { std::fprintf(stderr, "%s: wrong size\n", fill.c_str()); std::exit(3); }
		file.assign(f.begin(), f.end());
	}
	for (size_t i = 0; i < n && fill.rfind("raw:", 0) != 0; i++) {
		float v[4] = {0, 0, 0, 1};
		const float x = float(i % im.w) / im.w, y = float(i / im.w) / im.h;
		if (!file.empty()) for (int k = 0; k < 4; k++) v[k] = file[i * 4 + k] / 255.f;
		else if (fill == "noise") for (float &k : v) k = u(rng);
		else if (fill == "depth") v[0] = 0.2f + 0.6f * (0.5f + 0.5f * std::sin(x * 31.f) * std::cos(y * 17.f)); // reversed-Z values inside the scene
		else if (fill == "motion") { v[0] = 0.002f * std::sin(y * 9.f); v[1] = 0.0015f * std::cos(x * 7.f); }
		uint8_t *p = data.data() + i * im.f.bytes;
		if (im.format == "rgba8") for (int k = 0; k < 4; k++) p[k] = uint8_t(std::lround(std::clamp(v[k], 0.f, 1.f) * 255.f));
		else if (im.format == "rgba16f") {
			for (int k = 0; k < 4; k++) {
				float c = !file.empty() && k < 3 ? linear(v[k]) * 2.f : v[k];
				uint16_t h = half(c); std::memcpy(p + k * 2, &h, 2);
			}
		} else if (im.format == "r32f") std::memcpy(p, &v[0], 4);
		else if (im.format == "rg16f") { uint16_t a = half(v[0]), b = half(v[1]); std::memcpy(p, &a, 2); std::memcpy(p + 2, &b, 2); }
		else if (im.format == "r32ui") { uint32_t w = uint32_t(v[0] * 2047.f) << 21 | uint32_t(v[1] * 2047.f) << 10 | uint32_t(v[2] * 1023.f); std::memcpy(p, &w, 4); }
	}
	VkBuffer b; VkDeviceMemory m; void *map; g.buffer(size, b, m, &map); std::memcpy(map, data.data(), size);
	g.begin();
	VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
	ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; ib.image = im.image;
	ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	vkCmdPipelineBarrier(g.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
	VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {im.w, im.h, 1};
	vkCmdCopyBufferToImage(g.cb, b, im.image, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
	g.everything();
	g.submit();
	vkDestroyBuffer(g.device, b, nullptr); vkFreeMemory(g.device, m, nullptr);
}

void build(Gpu &g, std::map<std::string, Image> &images, Pass &p) {
	auto image = [&](const std::string &n) -> Image & {
		auto it = images.find(n); if (it == images.end()) { std::fprintf(stderr, "no image %s\n", n.c_str()); std::exit(3); } return it->second;
	};
	std::vector<VkDescriptorSetLayoutBinding> bindings;
	for (size_t i = 0; i < p.samples.size(); i++)
		bindings.push_back({uint32_t(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_ALL, nullptr});
	if (!p.fragment)
		for (size_t i = 0; i < p.outputs.size(); i++)
			bindings.push_back({uint32_t(p.samples.size() + i), VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_ALL, nullptr});
	VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; lc.bindingCount = bindings.size(); lc.pBindings = bindings.data();
	VK(vkCreateDescriptorSetLayout(g.device, &lc, nullptr, &p.layout));
	VkPushConstantRange pcr{VK_SHADER_STAGE_ALL, 0, 128};
	VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; plc.setLayoutCount = 1; plc.pSetLayouts = &p.layout;
	plc.pushConstantRangeCount = 1; plc.pPushConstantRanges = &pcr;
	VK(vkCreatePipelineLayout(g.device, &plc, nullptr, &p.pipeline_layout));
	VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = g.descriptors; sa.descriptorSetCount = 1; sa.pSetLayouts = &p.layout;
	VK(vkAllocateDescriptorSets(g.device, &sa, &p.set));
	std::vector<VkDescriptorImageInfo> infos(bindings.size());
	std::vector<VkWriteDescriptorSet> writes(bindings.size());
	for (size_t i = 0; i < bindings.size(); i++) {
		const bool sampled = i < p.samples.size();
		Image &im = image(sampled ? p.samples[i].first : p.outputs[i - p.samples.size()]);
		infos[i] = {sampled ? g.samplers[p.samples[i].second] : VK_NULL_HANDLE, im.view, VK_IMAGE_LAYOUT_GENERAL};
		writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; writes[i].dstSet = p.set; writes[i].dstBinding = i; writes[i].descriptorCount = 1;
		writes[i].descriptorType = bindings[i].descriptorType; writes[i].pImageInfo = &infos[i];
	}
	vkUpdateDescriptorSets(g.device, writes.size(), writes.data(), 0, nullptr);
	p.module = g.module(slurp(p.spv));
	if (!p.fragment) {
		VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
		cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, p.module, "main"};
		cpi.layout = p.pipeline_layout;
		VK(vkCreateComputePipelines(g.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &p.pipeline));
		return;
	}
	std::vector<VkAttachmentDescription> att; std::vector<VkAttachmentReference> refs; std::vector<VkImageView> views;
	for (auto &o : p.outputs) {
		Image &im = image(o);
		att.push_back({0, im.f.vk, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
				VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL});
		refs.push_back({uint32_t(refs.size()), VK_IMAGE_LAYOUT_GENERAL});
		views.push_back(im.view);
	}
	VkSubpassDescription sub{}; sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sub.colorAttachmentCount = refs.size(); sub.pColorAttachments = refs.data();
	VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.attachmentCount = att.size(); rp.pAttachments = att.data(); rp.subpassCount = 1; rp.pSubpasses = &sub;
	VK(vkCreateRenderPass(g.device, &rp, nullptr, &p.render_pass));
	VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fb.renderPass = p.render_pass; fb.attachmentCount = views.size(); fb.pAttachments = views.data();
	fb.width = p.w; fb.height = p.h; fb.layers = 1;
	VK(vkCreateFramebuffer(g.device, &fb, nullptr, &p.framebuffer));
	VkPipelineShaderStageCreateInfo st[2] = {
		{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, g.vertex, "main"},
		{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, p.module, "main"}};
	VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
	VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkViewport vp{0, 0, float(p.w), float(p.h), 0, 1}; VkRect2D sc{{0, 0}, {p.w, p.h}};
	VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs.viewportCount = 1; vs.pViewports = &vp; vs.scissorCount = 1; vs.pScissors = &sc;
	VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1;
	VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	std::vector<VkPipelineColorBlendAttachmentState> blend(refs.size()); for (auto &b : blend) b.colorWriteMask = 0xf;
	VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = blend.size(); cb.pAttachments = blend.data();
	VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gp.stageCount = 2; gp.pStages = st; gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia;
	gp.pViewportState = &vs; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pColorBlendState = &cb; gp.layout = p.pipeline_layout; gp.renderPass = p.render_pass;
	VK(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &gp, nullptr, &p.pipeline));
}

void record(Gpu &g, Pass &p) {
	if (!p.fragment) {
		vkCmdBindPipeline(g.cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
		vkCmdBindDescriptorSets(g.cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline_layout, 0, 1, &p.set, 0, nullptr);
		vkCmdPushConstants(g.cb, p.pipeline_layout, VK_SHADER_STAGE_ALL, 0, p.push.size() * 4, p.push.data());
		vkCmdDispatch(g.cb, p.groups_x ? p.groups_x : (p.w + 7) / 8, p.groups_y ? p.groups_y : (p.h + 7) / 8, 1);
	} else {
		VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderPass = p.render_pass; rb.framebuffer = p.framebuffer; rb.renderArea = {{0, 0}, {p.w, p.h}};
		vkCmdBeginRenderPass(g.cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
		vkCmdBindPipeline(g.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
		vkCmdBindDescriptorSets(g.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline_layout, 0, 1, &p.set, 0, nullptr);
		vkCmdPushConstants(g.cb, p.pipeline_layout, VK_SHADER_STAGE_ALL, 0, p.push.size() * 4, p.push.data());
		vkCmdDraw(g.cb, 3, 1, 0, 0);
		vkCmdEndRenderPass(g.cb);
	}
	g.everything();
}

// A triangle over the target; uv in [0, 1] at location 0 (y down, as Vulkan's framebuffer).
const char *vertex_spv_path = "fullscreen.vert.spv";

} // namespace

static int run_chains(int argc, char **argv, bool extended) {
	if (argc < 2) { std::fprintf(stderr, "usage: upchain SPEC [chain ...]\n"); return 1; }
	std::vector<std::string> only(argv + 2, argv + argc);
	std::map<std::string, Image> images; std::vector<std::pair<std::string, std::string>> fills;
	std::vector<Chain> chains; uint32_t reps = 9, rest_ms = 0, warm = 10, warm_ms = 0, per_spec = 10;
	{
		std::ifstream in(argv[1]); std::string line; int number = 0;
		if (!in) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
		while (std::getline(in, line)) {
			number++;
			if (auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
			auto w = split(line, ' ');
			if (w.empty()) continue;
			auto bad = [&] { std::fprintf(stderr, "%s:%d: %s\n", argv[1], number, line.c_str()); std::exit(1); };
			auto number_of = [&](const std::string &s) {
				uint32_t value = 0;
				auto end = s.data() + s.size();
				auto parsed = std::from_chars(s.data(), end, value);
				if (parsed.ec != std::errc() || parsed.ptr != end) bad();
				return value;
			};
			if (w[0] == "image" && w.size() == 6) {
				Image im; im.name = w[1]; im.w = number_of(w[2]); im.h = number_of(w[3]); im.format = w[4];
				if (!im.w || !im.h || !formats.count(im.format) || images.count(im.name)) bad();
				im.f = formats.at(im.format);
				if (im.w > SIZE_MAX / im.h / im.f.bytes) bad();
				images[im.name] = im; fills.push_back({im.name, w[5]});
			} else if (w[0] == "reps" && w.size() == 2) reps = number_of(w[1]);
			else if (w[0] == "rest" && w.size() == 2) rest_ms = number_of(w[1]);
			else if (w[0] == "warm" && w.size() == 2) warm = number_of(w[1]);
			else if (w[0] == "warm_ms" && w.size() == 2) warm_ms = number_of(w[1]);
			else if (extended && w[0] == "per" && w.size() == 2) per_spec = std::min<uint32_t>(10, std::max<uint32_t>(1, number_of(w[1])));
			else if (w[0] == "chain" && w.size() == 2) chains.push_back({w[1]});
			else if ((w[0] == "comp" || w[0] == "frag") && w.size() >= 4 && !chains.empty()) {
				Pass p; p.fragment = w[0] == "frag"; p.spv = w[1]; p.w = number_of(w[2]); p.h = number_of(w[3]);
				for (size_t k = 4; k < w.size(); k++) {
					auto eq = w[k].find('='); if (eq == std::string::npos) bad();
					auto key = w[k].substr(0, eq); auto values = split(w[k].substr(eq + 1), ',');
					if (key == "sample") for (auto &v : values) { auto c = v.find(':'); p.samples.push_back({v.substr(0, c), c != std::string::npos && v.substr(c + 1) == "near"}); }
					else if (key == "store" || key == "attach") p.outputs = values;
					else if (extended && key == "groups" && values.size() == 2 && !p.fragment) { p.groups_x = number_of(values[0]); p.groups_y = number_of(values[1]); }
					else if (extended && key == "needs") for (auto &v : values) {
						if (v.rfind("shared:", 0) == 0) p.need_shared = number_of(v.substr(7));
						else if (v == "float16") p.need_f16 = true;
						else bad();
					}
					else if (key == "push") for (auto &v : values) {
						if (v[0] == 'u') p.push.push_back(number_of(v.substr(1)));
						else {
							char *end;
							float f = std::strtof(v.c_str(), &end);
							if (end != v.c_str() + v.size() || !std::isfinite(f)) bad();
							uint32_t bits;
							std::memcpy(&bits, &f, sizeof(bits));
							p.push.push_back(bits);
						}
					} else bad();
				}
				if (!p.w || !p.h || p.push.size() > 32) bad();
				while (p.push.size() < 32) p.push.push_back(0);
				chains.back().passes.push_back(p);
			} else if (w[0] == "dump" && w.size() == 3 && !chains.empty()) chains.back().dumps.push_back({w[1], w[2]});
			else bad();
		}
	}
	// Check the complete spec before creating a device. Images may be declared
	// after a pass, but every sample, attachment and dump must resolve.
	if (!reps || reps > UINT32_MAX - 2 || chains.empty()) {
		std::fprintf(stderr, "expected chains and a positive repetition count\n");
		return 1;
	}
	for (const Chain &c : chains) {
		if (c.passes.empty() || c.passes.size() > 6) {
			std::fprintf(stderr, "%s: expected 1 to 6 passes\n", c.name.c_str());
			return 1;
		}
		auto known = [&](const std::string &name) {
			if (images.count(name)) return true;
			std::fprintf(stderr, "%s: unknown image %s\n", c.name.c_str(), name.c_str());
			return false;
		};
		for (const Pass &pass : c.passes) {
			for (const auto &sample : pass.samples) if (!known(sample.first)) return 1;
			for (const auto &name : pass.outputs) if (!known(name)) return 1;
		}
		for (const auto &dump : c.dumps) if (!known(dump.first)) return 1;
	}

	Gpu g;
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = extended ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;
	app.pApplicationName = extended ? "upchain_next" : "upchain";
	VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo = &app;
#ifdef __APPLE__
	const char *instance_ext[] = {"VK_KHR_portability_enumeration", "VK_KHR_get_physical_device_properties2"};
	ic.flags = 0x00000001; // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
	ic.enabledExtensionCount = 2; ic.ppEnabledExtensionNames = instance_ext;
#endif
	VK(vkCreateInstance(&ic, nullptr, &g.instance));
	uint32_t n = 1;
	VkResult found = vkEnumeratePhysicalDevices(g.instance, &n, &g.physical);
	if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || !n) {
		std::fprintf(stderr, "no Vulkan device (result %d)\n", found);
		return 3;
	}
	VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(g.physical, &pr); g.period = pr.limits.timestampPeriod;
	uint32_t families = 0; vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &families, nullptr);
	if (!families) { std::fprintf(stderr, "no queue family\n"); return 3; }
	std::vector<VkQueueFamilyProperties> qf(families); vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &families, qf.data());
	g.valid_bits = qf[0].timestampValidBits;
	std::printf("device=%s driver=%u.%u.%u timestamp_ns=%.3f valid_bits=%u\n", pr.deviceName, VK_VERSION_MAJOR(pr.driverVersion), VK_VERSION_MINOR(pr.driverVersion),
			VK_VERSION_PATCH(pr.driverVersion), g.period, g.valid_bits);
	VkPhysicalDeviceFeatures have; vkGetPhysicalDeviceFeatures(g.physical, &have);
	VkPhysicalDeviceFeatures want{}; want.shaderStorageImageExtendedFormats = have.shaderStorageImageExtendedFormats;
	want.shaderStorageImageWriteWithoutFormat = have.shaderStorageImageWriteWithoutFormat;
	// half precision (NIS_USE_HALF_PRECISION): shaderFloat16 (VK_KHR_shader_float16_int8) and,
	// if there, 16-bit storage; both are asked for only when the device lists them
	uint32_t next = 0;
	VK(vkEnumerateDeviceExtensionProperties(g.physical, nullptr, &next, nullptr));
	std::vector<VkExtensionProperties> exts(next);
	if (next) VK(vkEnumerateDeviceExtensionProperties(g.physical, nullptr, &next, exts.data()));
	auto has_ext = [&](const char *e) { for (auto &x : exts) if (!std::strcmp(x.extensionName, e)) return true; return false; };
	std::vector<const char *> device_ext;
	VkPhysicalDeviceShaderFloat16Int8FeaturesKHR f16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
	VkPhysicalDevice16BitStorageFeatures s16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
	f16.pNext = &s16;
	VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f2.pNext = &f16;
	const bool f16_ext = extended && (has_ext("VK_KHR_shader_float16_int8") || pr.apiVersion >= VK_API_VERSION_1_2);
	if (f16_ext) vkGetPhysicalDeviceFeatures2(g.physical, &f2); else { f16.shaderFloat16 = VK_FALSE; s16 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES}; }
	if (f16_ext && has_ext("VK_KHR_shader_float16_int8")) device_ext.push_back("VK_KHR_shader_float16_int8");
	if (extended && has_ext("VK_KHR_16bit_storage")) device_ext.push_back("VK_KHR_16bit_storage");
	if (extended && has_ext("VK_KHR_storage_buffer_storage_class")) device_ext.push_back("VK_KHR_storage_buffer_storage_class");
	if (has_ext("VK_KHR_portability_subset")) device_ext.push_back("VK_KHR_portability_subset");
	f16.shaderInt8 = VK_FALSE; s16.uniformAndStorageBuffer16BitAccess = s16.storageInputOutput16 = VK_FALSE;
	if (extended) std::printf("caps float16=%u storage16=%u,%u shared_bytes=%u push_bytes=%u max_invocations=%u\n", f16.shaderFloat16, s16.storageBuffer16BitAccess,
			s16.storagePushConstant16, pr.limits.maxComputeSharedMemorySize, pr.limits.maxPushConstantsSize, pr.limits.maxComputeWorkGroupInvocations);
	if (pr.limits.maxPushConstantsSize < 128) { std::fprintf(stderr, "push constants: %u bytes < 128\n", pr.limits.maxPushConstantsSize); return 5; }
	f2.features = want;
	float prio = 1; VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qc.queueCount = 1; qc.pQueuePriorities = &prio;
	VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qc;
	dc.pNext = f16_ext ? (void *)&f2 : nullptr; dc.pEnabledFeatures = f16_ext ? nullptr : &want;
	dc.enabledExtensionCount = device_ext.size(); dc.ppEnabledExtensionNames = device_ext.data();
	VK(vkCreateDevice(g.physical, &dc, nullptr, &g.device)); vkGetDeviceQueue(g.device, 0, 0, &g.queue);
	vkGetPhysicalDeviceMemoryProperties(g.physical, &g.memory);
	VkCommandPoolCreateInfo cpc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; cpc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	VK(vkCreateCommandPool(g.device, &cpc, nullptr, &g.pool));
	VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = g.pool; ca.commandBufferCount = 1; VK(vkAllocateCommandBuffers(g.device, &ca, &g.cb));
	VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VK(vkCreateFence(g.device, &fci, nullptr, &g.fence));
	for (int i = 0; i < 2; i++) {
		VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; s.magFilter = s.minFilter = i ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; s.maxLod = 0;
		VK(vkCreateSampler(g.device, &s, nullptr, &g.samplers[i]));
	}
	VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 512}};
	VkDescriptorPoolCreateInfo dpc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpc.maxSets = 256; dpc.poolSizeCount = 2; dpc.pPoolSizes = ps;
	VK(vkCreateDescriptorPool(g.device, &dpc, nullptr, &g.descriptors));
	g.vertex = g.module(slurp(vertex_spv_path));
	for (auto &[name, fill] : fills) { make_image(g, images[name]); fill_image(g, images[name], fill); }
	VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qp.queryType = VK_QUERY_TYPE_TIMESTAMP; qp.queryCount = 64;
	VkQueryPool tq; VK(vkCreateQueryPool(g.device, &qp, nullptr, &tq));
	const uint32_t per = per_spec;
	const uint32_t shared_have = pr.limits.maxComputeSharedMemorySize; const bool f16_have = f16.shaderFloat16;
	const uint64_t mask = g.valid_bits >= 64 ? ~0ull : (1ull << g.valid_bits) - 1;
	for (auto &c : chains) {
		if (!only.empty() && std::find(only.begin(), only.end(), c.name) == only.end()) continue;
		std::string unmet;
		for (auto &p : c.passes) {
			if (p.need_shared > shared_have) unmet += " shared " + std::to_string(p.need_shared) + ">" + std::to_string(shared_have);
			if (p.need_f16 && !f16_have) unmet += " float16";
		}
		if (!unmet.empty()) { std::printf("SKIP %s needs%s\n", c.name.c_str(), unmet.c_str()); std::fflush(stdout); continue; }
		for (auto &p : c.passes) build(g, images, p);
		// one untimed run warms the caches and pipelines
		std::vector<std::vector<double>> pass_ms(c.passes.size()); std::vector<double> total;
		for (uint32_t r = 0; r < reps + 2; r++) {
			if (rest_ms) usleep(rest_ms * 1000); // (the Iris heats in seconds: the guard stops a run at 85 C)
			// then busy for warm_ms first, as in a game at 60 frames a second: the clocks are up when timing starts
			for (auto from = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - from < std::chrono::milliseconds(warm_ms);) {
				g.begin();
				for (auto &p : c.passes) record(g, p);
				g.submit();
			}
			g.begin(); vkCmdResetQueryPool(g.cb, tq, 0, 64);
			// a timestamp after every pass of every one of the ten chains (each pass is the mean of its ten)
			const uint32_t np = c.passes.size();
			// the same chains untimed first, in the same submission: the clocks are up when timing starts
			for (uint32_t k = 0; k < warm; k++)
				for (uint32_t i = 0; i < np; i++) record(g, c.passes[i]);
			vkCmdWriteTimestamp(g.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, tq, 0);
			for (uint32_t k = 0; k < per; k++)
				for (uint32_t i = 0; i < np; i++) {
					record(g, c.passes[i]);
					vkCmdWriteTimestamp(g.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, tq, 1 + k * np + i);
				}
			const uint32_t last = per * np; // (only written queries are read: waiting on others never ends)
			g.submit();
			uint64_t ts[64]; VK(vkGetQueryPoolResults(g.device, tq, 0, last + 1, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
			auto ms = [&](uint64_t a, uint64_t b) { return double((b - a) & mask) * g.period / 1e6; };
			if (r < 2) continue;
			total.push_back(ms(ts[0], ts[last]) / per);
			for (uint32_t i = 0; i < np; i++) {
				double sum = 0;
				for (uint32_t k = 0; k < per; k++) sum += ms(ts[k * np + i], ts[k * np + i + 1]);
				pass_ms[i].push_back(sum / per);
			}
		}
		auto median = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
		auto [lo, hi] = std::minmax_element(total.begin(), total.end());
		std::printf("CHAIN %s total_ms=%.4f min_ms=%.4f max_ms=%.4f reps=%zu\n", c.name.c_str(), median(total), *lo, *hi, total.size());
		for (size_t i = 0; i < c.passes.size(); i++)
			std::printf("PASS %s %zu %s %s %ux%u ms=%.4f\n", c.name.c_str(), i, c.passes[i].fragment ? "frag" : "comp", c.passes[i].spv.c_str(), c.passes[i].w, c.passes[i].h, median(pass_ms[i]));
		for (auto &[name, path] : c.dumps) {
			Image &im = images.at(name); const size_t size = size_t(im.w) * im.h * im.f.bytes;
			VkBuffer b; VkDeviceMemory m; void *map; g.buffer(size, b, m, &map);
			g.begin();
			VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {im.w, im.h, 1};
			vkCmdCopyImageToBuffer(g.cb, im.image, VK_IMAGE_LAYOUT_GENERAL, b, 1, &cp);
			g.everything(); g.submit();
			std::ofstream out(path, std::ios::binary);
			out.write((const char *)map, size);
			out.close();
			if (!out) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return 3; }
			vkDestroyBuffer(g.device, b, nullptr); vkFreeMemory(g.device, m, nullptr);
		}
		std::fflush(stdout);
		vkDeviceWaitIdle(g.device);
		for (auto &p : c.passes) {
			vkDestroyPipeline(g.device, p.pipeline, nullptr); vkDestroyShaderModule(g.device, p.module, nullptr);
			vkDestroyPipelineLayout(g.device, p.pipeline_layout, nullptr); vkDestroyDescriptorSetLayout(g.device, p.layout, nullptr);
			if (p.framebuffer) vkDestroyFramebuffer(g.device, p.framebuffer, nullptr);
			if (p.render_pass) vkDestroyRenderPass(g.device, p.render_pass, nullptr);
		}
		VK(vkResetDescriptorPool(g.device, g.descriptors, 0));
	}
	vkDeviceWaitIdle(g.device);
	std::printf("UPCHAIN_DONE\n");
	return 0;
}
