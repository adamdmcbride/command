// Private opt-in Windows kit. Called by both the preview and exported player.
#pragma once

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/core_bind.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_device.h"
#include <cstdio>
#include <cstdlib>
#include <windows.h>
#include <dxgi.h>
#include <vulkan/vulkan_core.h>

#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
#include <shellapi.h>
#include "dozen_identity.h"
#if !__has_include("dozen_supervisor_provider.h")
#error "Supervised Dozen requires an independent authenticated provider"
#else
#include "dozen_supervisor_provider.h"
#endif
#endif
namespace StudioDozen {
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
static DozenIdentity::Attempt attempt;
#endif
static constexpr const char *manifest_sha = "dc17ac52f92850fa5e809c81895ed69a2f2b67dc765a82ba965212ab70321458";
static constexpr const char *driver_sha = "4ef5defbf2ddedfd891d44ef5b7773fb69aea4bfd60cd08b0e21051a009af0e9";

[[noreturn]] static void refuse(const char *why) {
	OS::get_singleton()->printerr("CES_DOZEN_V1 refused: %s\n", why);
	// Startup stopped before normal engine teardown is available.
	std::fflush(stderr);
	std::_Exit(EXIT_FAILURE);
}

static String payload(const char *name) {
	return OS::get_singleton()->get_executable_path().get_base_dir().path_join("dzn").path_join(name);
}

// Deny writes and replacement until process exit, including between hashing and loader startup.
static void pin(const char *name, const char *digest) {
	const String path = payload(name);
	const HANDLE file = CreateFileW((LPCWSTR)path.utf16().get_data(), GENERIC_READ, FILE_SHARE_READ, nullptr,
			OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	BY_HANDLE_FILE_INFORMATION info;
	if (file == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file, &info) ||
			(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
			FileAccess::get_sha256(path) != digest) {
		refuse(name);
	}
}

static void prepare() {
	HANDLE token = nullptr;
	TOKEN_ELEVATION elevation = {};
	DWORD size = 0;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) ||
			!GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) || elevation.TokenIsElevated) {
		refuse("a limited process is required");
	}
	CloseHandle(token);
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
	int argc = 0;
	LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	const int32_t requested = DozenIdentity::raw_gpu_index(argc, argv);
	if (argv) {
		LocalFree(argv);
	}
	if (requested < 0 || Engine::get_singleton()->get_gpu_index() != requested ||
			!attempt.begin(requested, DozenIdentity::receive_child_grant)) {
		refuse("missing or mismatched child GPU grant");
	}
#endif
	OS *os = OS::get_singleton();
	const DWORD attr = GetFileAttributesW((LPCWSTR)payload("dzn_icd.json").get_base_dir().utf16().get_data());
	if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
		refuse("missing or redirected dzn folder");
	}
	pin("dzn_icd.json", manifest_sha);
	pin("vulkan_dzn.dll", driver_sha);
	const String manifest = payload("dzn_icd.json").replace("/", "\\");
	if (manifest.contains(";") || GetModuleHandleW(L"vulkan_dzn.dll")) {
		refuse("unsafe manifest path or preloaded ICD");
	}
	for (const char *name : { "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE" }) {
		os->unset_environment(name);
	}
	os->set_environment("VK_DRIVER_FILES", manifest);
	if (os->get_environment("VK_DRIVER_FILES") != manifest) {
		refuse("cannot select the packaged manifest");
	}
	os->set_environment("GODOT_ONE_MODE", "full");
	os->set_environment("GODOT_ONE_FRAME", "auto");
	CoreBind::Engine::get_singleton()->set_meta("command_mesa_kit", true);
	ProjectSettings *settings = ProjectSettings::get_singleton();
	settings->set_setting("rendering/renderer/rendering_method", "one");
	settings->set_setting("rendering/rendering_device/driver.windows", "vulkan");
	settings->set_setting("rendering/rendering_device/fallback_to_opengl3", false);
	settings->set_setting("rendering/rendering_device/fallback_to_d3d12", false);
}

