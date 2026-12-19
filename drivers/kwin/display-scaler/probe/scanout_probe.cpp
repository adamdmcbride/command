// Command display-scaler probe (R-0670).
//
// Presents a 3D-world stand-in and a HUD three ways on a Wayland compositor:
//   display : world swapchain at the internal size on the main surface, scaled to
//             the output by wp_viewporter (the compositor may give it a scaled
//             KMS plane); HUD in its own native-size ARGB subsurface above it.
//   shader  : world rendered at the internal size into an offscreen image, then a
//             bilinear upscale pass to the native swapchain, HUD drawn on top.
//   native  : world rendered at the output size, HUD drawn on top.
//   whole   : world and HUD in one swapchain at the internal size, scaled by the
//             compositor/display (the panel-fitter path: HUD rides the scaler).
//
// GPU time is read from DRM fdinfo (drm-engine-*) for this process and, with
// --compositor-pid, for the compositor, so composition work is counted too.
// Ideas taken from kmscube (fixed-function frame loop), weston's simple-dmabuf
// clients (subsurface + viewporter) and gamescope's split of game and overlay
// planes. Build: see build.sh.
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <vulkan/vulkan.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "presentation-time-client-protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

[[noreturn]] void die(const char *what, long code = 0) {
	fprintf(stderr, "PROBE_FAIL %s %ld\n", what, code);
	exit(2);
}
#define VKC(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) die(#x, r_); } while (0)

struct Options {
	std::string mode = "display";
	uint32_t world_w = 1280, world_h = 720;
	int warm = 120, frames = 600, load = 6;
	bool mailbox = false;
	int compositor = 0;
	std::string at_mid, at_start, at_end, shaders = ".";
};

// ---- GPU time from fdinfo -------------------------------------------------
// Sum drm-engine-* ns over distinct (driver, client-id) pairs of one process.
double gpu_ns(int pid) {
	const std::string dir = "/proc/" + (pid ? std::to_string(pid) : std::string("self")) + "/fdinfo";
	DIR *d = opendir(dir.c_str());
	if (!d) return -1;
	std::map<std::string, double> clients;
	while (dirent *e = readdir(d)) {
		if (e->d_name[0] == '.') continue;
		std::ifstream f(dir + "/" + e->d_name);
		std::string line, driver, id;
		double ns = 0;
		bool drm = false;
		while (std::getline(f, line)) {
			if (line.rfind("drm-driver:", 0) == 0) { drm = true; driver = line.substr(11); }
			else if (line.rfind("drm-client-id:", 0) == 0) id = line.substr(14);
			else if (line.rfind("drm-engine-", 0) == 0 && line.rfind("drm-engine-capacity", 0) != 0) {
				const size_t c = line.find(':');
				ns += atof(line.c_str() + c + 1);
			}
		}
		if (drm && !id.empty()) clients[driver + id] = std::max(clients[driver + id], ns);
	}
	closedir(d);
	double sum = 0;
	for (auto &[k, v] : clients) sum += v;
	return sum;
}

// ---- Wayland ----------------------------------------------------------------
struct Way {
	wl_display *display = nullptr;
	wl_compositor *compositor = nullptr;
	wl_subcompositor *subcompositor = nullptr;
	xdg_wm_base *wm = nullptr;
	wp_viewporter *viewporter = nullptr;
	wp_presentation *presentation = nullptr;
	wl_surface *main = nullptr, *hud = nullptr;
	wl_subsurface *sub = nullptr;
	wp_viewport *view = nullptr;
	xdg_surface *xs = nullptr;
	xdg_toplevel *top = nullptr;
	int32_t w = 0, h = 0;
	bool configured = false, closed = false;
};

