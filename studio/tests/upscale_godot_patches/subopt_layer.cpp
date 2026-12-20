// Test-only Vulkan layer (claude-upgp): makes vkQueuePresentKHR report VK_SUBOPTIMAL_KHR on chosen presents and counts
// vkCreateSwapchainKHR calls, so Godot's suboptimal-swapchain rebuild can be checked on a machine whose compositor never
// reports SUBOPTIMAL. Env: SUBOPT_AT=120,240 (single forced presents, 1-based), SUBOPT_FROM=N (every present from N on).
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>

namespace {
std::mutex g_lock;
PFN_vkGetInstanceProcAddr g_next_gipa = nullptr;
PFN_vkGetDeviceProcAddr g_next_gdpa = nullptr;
VkInstance g_instance = VK_NULL_HANDLE;
PFN_vkQueuePresentKHR g_next_present = nullptr;
PFN_vkCreateSwapchainKHR g_next_create_swapchain = nullptr;
unsigned long g_presents = 0, g_forced = 0, g_swapchains = 0;
std::set<unsigned long> g_at;
unsigned long g_from = 0;

void read_env() {
	if (const char *at = getenv("SUBOPT_AT")) {
		std::string s(at);
		size_t p = 0;
		while (p < s.size()) {
			g_at.insert(strtoul(s.c_str() + p, nullptr, 10));
			size_t c = s.find(',', p);
			if (c == std::string::npos) {
				break;
			}
			p = c + 1;
		}
	}
	if (const char *from = getenv("SUBOPT_FROM")) {
		g_from = strtoul(from, nullptr, 10);
	}
}

template <typename T>
T *find_link(const void *p_next, VkStructureType p_type) {
	T *ci = (T *)p_next;
	while (ci && !(ci->sType == p_type && ci->function == VK_LAYER_LINK_INFO)) {
		ci = (T *)ci->pNext;
	}
	return ci;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
	VkLayerInstanceCreateInfo *link = find_link<VkLayerInstanceCreateInfo>(ci->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
	if (!link) {
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
	link->u.pLayerInfo = link->u.pLayerInfo->pNext;
	PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
	VkResult r = create(ci, a, out);
	if (r == VK_SUCCESS) {
		std::lock_guard<std::mutex> l(g_lock);
		g_next_gipa = gipa;
		g_instance = *out;
		static bool once = false;
		if (!once) {
			once = true;
			read_env();
			fprintf(stderr, "SUBOPT_LAYER loaded at=%zu from=%lu\n", g_at.size(), g_from);
		}
	}
	return r;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
	VkLayerDeviceCreateInfo *link = find_link<VkLayerDeviceCreateInfo>(ci->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
	if (!link) {
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
	PFN_vkGetDeviceProcAddr gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
	link->u.pLayerInfo = link->u.pLayerInfo->pNext;
	PFN_vkCreateDevice create = (PFN_vkCreateDevice)gipa(g_instance, "vkCreateDevice");
	VkResult r = create(pd, ci, a, out);
	if (r == VK_SUCCESS) {
		std::lock_guard<std::mutex> l(g_lock);
		g_next_gdpa = gdpa;
		g_next_present = (PFN_vkQueuePresentKHR)gdpa(*out, "vkQueuePresentKHR");
		g_next_create_swapchain = (PFN_vkCreateSwapchainKHR)gdpa(*out, "vkCreateSwapchainKHR");
	}
	return r;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_CreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *a, VkSwapchainKHR *out) {
	VkResult r = g_next_create_swapchain(d, ci, a, out);
	std::lock_guard<std::mutex> l(g_lock);
	g_swapchains++;
	fprintf(stderr, "SUBOPT_LAYER create_swapchain n=%lu at_present=%lu size=%ux%u result=%d\n", g_swapchains, g_presents,
			ci->imageExtent.width, ci->imageExtent.height, int(r));
	return r;
}

VKAPI_ATTR VkResult VKAPI_CALL layer_QueuePresentKHR(VkQueue q, const VkPresentInfoKHR *pi) {
	VkResult r = g_next_present(q, pi);
	std::lock_guard<std::mutex> l(g_lock);
	g_presents++;
	const bool force = g_at.count(g_presents) || (g_from && g_presents >= g_from);
	if (force && r == VK_SUCCESS) {
		r = VK_SUBOPTIMAL_KHR;
		if (pi->pResults) {
			for (uint32_t i = 0; i < pi->swapchainCount; i++) {
				if (pi->pResults[i] == VK_SUCCESS) {
					pi->pResults[i] = VK_SUBOPTIMAL_KHR;
				}
			}
		}
		g_forced++;
		if (g_forced <= 5 || g_forced % 100 == 0) {
			fprintf(stderr, "SUBOPT_LAYER forced present=%lu forced_total=%lu\n", g_presents, g_forced);
		}
	}
	if (g_presents % 120 == 0) {
		fprintf(stderr, "SUBOPT_LAYER tally presents=%lu forced=%lu swapchains=%lu\n", g_presents, g_forced, g_swapchains);
	}
	return r;
}

PFN_vkVoidFunction device_hook(const char *n) {
	if (!strcmp(n, "vkQueuePresentKHR")) {
		return (PFN_vkVoidFunction)layer_QueuePresentKHR;
	}
	if (!strcmp(n, "vkCreateSwapchainKHR")) {
		return (PFN_vkVoidFunction)layer_CreateSwapchainKHR;
	}
	return nullptr;
}
} // namespace

extern "C" {
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL subopt_GetDeviceProcAddr(VkDevice d, const char *n);

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL subopt_GetInstanceProcAddr(VkInstance i, const char *n) {
	if (!strcmp(n, "vkGetInstanceProcAddr")) {
		return (PFN_vkVoidFunction)subopt_GetInstanceProcAddr;
	}
	if (!strcmp(n, "vkGetDeviceProcAddr")) {
		return (PFN_vkVoidFunction)subopt_GetDeviceProcAddr;
	}
	if (!strcmp(n, "vkCreateInstance")) {
		return (PFN_vkVoidFunction)layer_CreateInstance;
	}
	if (!strcmp(n, "vkCreateDevice")) {
		return (PFN_vkVoidFunction)layer_CreateDevice;
	}
	if (PFN_vkVoidFunction f = device_hook(n)) {
		return f;
	}
	return g_next_gipa ? g_next_gipa(i, n) : nullptr;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL subopt_GetDeviceProcAddr(VkDevice d, const char *n) {
	if (!strcmp(n, "vkGetDeviceProcAddr")) {
		return (PFN_vkVoidFunction)subopt_GetDeviceProcAddr;
	}
	if (PFN_vkVoidFunction f = device_hook(n)) {
		return f;
	}
	return g_next_gdpa ? g_next_gdpa(d, n) : nullptr;
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
	if (v->loaderLayerInterfaceVersion > 2) {
		v->loaderLayerInterfaceVersion = 2;
	}
	v->pfnGetInstanceProcAddr = subopt_GetInstanceProcAddr;
	v->pfnGetDeviceProcAddr = subopt_GetDeviceProcAddr;
	v->pfnGetPhysicalDeviceProcAddr = nullptr;
	return VK_SUCCESS;
}
}