#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
static DozenIdentity::Dxgi hardware() {
	DozenIdentity::Dxgi inventory{};
#else
static void hardware(const VkPhysicalDeviceIDProperties &id) {
#endif
	HMODULE dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	auto create = (decltype(&CreateDXGIFactory1))GetProcAddress(dxgi, "CreateDXGIFactory1");
	IDXGIFactory1 *factory = nullptr;
	if (!create || FAILED(create(__uuidof(IDXGIFactory1), (void **)&factory))) {
		refuse("DXGI unavailable");
	}
#if !defined(COMMAND_DOZEN_SUPERVISED) || !COMMAND_DOZEN_SUPERVISED
	bool found = false;
#endif
	for (UINT index = 0;; index++) {
		IDXGIAdapter1 *adapter = nullptr;
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
		const HRESULT status = factory->EnumAdapters1(index, &adapter);
		if (status == DXGI_ERROR_NOT_FOUND) {
			break;
		}
		if (status != S_OK || !adapter) {
			refuse("incomplete DXGI enumeration");
		}
#else
		if (FAILED(factory->EnumAdapters1(index, &adapter))) {
			break;
		}
#endif
		DXGI_ADAPTER_DESC1 desc = {};
		const HRESULT result = adapter->GetDesc1(&desc);
		adapter->Release();
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
		if (result != S_OK) {
			refuse("missing DXGI description");
		}
		uint64_t luid = 0;
		memcpy(&luid, &desc.AdapterLuid, sizeof(luid));
		inventory.observe(attempt.target(), { desc.VendorId, desc.DeviceId, luid }, desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE);
#else
		if (SUCCEEDED(result) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
				!memcmp(&desc.AdapterLuid, id.deviceLUID, VK_LUID_SIZE)) {
			found = true;
			break;
		}
#endif
	}
	factory->Release();
	FreeLibrary(dxgi);
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
	return inventory;
#else
	if (!found) {
		refuse("no hardware DXGI adapter for Vulkan LUID");
	}
#endif
}

static void confirm() {
	if (DisplayServer::get_singleton()->get_name() == "headless") {
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
		refuse("supervised replay requires graphics");
#else
		print_line("CES_DOZEN_V1 headless (no graphics receipt)");
		return;
#endif
	}
	RenderingDevice *rd = RenderingDevice::get_singleton();
	if (!rd || OS::get_singleton()->get_current_rendering_driver_name() != "vulkan" ||
			OS::get_singleton()->get_current_rendering_method() != "forward_plus") {
		refuse("full Vulkan rendering device required");
	}
	const HMODULE mapped = GetModuleHandleW(L"vulkan_dzn.dll");
	wchar_t path[32768];
	const DWORD length = mapped ? GetModuleFileNameW(mapped, path, 32768) : 0;
	if (!length || length >= 32768 || String(path).replace("\\", "/").nocasecmp_to(payload("vulkan_dzn.dll")) != 0 ||
			FileAccess::get_sha256(String(path)) != driver_sha) {
		refuse("wrong mapped ICD");
	}
	auto instance = (VkInstance)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_TOPMOST_OBJECT);
	auto gpu = (VkPhysicalDevice)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_PHYSICAL_DEVICE);
	auto loader = (PFN_vkGetInstanceProcAddr)GetProcAddress(GetModuleHandleW(L"vulkan-1.dll"), "vkGetInstanceProcAddr");
	if (!loader || !instance || !gpu) {
		refuse("missing Vulkan handles");
	}
	auto query = (PFN_vkGetPhysicalDeviceProperties2)loader(instance, "vkGetPhysicalDeviceProperties2");
	if (!query) {
		refuse("missing Vulkan properties");
	}
	VkPhysicalDeviceIDProperties id = {};
	id.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
	VkPhysicalDeviceDriverProperties driver = {};
	driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
	driver.pNext = &id;
	VkPhysicalDeviceProperties2 props = {};
	props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	props.pNext = &driver;
	query(gpu, &props);
	uint64_t luid = 0;
	memcpy(&luid, id.deviceLUID, sizeof(luid));
	if (driver.driverID != VK_DRIVER_ID_MESA_DOZEN || !id.deviceLUIDValid || !luid ||
			props.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
		refuse("requires hardware Mesa Dozen and a valid adapter LUID");
	}
#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED
	auto enumerate = (PFN_vkEnumeratePhysicalDevices)loader(instance, "vkEnumeratePhysicalDevices");
	VkPhysicalDevice raw[4] = {};
	uint32_t count = 4;
	if (!enumerate || enumerate(instance, &count, raw) != VK_SUCCESS || count > 4) {
		refuse("incomplete Vulkan enumeration");
	}
	uint32_t slot = count;
	for (uint32_t i = 0; i < count; ++i) {
		if (raw[i] == gpu) {
			if (slot != count) {
				refuse("ambiguous Vulkan device");
			}
			slot = i;
		}
	}
	DozenIdentity::Facts facts{ {}, { props.properties.vendorID, props.properties.deviceID, luid }, slot, count };
	const auto dx = hardware();
	if (!attempt.finish(Engine::get_singleton()->get_gpu_index(), facts, dx, DozenIdentity::consume_child_grant)) {
		refuse("active GPU does not match child grant");
	}
#else
	hardware(id);
#endif
	print_line(vformat("CES_DOZEN_V1 active=MESA_DOZEN luid=%s device=%s dll=%s", String::num_uint64(luid, 16),
			String::utf8(props.properties.deviceName), String(path)));
}
} // namespace StudioDozen