void reg_global(void *data, wl_registry *r, uint32_t name, const char *iface, uint32_t version) {
	Way *w = static_cast<Way *>(data);
	if (!strcmp(iface, wl_compositor_interface.name)) w->compositor = (wl_compositor *)wl_registry_bind(r, name, &wl_compositor_interface, std::min(version, 4u));
	else if (!strcmp(iface, wl_subcompositor_interface.name)) w->subcompositor = (wl_subcompositor *)wl_registry_bind(r, name, &wl_subcompositor_interface, 1);
	else if (!strcmp(iface, xdg_wm_base_interface.name)) w->wm = (xdg_wm_base *)wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	else if (!strcmp(iface, wp_presentation_interface.name)) w->presentation = (wp_presentation *)wl_registry_bind(r, name, &wp_presentation_interface, 1);
	else if (!strcmp(iface, wp_viewporter_interface.name)) w->viewporter = (wp_viewporter *)wl_registry_bind(r, name, &wp_viewporter_interface, 1);
}
void reg_remove(void *, wl_registry *, uint32_t) {}
const wl_registry_listener reg_listener = {reg_global, reg_remove};
void wm_ping(void *, xdg_wm_base *wm, uint32_t serial) { xdg_wm_base_pong(wm, serial); }
const xdg_wm_base_listener wm_listener = {wm_ping};
void xs_configure(void *data, xdg_surface *s, uint32_t serial) {
	xdg_surface_ack_configure(s, serial);
	static_cast<Way *>(data)->configured = true;
}
const xdg_surface_listener xs_listener = {xs_configure};
void top_configure(void *data, xdg_toplevel *, int32_t w, int32_t h, wl_array *) {
	Way *way = static_cast<Way *>(data);
	if (w > 0 && h > 0) { way->w = w; way->h = h; }
}
void top_close(void *data, xdg_toplevel *) { static_cast<Way *>(data)->closed = true; }
void top_bounds(void *, xdg_toplevel *, int32_t, int32_t) {}
void top_caps(void *, xdg_toplevel *, wl_array *) {}
const xdg_toplevel_listener top_listener = {top_configure, top_close, top_bounds, top_caps};

// ---- Vulkan -----------------------------------------------------------------
struct Swap {
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	VkSwapchainKHR chain = VK_NULL_HANDLE;
	VkFormat format = VK_FORMAT_UNDEFINED;
	VkExtent2D extent{};
	std::vector<VkImage> images;
	std::vector<VkImageView> views;
	std::vector<VkFramebuffer> fbs;
	VkSemaphore acquired[2]{};
	std::vector<VkSemaphore> done; // per image
	uint32_t index = 0;
};

struct Push {
	float size[2];
	float time;
	int load;
	float src[2];
	float pad[2];
};

struct Vk {
	VkInstance instance;
	VkPhysicalDevice gpu;
	VkDevice device;
	uint32_t family = 0;
	VkQueue queue;
	VkCommandPool pool;
	VkCommandBuffer cmd[2];
	VkFence fence[2];
	VkSampler sampler;
	VkQueryPool queries = VK_NULL_HANDLE;
	float period = 1;
	bool timestamps = false;
	VkDescriptorSetLayout dsl;
	VkPipelineLayout layout;
	VkDescriptorPool dpool;
	VkDescriptorSet set;
	VkImage world = VK_NULL_HANDLE;
	VkDeviceMemory world_mem;
	VkImageView world_view;
	VkFramebuffer world_fb;
	VkRenderPass rp_world_offscreen = VK_NULL_HANDLE, rp_present = VK_NULL_HANDLE, rp_hud = VK_NULL_HANDLE;
	VkPipeline p_world_off = VK_NULL_HANDLE, p_world = VK_NULL_HANDLE, p_upscale = VK_NULL_HANDLE, p_hud = VK_NULL_HANDLE, p_hud_alone = VK_NULL_HANDLE;
};

std::vector<char> file(const std::string &path) {
	std::ifstream f(path, std::ios::binary);
	if (!f) die(("missing " + path).c_str());
	return {std::istreambuf_iterator<char>(f), {}};
}

VkShaderModule module(Vk &v, const std::string &path) {
	auto code = file(path);
	VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	ci.codeSize = code.size();
	ci.pCode = reinterpret_cast<const uint32_t *>(code.data());
	VkShaderModule m;
	VKC(vkCreateShaderModule(v.device, &ci, nullptr, &m));
	return m;
}

