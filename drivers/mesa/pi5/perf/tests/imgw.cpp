// imgw: how fast V3DV writes a 1920x1080 image from compute (storage image / SSBO) versus a
// fragment pass, for several workgroup shapes. Each case records REPS passes in one command
// buffer (a barrier between passes), submits it, waits, and reports ms per pass from the wall
// clock and from the kernel's per-queue busy time (gpu_stats: csd / render). The images are read
// back at the end and hashed, so equal hashes = identical output.
//   imgw [filter]       (one line per case: IMGW case=... ms_wall=... ms_queue=... hash=...)
#include <vulkan/vulkan.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "imgw_spv.h"   // generated: arrays comp_<wx>x<wy>_<fmt>, ssbo_<wx>x<wy>, frag_<fmt>, vert

#define CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { std::fprintf(stderr, "FAIL %s = %d (line %d)\n", #x, r_, __LINE__); std::exit(1); } } while (0)

static const uint32_t W = 1920, H = 1080;
static int REPS = 40;
static VkDevice dev; static VkPhysicalDevice phys; static VkQueue queue; static uint32_t qfam;
static VkCommandPool pool; static VkInstance g_inst;
static std::vector<uint32_t> g_counters; static std::vector<std::string> g_counter_names; static bool g_perf = false;
static PFN_vkAcquireProfilingLockKHR pAcquire; static PFN_vkReleaseProfilingLockKHR pRelease;

static std::map<std::string, uint64_t> gpu_stats()
{
	std::map<std::string, uint64_t> m;
	for (int card = 0; card < 4; card++) {
		std::ifstream f("/sys/class/drm/card" + std::to_string(card) + "/device/gpu_stats");
		if (!f) continue;
		std::string line; std::getline(f, line);
		while (std::getline(f, line)) {
			std::istringstream s(line); std::string q; uint64_t ts, jobs, rt; s >> q >> ts >> jobs >> rt;
			m[q] = rt; m["ts"] = ts;
		}
	}
	return m;
}

static uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags want)
{
	VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
	for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
		if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
	std::fprintf(stderr, "no memory type\n"); std::exit(1);
}

struct Img { VkImage img; VkDeviceMemory mem; VkImageView view; VkFormat fmt; uint32_t bpp; };

static Img make_image(VkFormat fmt, uint32_t bpp, VkImageTiling tiling)
{
	Img r{}; r.fmt = fmt; r.bpp = bpp;
	VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	c.imageType = VK_IMAGE_TYPE_2D; c.format = fmt; c.extent = {W, H, 1}; c.mipLevels = 1; c.arrayLayers = 1;
	c.samples = VK_SAMPLE_COUNT_1_BIT; c.tiling = tiling;
	c.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
		(tiling == VK_IMAGE_TILING_OPTIMAL ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
	CHECK(vkCreateImage(dev, &c, nullptr, &r.img));
	VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, r.img, &mr);
	VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = mr.size;
	a.memoryTypeIndex = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	CHECK(vkAllocateMemory(dev, &a, nullptr, &r.mem)); CHECK(vkBindImageMemory(dev, r.img, r.mem, 0));
	VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; v.image = r.img; v.viewType = VK_IMAGE_VIEW_TYPE_2D;
	v.format = fmt; v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	CHECK(vkCreateImageView(dev, &v, nullptr, &r.view));
	return r;
}

struct Buf { VkBuffer buf; VkDeviceMemory mem; void *map; };
static Buf make_buffer(VkDeviceSize size, VkBufferUsageFlags use, bool host)
{
	Buf b{}; VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; c.size = size; c.usage = use;
	CHECK(vkCreateBuffer(dev, &c, nullptr, &b.buf));
	VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, b.buf, &mr);
	VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = mr.size;
	a.memoryTypeIndex = mem_type(mr.memoryTypeBits, host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	CHECK(vkAllocateMemory(dev, &a, nullptr, &b.mem)); CHECK(vkBindBufferMemory(dev, b.buf, b.mem, 0));
	if (host) CHECK(vkMapMemory(dev, b.mem, 0, size, 0, &b.map));
	return b;
}

static VkShaderModule module(const uint32_t *code, size_t bytes)
{
	VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; c.codeSize = bytes; c.pCode = code;
	VkShaderModule m; CHECK(vkCreateShaderModule(dev, &c, nullptr, &m)); return m;
}

static VkCommandBuffer begin()
{
	VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; a.commandPool = pool; a.commandBufferCount = 1;
	VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(dev, &a, &cb));
	VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	CHECK(vkBeginCommandBuffer(cb, &b)); return cb;
}