VkRenderPass render_pass(Vk &v, VkFormat format, VkAttachmentLoadOp load, VkImageLayout final_layout) {
	VkAttachmentDescription a{};
	a.format = format;
	a.samples = VK_SAMPLE_COUNT_1_BIT;
	a.loadOp = load;
	a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	a.finalLayout = final_layout;
	VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkSubpassDescription sp{};
	sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	sp.colorAttachmentCount = 1;
	sp.pColorAttachments = &ref;
	VkSubpassDependency dep[2]{};
	dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	dep[0].dstSubpass = 0;
	dep[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	dep[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
	dep[1] = dep[0];
	dep[1].srcSubpass = 0;
	dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
	ci.attachmentCount = 1;
	ci.pAttachments = &a;
	ci.subpassCount = 1;
	ci.pSubpasses = &sp;
	ci.dependencyCount = 2;
	ci.pDependencies = dep;
	VkRenderPass rp;
	VKC(vkCreateRenderPass(v.device, &ci, nullptr, &rp));
	return rp;
}

VkPipeline pipeline(Vk &v, VkRenderPass rp, const std::string &vs, const std::string &fs, bool blend) {
	VkShaderModule m[2] = {module(v, vs), module(v, fs)};
	VkPipelineShaderStageCreateInfo st[2]{};
	for (int i = 0; i < 2; i++) {
		st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		st[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
		st[i].module = m[i];
		st[i].pName = "main";
	}
	VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
	VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
	vp.viewportCount = 1;
	vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.lineWidth = 1;
	VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineColorBlendAttachmentState ba{};
	ba.colorWriteMask = 0xf;
	if (blend) { // premultiplied alpha over
		ba.blendEnable = VK_TRUE;
		ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		ba.colorBlendOp = VK_BLEND_OP_ADD;
		ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		ba.alphaBlendOp = VK_BLEND_OP_ADD;
	}
	VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
	cb.attachmentCount = 1;
	cb.pAttachments = &ba;
	VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
	VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
	ds.dynamicStateCount = 2;
	ds.pDynamicStates = dyn;
	VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
	ci.stageCount = 2;
	ci.pStages = st;
	ci.pVertexInputState = &vi;
	ci.pInputAssemblyState = &ia;
	ci.pViewportState = &vp;
	ci.pRasterizationState = &rs;
	ci.pMultisampleState = &ms;
	ci.pColorBlendState = &cb;
	ci.pDynamicState = &ds;
	ci.layout = v.layout;
	ci.renderPass = rp;
	VkPipeline p;
	VKC(vkCreateGraphicsPipelines(v.device, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
	vkDestroyShaderModule(v.device, m[0], nullptr);
	vkDestroyShaderModule(v.device, m[1], nullptr);
	return p;
}

void make_swap(Vk &v, Way &w, Swap &s, wl_surface *surface, VkExtent2D extent, bool alpha, bool mailbox) {
	const VkSwapchainKHR old = s.chain;
	if (old) { // rebuild: the compositor asked for other buffers (new dmabuf feedback, e.g. a scanout tranche)
		vkDeviceWaitIdle(v.device);
		for (auto fb : s.fbs) vkDestroyFramebuffer(v.device, fb, nullptr);
		for (auto view : s.views) vkDestroyImageView(v.device, view, nullptr);
		for (auto a : s.acquired) vkDestroySemaphore(v.device, a, nullptr);
		for (auto d : s.done) vkDestroySemaphore(v.device, d, nullptr);
		s.fbs.clear(); s.views.clear(); s.done.clear(); s.images.clear();
	} else {
		VkWaylandSurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR};
		sci.display = w.display;
		sci.surface = surface;
		VKC(vkCreateWaylandSurfaceKHR(v.instance, &sci, nullptr, &s.surface));
	}
	VkBool32 ok = VK_FALSE;
	VKC(vkGetPhysicalDeviceSurfaceSupportKHR(v.gpu, v.family, s.surface, &ok));
	if (!ok) die("present unsupported");
	VkSurfaceCapabilitiesKHR caps;
	VKC(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v.gpu, s.surface, &caps));
	uint32_t n = 0;
	vkGetPhysicalDeviceSurfaceFormatsKHR(v.gpu, s.surface, &n, nullptr);
	std::vector<VkSurfaceFormatKHR> formats(n);
	vkGetPhysicalDeviceSurfaceFormatsKHR(v.gpu, s.surface, &n, formats.data());
	s.format = formats[0].format;
	for (auto &f : formats) if (f.format == VK_FORMAT_B8G8R8A8_UNORM) s.format = f.format;
	const VkCompositeAlphaFlagBitsKHR want = alpha ? VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	if (!(caps.supportedCompositeAlpha & want)) die("composite alpha unsupported", caps.supportedCompositeAlpha);
	s.extent = extent;
	VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
	ci.surface = s.surface;
	ci.minImageCount = std::max(3u, caps.minImageCount);
	if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
	ci.imageFormat = s.format;
	ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	ci.imageExtent = extent;
	ci.imageArrayLayers = 1;
	ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
	ci.compositeAlpha = want;
	ci.presentMode = mailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
	ci.clipped = VK_TRUE;
	ci.oldSwapchain = old;
	VKC(vkCreateSwapchainKHR(v.device, &ci, nullptr, &s.chain));
	if (old) vkDestroySwapchainKHR(v.device, old, nullptr);
	vkGetSwapchainImagesKHR(v.device, s.chain, &n, nullptr);
	s.images.resize(n);
	vkGetSwapchainImagesKHR(v.device, s.chain, &n, s.images.data());
	VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	for (auto &a : s.acquired) VKC(vkCreateSemaphore(v.device, &sem, nullptr, &a));
	s.done.resize(n);
	for (auto &d : s.done) VKC(vkCreateSemaphore(v.device, &sem, nullptr, &d));
	for (VkImage image : s.images) {
		VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
		vci.image = image;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vci.format = s.format;
		vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		VkImageView view;
		VKC(vkCreateImageView(v.device, &vci, nullptr, &view));
		s.views.push_back(view);
	}
}

void make_fbs(Vk &v, Swap &s, VkRenderPass rp) {
	for (VkImageView view : s.views) {
		VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
		fci.renderPass = rp;
		fci.attachmentCount = 1;
		fci.pAttachments = &view;
		fci.width = s.extent.width;
		fci.height = s.extent.height;
		fci.layers = 1;
		VkFramebuffer fb;
		VKC(vkCreateFramebuffer(v.device, &fci, nullptr, &fb));
		s.fbs.push_back(fb);
	}
}

void begin(VkCommandBuffer c, VkRenderPass rp, VkFramebuffer fb, VkExtent2D e, bool clear) {
	VkClearValue cv{};
	VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
	bi.renderPass = rp;
	bi.framebuffer = fb;
	bi.renderArea.extent = e;
	bi.clearValueCount = clear ? 1 : 0;
	bi.pClearValues = &cv;
	vkCmdBeginRenderPass(c, &bi, VK_SUBPASS_CONTENTS_INLINE);
	VkViewport vp{0, 0, float(e.width), float(e.height), 0, 1};
	VkRect2D sc{{0, 0}, e};
	vkCmdSetViewport(c, 0, 1, &vp);
	vkCmdSetScissor(c, 0, 1, &sc);
}

void draw(Vk &v, VkCommandBuffer c, VkPipeline p, Push push, uint32_t vertices) {
	vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
	vkCmdPushConstants(c, v.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push), &push);
	vkCmdDraw(c, vertices, 1, 0, 0);
}

constexpr uint32_t HUD_RECTS = 6; // hud.vert

// wp_presentation feedback per surface: ZERO_COPY means the buffer went to a plane untouched.
struct Seen { int presented = 0, zero_copy = 0, discarded = 0; bool counting = false; };
void fb_sync(void *, struct wp_presentation_feedback *, wl_output *) {}
void fb_presented(void *data, struct wp_presentation_feedback *f, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t flags) {
	Seen *s = static_cast<Seen *>(data);
	if (s->counting) { s->presented++; if (flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY) s->zero_copy++; }
	wp_presentation_feedback_destroy(f);
}
void fb_discarded(void *data, struct wp_presentation_feedback *f) {
	Seen *s = static_cast<Seen *>(data);
	if (s->counting) s->discarded++;
	wp_presentation_feedback_destroy(f);
}
const struct wp_presentation_feedback_listener fb_listener = {fb_sync, fb_presented, fb_discarded};

// A HUD layer: its own subsurface and swapchain at native pixels, over one HUD rectangle (or all of it).
struct Hud { wl_surface *surface = nullptr; wl_subsurface *sub = nullptr; Swap swap; int x = 0, y = 0; VkExtent2D extent{}; Seen seen; };

} // namespace

int main(int argc, char **argv) {
	Options o;
	for (int i = 1; i < argc; i++) {
		std::string a = argv[i];
		auto next = [&]() -> std::string { if (i + 1 >= argc) die("missing value"); return argv[++i]; };
		if (a == "--mode") o.mode = next();
		else if (a == "--world") { std::string s = next(); sscanf(s.c_str(), "%ux%u", &o.world_w, &o.world_h); }
		else if (a == "--warm") o.warm = atoi(next().c_str());
		else if (a == "--frames") o.frames = atoi(next().c_str());
		else if (a == "--load") o.load = atoi(next().c_str());
		else if (a == "--mailbox") o.mailbox = true;
		else if (a == "--compositor-pid") o.compositor = atoi(next().c_str());
		else if (a == "--at-mid") o.at_mid = next();
		else if (a == "--at-start") o.at_start = next();
		else if (a == "--at-end") o.at_end = next();
		else if (a == "--shaders") o.shaders = next();
		else die(("unknown option " + a).c_str());
	}
	const bool split = o.mode == "split"; // display, with the HUD as one plane per HUD panel
	const bool display = o.mode == "display" || split, shader = o.mode == "shader", whole = o.mode == "whole";
	if (!display && !shader && !whole && o.mode != "native") die("mode must be display, split, shader, native or whole");

	Way w;
	w.display = wl_display_connect(nullptr);
	if (!w.display) die("no wayland display");
	wl_registry *reg = wl_display_get_registry(w.display);
	wl_registry_add_listener(reg, &reg_listener, &w);
	wl_display_roundtrip(w.display);
	if (!w.compositor || !w.wm) die("compositor lacks wl_compositor or xdg_wm_base");
	if ((display || whole) && !w.viewporter) die("compositor lacks wp_viewporter");
	if (display && !w.subcompositor) die("compositor lacks wl_subcompositor");
	xdg_wm_base_add_listener(w.wm, &wm_listener, nullptr);
	w.main = wl_compositor_create_surface(w.compositor);
	w.xs = xdg_wm_base_get_xdg_surface(w.wm, w.main);
	xdg_surface_add_listener(w.xs, &xs_listener, &w);
	w.top = xdg_surface_get_toplevel(w.xs);
	xdg_toplevel_add_listener(w.top, &top_listener, &w);
	xdg_toplevel_set_title(w.top, "Command display scaler probe");
	xdg_toplevel_set_app_id(w.top, "command-scanout-probe");
	xdg_toplevel_set_fullscreen(w.top, nullptr);
	wl_surface_commit(w.main);
	while (!w.configured || !w.w) if (wl_display_dispatch(w.display) < 0) die("wayland dispatch");
	const VkExtent2D out{uint32_t(w.w), uint32_t(w.h)};
	const VkExtent2D world = o.mode == "native" ? out : VkExtent2D{o.world_w, o.world_h};
	if (display || whole) {
		w.view = wp_viewporter_get_viewport(w.viewporter, w.main);
		wp_viewport_set_destination(w.view, w.w, w.h);
	}
	std::vector<Hud> huds;
	if (display) {
		// The panels of hud.vert (fractions of the output); the minimap blip lies inside the minimap.
		const float R[5][4] = {{0, 0, 1, 0.035f}, {0, 0.74f, 0.20f, 1}, {0.82f, 0.45f, 1, 1}, {0.25f, 0.86f, 0.75f, 1}, {0.40f, 0.40f, 0.58f, 0.47f}};
		const int count = split ? 5 : 1;
		huds.resize(count);
		for (int i = 0; i < count; i++) {
			Hud &h = huds[i];
			if (split) {
				h.x = int(std::floor(R[i][0] * w.w)); h.y = int(std::floor(R[i][1] * w.h));
				h.extent = {uint32_t(std::ceil(R[i][2] * w.w)) - h.x, uint32_t(std::ceil(R[i][3] * w.h)) - h.y};
			} else {
				h.extent = {uint32_t(w.w), uint32_t(w.h)};
			}
			h.surface = wl_compositor_create_surface(w.compositor);
			h.sub = wl_subcompositor_get_subsurface(w.subcompositor, h.surface, w.main);
			wl_subsurface_set_position(h.sub, h.x, h.y);
			wl_subsurface_set_desync(h.sub); // each swapchain commits on its own
			wl_region *none = wl_compositor_create_region(w.compositor);
			wl_surface_set_input_region(h.surface, none);
			wl_region_destroy(none);
		}
	}
	wl_region *opaque = wl_compositor_create_region(w.compositor);
	wl_region_add(opaque, 0, 0, w.w, w.h);
	wl_surface_set_opaque_region(w.main, opaque);
	wl_region_destroy(opaque);

	Vk v{};
	const char *iext[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME};
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app.pApplicationName = "command-scanout-probe";
	app.apiVersion = VK_API_VERSION_1_1;
	VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	ici.pApplicationInfo = &app;
	ici.enabledExtensionCount = 2;
	ici.ppEnabledExtensionNames = iext;
	VKC(vkCreateInstance(&ici, nullptr, &v.instance));
	uint32_t n = 1;
	vkEnumeratePhysicalDevices(v.instance, &n, &v.gpu);
	if (!n) die("no gpu");
	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(v.gpu, &props);
	vkGetPhysicalDeviceQueueFamilyProperties(v.gpu, &n, nullptr);
	std::vector<VkQueueFamilyProperties> fam(n);
	vkGetPhysicalDeviceQueueFamilyProperties(v.gpu, &n, fam.data());
	for (uint32_t i = 0; i < n; i++) if (fam[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { v.family = i; break; }
	float prio = 1;
	VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	qci.queueFamilyIndex = v.family;
	qci.queueCount = 1;
	qci.pQueuePriorities = &prio;
	const char *dext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	dci.queueCreateInfoCount = 1;
	dci.pQueueCreateInfos = &qci;
	dci.enabledExtensionCount = 1;
	dci.ppEnabledExtensionNames = dext;
	VKC(vkCreateDevice(v.gpu, &dci, nullptr, &v.device));
	vkGetDeviceQueue(v.device, v.family, 0, &v.queue);

	VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	pci.queueFamilyIndex = v.family;
	VKC(vkCreateCommandPool(v.device, &pci, nullptr, &v.pool));
	VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	cai.commandPool = v.pool;
	cai.commandBufferCount = 2;
	VKC(vkAllocateCommandBuffers(v.device, &cai, v.cmd));
	VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
	for (auto &f : v.fence) VKC(vkCreateFence(v.device, &fci, nullptr, &f));

	v.period = props.limits.timestampPeriod;
	v.timestamps = props.limits.timestampComputeAndGraphics && fam[v.family].timestampValidBits;
	if (v.timestamps) {
		VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
		q.queryType = VK_QUERY_TYPE_TIMESTAMP;
		q.queryCount = 4;
		VKC(vkCreateQueryPool(v.device, &q, nullptr, &v.queries));
	}
	VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
	sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
	sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	VKC(vkCreateSampler(v.device, &sci, nullptr, &v.sampler));
	VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, &v.sampler};
	VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	dl.bindingCount = 1;
	dl.pBindings = &b;
	VKC(vkCreateDescriptorSetLayout(v.device, &dl, nullptr, &v.dsl));
	VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
	VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	lci.setLayoutCount = 1;
	lci.pSetLayouts = &v.dsl;
	lci.pushConstantRangeCount = 1;
	lci.pPushConstantRanges = &pr;
	VKC(vkCreatePipelineLayout(v.device, &lci, nullptr, &v.layout));

	Swap main_swap;
	Seen main_seen;
	make_swap(v, w, main_swap, w.main, (display || whole) ? world : out, false, o.mailbox);
	for (Hud &h : huds) make_swap(v, w, h.swap, h.surface, h.extent, true, o.mailbox);
	const std::string S = o.shaders + "/";
	v.rp_present = render_pass(v, main_swap.format, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
	make_fbs(v, main_swap, v.rp_present);
	v.p_world = pipeline(v, v.rp_present, S + "full.vert.spv", S + "world.frag.spv", false);
	v.p_hud = pipeline(v, v.rp_present, S + "hud.vert.spv", S + "hud.frag.spv", true);
	if (display) {
		v.rp_hud = render_pass(v, huds[0].swap.format, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		for (Hud &h : huds) make_fbs(v, h.swap, v.rp_hud);
		v.p_hud_alone = pipeline(v, v.rp_hud, S + "hud.vert.spv", S + "hud.frag.spv", true);
	}
	if (shader) {
		VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
		ii.imageType = VK_IMAGE_TYPE_2D;
		ii.format = main_swap.format;
		ii.extent = {world.width, world.height, 1};
		ii.mipLevels = ii.arrayLayers = 1;
		ii.samples = VK_SAMPLE_COUNT_1_BIT;
		ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
		VKC(vkCreateImage(v.device, &ii, nullptr, &v.world));
		VkMemoryRequirements req;
		vkGetImageMemoryRequirements(v.device, v.world, &req);
		VkPhysicalDeviceMemoryProperties mp;
		vkGetPhysicalDeviceMemoryProperties(v.gpu, &mp);
		VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
		mai.allocationSize = req.size;
		for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
			if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { mai.memoryTypeIndex = i; break; }
		VKC(vkAllocateMemory(v.device, &mai, nullptr, &v.world_mem));
		VKC(vkBindImageMemory(v.device, v.world, v.world_mem, 0));
		VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
		vci.image = v.world;
		vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vci.format = ii.format;
		vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		VKC(vkCreateImageView(v.device, &vci, nullptr, &v.world_view));
		v.rp_world_offscreen = render_pass(v, ii.format, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
		fb.renderPass = v.rp_world_offscreen;
		fb.attachmentCount = 1;
		fb.pAttachments = &v.world_view;
		fb.width = world.width;
		fb.height = world.height;
		fb.layers = 1;
		VKC(vkCreateFramebuffer(v.device, &fb, nullptr, &v.world_fb));
		v.p_world_off = pipeline(v, v.rp_world_offscreen, S + "full.vert.spv", S + "world.frag.spv", false);
		v.p_upscale = pipeline(v, v.rp_present, S + "full.vert.spv", S + "upscale.frag.spv", false);
		VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
		VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
		dp.maxSets = 1;
		dp.poolSizeCount = 1;
		dp.pPoolSizes = &ps;
		VKC(vkCreateDescriptorPool(v.device, &dp, nullptr, &v.dpool));
		VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
		da.descriptorPool = v.dpool;
		da.descriptorSetCount = 1;
		da.pSetLayouts = &v.dsl;
		VKC(vkAllocateDescriptorSets(v.device, &da, &v.set));
		VkDescriptorImageInfo di{v.sampler, v.world_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		wr.dstSet = v.set;
		wr.descriptorCount = 1;
		wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		wr.pImageInfo = &di;
		vkUpdateDescriptorSets(v.device, 1, &wr, 0, nullptr);
	}

	printf("PROBE_START mode=%s gpu=\"%s\" output=%ux%u world=%ux%u swap=%ux%u hud=%s load=%d present=%s\n", o.mode.c_str(), props.deviceName,
			out.width, out.height, world.width, world.height, main_swap.extent.width, main_swap.extent.height,
			display ? "own-native-subsurface" : (whole ? "scaled-with-world" : "composited-native"), o.load, o.mailbox ? "mailbox" : "fifo");
	fflush(stdout);

	const auto t0 = std::chrono::steady_clock::now();
	std::chrono::steady_clock::time_point start;
	double app0 = 0, comp0 = 0;
	std::vector<double> intervals, gpu_ms;
	bool used[2] = {false, false}, stale = false;
	int rebuilds = 0;
	auto last = t0;
	const int total = o.warm + o.frames;
	for (int f = 0; f < total && !w.closed; f++) {
		const int k = f & 1;
		VKC(vkWaitForFences(v.device, 1, &v.fence[k], VK_TRUE, UINT64_MAX));
		VKC(vkResetFences(v.device, 1, &v.fence[k]));
		if (v.timestamps && used[k] && f > o.warm + 1) {
			uint64_t ts[2];
			if (vkGetQueryPoolResults(v.device, v.queries, 2 * k, 2, sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
				gpu_ms.push_back(double(ts[1] - ts[0]) * v.period / 1e6);
		}
		const auto now = std::chrono::steady_clock::now();
		if (f == o.warm) { if (!o.at_start.empty() && system(o.at_start.c_str())) {} start = now; app0 = gpu_ns(0); comp0 = o.compositor ? gpu_ns(o.compositor) : 0; }
		if (f > o.warm) intervals.push_back(std::chrono::duration<double, std::milli>(now - last).count());
		last = now;
		if (f == o.warm + o.frames / 2 && !o.at_mid.empty()) { if (system(o.at_mid.c_str())) {} }
		const float t = std::chrono::duration<float>(now - t0).count();
		if (stale) { // as a game should: take the buffers the compositor can scan out
			make_swap(v, w, main_swap, w.main, main_swap.extent, false, o.mailbox);
			make_fbs(v, main_swap, v.rp_present);
			for (Hud &h : huds) { make_swap(v, w, h.swap, h.surface, h.extent, true, o.mailbox); make_fbs(v, h.swap, v.rp_hud); }
			stale = false;
			rebuilds++;
		}
		VkResult r = vkAcquireNextImageKHR(v.device, main_swap.chain, UINT64_MAX, main_swap.acquired[k], VK_NULL_HANDLE, &main_swap.index);
		if (r == VK_SUBOPTIMAL_KHR) stale = true; else VKC(r);
		for (Hud &h : huds) {
			r = vkAcquireNextImageKHR(v.device, h.swap.chain, UINT64_MAX, h.swap.acquired[k], VK_NULL_HANDLE, &h.swap.index);
			if (r == VK_SUBOPTIMAL_KHR) stale = true; else VKC(r);
		}
		VkCommandBuffer c = v.cmd[k];
		VKC(vkResetCommandBuffer(c, 0));
		VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		VKC(vkBeginCommandBuffer(c, &cbi));
		if (v.timestamps) {
			vkCmdResetQueryPool(c, v.queries, 2 * k, 2);
			vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, v.queries, 2 * k);
		}
		Push wp{{float(world.width), float(world.height)}, t, o.load, {float(world.width), float(world.height)}, {}};
		Push hp{{float(out.width), float(out.height)}, t, 0, {}, {}};
		if (whole) hp.size[0] = float(world.width), hp.size[1] = float(world.height); // HUD at the internal size
		if (shader) {
			begin(c, v.rp_world_offscreen, v.world_fb, world, false);
			draw(v, c, v.p_world_off, wp, 3);
			vkCmdEndRenderPass(c);
			begin(c, v.rp_present, main_swap.fbs[main_swap.index], out, false);
			vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v.layout, 0, 1, &v.set, 0, nullptr);
			Push up{{float(out.width), float(out.height)}, t, 0, {float(world.width), float(world.height)}, {}};
			draw(v, c, v.p_upscale, up, 3);
			draw(v, c, v.p_hud, hp, HUD_RECTS * 6);
			vkCmdEndRenderPass(c);
		} else {
			begin(c, v.rp_present, main_swap.fbs[main_swap.index], main_swap.extent, false);
			draw(v, c, v.p_world, wp, 3);
			if (!display) draw(v, c, v.p_hud, hp, HUD_RECTS * 6);
			vkCmdEndRenderPass(c);
			if (display) {
				for (Hud &h : huds) {
					begin(c, v.rp_hud, h.swap.fbs[h.swap.index], h.extent, true);
					VkViewport vp{float(-h.x), float(-h.y), float(out.width), float(out.height), 0, 1}; // the whole HUD, cut to this panel
					vkCmdSetViewport(c, 0, 1, &vp);
					draw(v, c, v.p_hud_alone, hp, HUD_RECTS * 6);
					vkCmdEndRenderPass(c);
				}
			}
		}
		if (v.timestamps) vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, v.queries, 2 * k + 1);
		used[k] = true;
		VKC(vkEndCommandBuffer(c));
		std::vector<VkSemaphore> waits{main_swap.acquired[k]}, signals{main_swap.done[main_swap.index]};
		for (Hud &h : huds) { waits.push_back(h.swap.acquired[k]); signals.push_back(h.swap.done[h.swap.index]); }
		std::vector<VkPipelineStageFlags> stages(waits.size(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
		VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		si.waitSemaphoreCount = uint32_t(waits.size());
		si.pWaitSemaphores = waits.data();
		si.pWaitDstStageMask = stages.data();
		si.commandBufferCount = 1;
		si.pCommandBuffers = &c;
		si.signalSemaphoreCount = uint32_t(signals.size());
		si.pSignalSemaphores = signals.data();
		VKC(vkQueueSubmit(v.queue, 1, &si, v.fence[k]));
		// The HUD first, so its buffers are in place when the world commit lands.
		std::vector<VkSwapchainKHR> chains;
		std::vector<uint32_t> idx;
		std::vector<VkSemaphore> pw;
		for (Hud &h : huds) { chains.push_back(h.swap.chain); idx.push_back(h.swap.index); pw.push_back(h.swap.done[h.swap.index]); }
		chains.push_back(main_swap.chain); idx.push_back(main_swap.index); pw.push_back(main_swap.done[main_swap.index]);
		if (w.presentation) {
			const bool counting = f >= o.warm;
			main_seen.counting = counting;
			wp_presentation_feedback_add_listener(wp_presentation_feedback(w.presentation, w.main), &fb_listener, &main_seen);
			for (Hud &h : huds) { h.seen.counting = counting; wp_presentation_feedback_add_listener(wp_presentation_feedback(w.presentation, h.surface), &fb_listener, &h.seen); }
		}
		VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
		pi.waitSemaphoreCount = uint32_t(pw.size());
		pi.pWaitSemaphores = pw.data();
		pi.swapchainCount = uint32_t(chains.size());
		pi.pSwapchains = chains.data();
		pi.pImageIndices = idx.data();
		std::vector<VkResult> each(chains.size(), VK_SUCCESS);
		pi.pResults = each.data();
		VkResult r2 = vkQueuePresentKHR(v.queue, &pi);
		if (r2 == VK_SUBOPTIMAL_KHR || std::count(each.begin(), each.end(), VK_SUBOPTIMAL_KHR)) stale = true; else VKC(r2);
		wl_display_flush(w.display);
		wl_display_dispatch_pending(w.display);
	}
	vkDeviceWaitIdle(v.device);
	wl_display_roundtrip(w.display); // the last feedback events
	if (!o.at_end.empty() && system(o.at_end.c_str())) {}
	const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	const double app_ms = (gpu_ns(0) - app0) / 1e6 / o.frames;
	const double comp = o.compositor ? (gpu_ns(o.compositor) - comp0) / 1e6 / o.frames : -1;
	std::sort(intervals.begin(), intervals.end());
	const double p50 = intervals.empty() ? 0 : intervals[intervals.size() / 2];
	const double p95 = intervals.empty() ? 0 : intervals[intervals.size() * 95 / 100];
	std::sort(gpu_ms.begin(), gpu_ms.end());
	const double ts50 = gpu_ms.empty() ? -1 : gpu_ms[gpu_ms.size() / 2], ts95 = gpu_ms.empty() ? -1 : gpu_ms[gpu_ms.size() * 95 / 100];
	printf("PROBE_RESULT mode=%s output=%ux%u world=%ux%u frames=%d fps=%.2f frame_p50_ms=%.2f frame_p95_ms=%.2f rebuilds=%d app_gpu_ms=%.3f compositor_gpu_ms=%.3f total_gpu_ms=%.3f ts_gpu_p50_ms=%.3f ts_gpu_p95_ms=%.3f\n",
			o.mode.c_str(), out.width, out.height, world.width, world.height, o.frames, o.frames / wall, p50, p95, rebuilds, app_ms, comp,
			app_ms + std::max(0.0, comp), ts50, ts95);
	std::string zc = "world=" + std::to_string(main_seen.zero_copy) + "/" + std::to_string(main_seen.presented);
	for (size_t i = 0; i < huds.size(); i++) zc += " hud" + std::to_string(i) + "=" + std::to_string(huds[i].seen.zero_copy) + "/" + std::to_string(huds[i].seen.presented);
	printf("PROBE_ZERO_COPY presentation=%d %s\n", w.presentation != nullptr, zc.c_str());
	return 0;
}