static double submit(VkCommandBuffer cb)
{
	CHECK(vkEndCommandBuffer(cb));
	VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO}; s.commandBufferCount = 1; s.pCommandBuffers = &cb;
	auto t0 = std::chrono::steady_clock::now();
	CHECK(vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE)); CHECK(vkQueueWaitIdle(queue));
	auto t1 = std::chrono::steady_clock::now();
	vkFreeCommandBuffers(dev, pool, 1, &cb);
	return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

static void barrier_img(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags sa, VkAccessFlags da,
	VkPipelineStageFlags ss, VkPipelineStageFlags ds)
{
	VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.oldLayout = from; b.newLayout = to; b.srcAccessMask = sa; b.dstAccessMask = da;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = img; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	vkCmdPipelineBarrier(cb, ss, ds, 0, 0, nullptr, 0, nullptr, 1, &b);
}

static uint64_t fnv(const uint8_t *p, size_t n) { uint64_t h = 1469598103934665603ull; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; } return h; }

// Copy an image (in GENERAL layout) to a host buffer and hash it in row order.
static uint64_t hash_image(const Img &im)
{
	size_t bytes = size_t(W) * H * im.bpp; Buf hb = make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
	VkCommandBuffer cb = begin();
	barrier_img(cb, im.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
		VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	VkBufferImageCopy r{}; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.imageExtent = {W, H, 1};
	vkCmdCopyImageToBuffer(cb, im.img, VK_IMAGE_LAYOUT_GENERAL, hb.buf, 1, &r); submit(cb);
	uint64_t h = fnv((const uint8_t *)hb.map, bytes);
	vkDestroyBuffer(dev, hb.buf, nullptr); vkFreeMemory(dev, hb.mem, nullptr);
	return h;
}

struct Case { std::string name; const uint32_t *code; size_t bytes; uint32_t wx, wy; VkFormat fmt; uint32_t bpp; int kind; VkImageTiling tiling; };
// kind 0: storage image compute, 1: SSBO compute (linear rows), 2: fragment pass into the image

static void run(const Case &c)
{
	VkDescriptorSetLayoutBinding bd{0, c.kind == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; dl.bindingCount = c.kind == 2 ? 0 : 1; dl.pBindings = &bd;
	VkDescriptorSetLayout dsl; CHECK(vkCreateDescriptorSetLayout(dev, &dl, nullptr, &dsl));
	VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8};
	VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pl.setLayoutCount = 1; pl.pSetLayouts = &dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pc;
	VkPipelineLayout layout; CHECK(vkCreatePipelineLayout(dev, &pl, nullptr, &layout));
	VkDescriptorPoolSize ps{bd.descriptorType, 1};
	VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
	VkDescriptorPool dpool; CHECK(vkCreateDescriptorPool(dev, &dp, nullptr, &dpool));
	VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; da.descriptorPool = dpool; da.descriptorSetCount = 1; da.pSetLayouts = &dsl;
	VkDescriptorSet set; CHECK(vkAllocateDescriptorSets(dev, &da, &set));

	Img im{}; Buf sb{}; size_t bytes = size_t(W) * H * c.bpp;
	if (c.kind == 1) sb = make_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
	else im = make_image(c.fmt, c.bpp, c.tiling);
	VkWriteDescriptorSet wd{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; wd.dstSet = set; wd.descriptorCount = 1; wd.descriptorType = bd.descriptorType;
	VkDescriptorImageInfo ii{VK_NULL_HANDLE, im.view, VK_IMAGE_LAYOUT_GENERAL}; VkDescriptorBufferInfo bi{sb.buf, 0, VK_WHOLE_SIZE};
	if (c.kind == 1) wd.pBufferInfo = &bi; else wd.pImageInfo = &ii;
	if (c.kind != 2) vkUpdateDescriptorSets(dev, 1, &wd, 0, nullptr);

	VkPipeline pipe; VkRenderPass rp = VK_NULL_HANDLE; VkFramebuffer fb = VK_NULL_HANDLE;
	VkShaderModule sm = module(c.code, c.bytes), vm = VK_NULL_HANDLE;
	if (c.kind != 2) {
		VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
		cp.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, sm, "main", nullptr}; cp.layout = layout;
		CHECK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cp, nullptr, &pipe));
	} else {
		VkAttachmentDescription at{0, c.fmt, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
			VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL};
		VkAttachmentReference ar{0, VK_IMAGE_LAYOUT_GENERAL};
		VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ar;
		VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rc.attachmentCount = 1; rc.pAttachments = &at; rc.subpassCount = 1; rc.pSubpasses = &sp;
		CHECK(vkCreateRenderPass(dev, &rc, nullptr, &rp));
		VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fc.renderPass = rp; fc.attachmentCount = 1; fc.pAttachments = &im.view; fc.width = W; fc.height = H; fc.layers = 1;
		CHECK(vkCreateFramebuffer(dev, &fc, nullptr, &fb));
		vm = module(vert, sizeof(vert));
		VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vm, "main", nullptr},
			{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sm, "main", nullptr}};
		VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
		VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		VkViewport vp{0, 0, float(W), float(H), 0, 1}; VkRect2D sc{{0, 0}, {W, H}};
		VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs.viewportCount = 1; vs.pViewports = &vp; vs.scissorCount = 1; vs.pScissors = &sc;
		VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1; rs.cullMode = VK_CULL_MODE_NONE;
		VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xf;
		VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cbs.attachmentCount = 1; cbs.pAttachments = &cba;
		VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gp.stageCount = 2; gp.pStages = st; gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia;
		gp.pViewportState = &vs; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pColorBlendState = &cbs; gp.layout = layout; gp.renderPass = rp;
		CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe));
	}

	// first: layout to GENERAL
	if (c.kind != 1) { VkCommandBuffer cb = begin(); barrier_img(cb, im.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT,
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT); submit(cb); }

	auto record_body = [&](VkCommandBuffer cb, int reps) {
		for (int r = 0; r < reps; r++) {
			uint32_t push[2] = {uint32_t(r), W};
			if (c.kind != 2) {
				vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
				vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
				vkCmdPushConstants(cb, layout, pc.stageFlags, 0, 8, push);
				vkCmdDispatch(cb, (W + c.wx - 1) / c.wx, (H + c.wy - 1) / c.wy, 1);
				VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
			} else {
				VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderPass = rp; rb.framebuffer = fb; rb.renderArea = {{0, 0}, {W, H}};
				vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
				vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
				vkCmdPushConstants(cb, layout, pc.stageFlags, 0, 8, push);
				vkCmdDraw(cb, 3, 1, 0, 0);
				vkCmdEndRenderPass(cb);
			}
		}
	};
	auto record = [&](int reps) { VkCommandBuffer cb = begin(); record_body(cb, reps); return cb; };
	auto record_q = [&](VkQueryPool qpool, int reps) { VkCommandBuffer cb = begin(); vkCmdBeginQuery(cb, qpool, 0, 0); record_body(cb, reps); vkCmdEndQuery(cb, qpool, 0); return cb; };
	submit(record(3));  // warm up (and clock up)
	auto g0 = gpu_stats();
	double wall = submit(record(REPS));
	auto g1 = gpu_stats();
	const char *q = c.kind == 2 ? "render" : "csd";
	double queue_ms = g0.count(q) ? (g1[q] - g0[q]) / 1e6 / REPS : -1;
	uint64_t h = 0;
	if (c.kind == 1) {
		Buf hb = make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true); VkCommandBuffer cb = begin();
		VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
		VkBufferCopy bc{0, 0, bytes}; vkCmdCopyBuffer(cb, sb.buf, hb.buf, 1, &bc); submit(cb);
		h = fnv((const uint8_t *)hb.map, bytes);
	} else h = hash_image(im);
	std::string ctr;
	if (g_perf && !g_counters.empty()) {
		VkQueryPoolPerformanceCreateInfoKHR pci{VK_STRUCTURE_TYPE_QUERY_POOL_PERFORMANCE_CREATE_INFO_KHR}; pci.queueFamilyIndex = 0;
		pci.counterIndexCount = uint32_t(g_counters.size()); pci.pCounterIndices = g_counters.data();
		VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qp.pNext = &pci; qp.queryType = VK_QUERY_TYPE_PERFORMANCE_QUERY_KHR; qp.queryCount = 1;
		VkQueryPool qpool; CHECK(vkCreateQueryPool(dev, &qp, nullptr, &qpool));
		auto pGetPasses = (PFN_vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR)vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR");
		uint32_t passes = 1; pGetPasses(phys, &pci, &passes);
		VkAcquireProfilingLockInfoKHR li{VK_STRUCTURE_TYPE_ACQUIRE_PROFILING_LOCK_INFO_KHR}; li.timeout = UINT64_MAX; CHECK(pAcquire(dev, &li));
		const int creps = 4;
		for (uint32_t pass = 0; pass < passes; pass++) {
			VkCommandBuffer cb = begin();
			vkCmdResetQueryPool(cb, qpool, 0, 1); CHECK(vkEndCommandBuffer(cb));
			VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
			VkPerformanceQuerySubmitInfoKHR ps{VK_STRUCTURE_TYPE_PERFORMANCE_QUERY_SUBMIT_INFO_KHR}; ps.counterPassIndex = pass; si.pNext = &ps;
			CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); CHECK(vkQueueWaitIdle(queue)); vkFreeCommandBuffers(dev, pool, 1, &cb);
			VkCommandBuffer wb = record_q(qpool, creps); CHECK(vkEndCommandBuffer(wb));
			si.pCommandBuffers = &wb; CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); CHECK(vkQueueWaitIdle(queue)); vkFreeCommandBuffers(dev, pool, 1, &wb);
		}
		std::vector<VkPerformanceCounterResultKHR> res(g_counters.size());
		CHECK(vkGetQueryPoolResults(dev, qpool, 0, 1, res.size() * sizeof(res[0]), res.data(), res.size() * sizeof(res[0]), VK_QUERY_RESULT_WAIT_BIT));
		pRelease(dev); vkDestroyQueryPool(dev, qpool, nullptr);
		for (size_t i = 0; i < res.size(); i++) ctr += " " + g_counter_names[i] + "=" + std::to_string((unsigned long long)(res[i].uint64 / creps));
	}
	double mpix = double(W) * H / 1e6;
	std::printf("IMGW case=%s ms_wall=%.3f ms_queue=%.3f ns_per_px=%.2f hash=%016llx%s\n", c.name.c_str(), wall / REPS, queue_ms,
		queue_ms > 0 ? queue_ms * 1e6 / (mpix * 1e6) : wall / REPS * 1e6 / (mpix * 1e6), (unsigned long long)h, ctr.c_str());
	std::fflush(stdout);
	vkDeviceWaitIdle(dev);
}

int main(int argc, char **argv)
{
	const char *filter = argc > 1 ? argv[1] : "";
	if (getenv("IMGW_REPS")) REPS = atoi(getenv("IMGW_REPS"));
	VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion = VK_API_VERSION_1_1; ai.pApplicationName = "imgw";
	VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo = &ai;
	CHECK(vkCreateInstance(&ic, nullptr, &g_inst)); VkInstance inst = g_inst;
	uint32_t n = 1; CHECK(vkEnumeratePhysicalDevices(inst, &n, &phys) == VK_INCOMPLETE ? VK_SUCCESS : VK_SUCCESS);
	VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(phys, &pr);
	std::printf("device=%s driver=0x%x reps=%d size=%ux%u\n", pr.deviceName, pr.driverVersion, REPS, W, H);
	float prio = 1; VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qc.queueFamilyIndex = qfam = 0; qc.queueCount = 1; qc.pQueuePriorities = &prio;
	VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qc;
	VkPhysicalDevicePerformanceQueryFeaturesKHR pf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PERFORMANCE_QUERY_FEATURES_KHR}; pf.performanceCounterQueryPools = VK_TRUE;
	const char *ext = VK_KHR_PERFORMANCE_QUERY_EXTENSION_NAME;
	const char *want = getenv("IMGW_COUNTERS");
	if (want && *want) {
		g_perf = true; dc.pNext = &pf; dc.enabledExtensionCount = 1; dc.ppEnabledExtensionNames = &ext;
		auto pEnum = (PFN_vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR)vkGetInstanceProcAddr(inst, "vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR");
		uint32_t nc = 0; pEnum(phys, 0, &nc, nullptr, nullptr);
		std::vector<VkPerformanceCounterKHR> cs(nc, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_KHR}); std::vector<VkPerformanceCounterDescriptionKHR> ds(nc, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_DESCRIPTION_KHR});
		pEnum(phys, 0, &nc, cs.data(), ds.data());
		std::string w = std::string(",") + want + ",";
		for (uint32_t i = 0; i < nc; i++) {
			if (!strcmp(want, "list")) std::printf("COUNTER %u %s\n", i, ds[i].name);
			else if (w.find("," + std::string(ds[i].name) + ",") != std::string::npos) { g_counters.push_back(i); g_counter_names.push_back(ds[i].name); }
		}
		if (!strcmp(want, "list")) return 0;
	}
	CHECK(vkCreateDevice(phys, &dc, nullptr, &dev)); vkGetDeviceQueue(dev, 0, 0, &queue);
	pAcquire = (PFN_vkAcquireProfilingLockKHR)vkGetDeviceProcAddr(dev, "vkAcquireProfilingLockKHR"); pRelease = (PFN_vkReleaseProfilingLockKHR)vkGetDeviceProcAddr(dev, "vkReleaseProfilingLockKHR");
	VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pc.queueFamilyIndex = 0; CHECK(vkCreateCommandPool(dev, &pc, nullptr, &pool));
	std::vector<Case> cases = {
#include "imgw_cases.inc"
	};
	for (auto &c : cases) if (std::strstr(c.name.c_str(), filter)) run(c);
	std::printf("IMGW_DONE\n");
	return 0;
}
