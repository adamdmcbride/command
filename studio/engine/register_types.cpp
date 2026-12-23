// The studio's part of the engine's program: its classes for games are built in.
#include "register_types.h"

#if defined(COMMAND_DOZEN_SUPERVISED) && COMMAND_DOZEN_SUPERVISED && (!defined(WINDOWS_ENABLED) || !defined(COMMAND_WINDOWS_DOZEN) || !COMMAND_WINDOWS_DOZEN)
#error "Dozen supervision requires the Windows Dozen player"
#endif

#include "core/config/engine.h"
#include "core/core_bind.h"
#include "core/config/project_settings.h"
#include "core/extension/gdextension_manager.h"
#if defined(VULKAN_ENABLED) && defined(RD_ENABLED)
#include "servers/rendering/renderer_rd/one_frame.h"
#endif
#if defined(__linux__) && (defined(__aarch64__) || defined(__x86_64__)) && defined(VULKAN_ENABLED) && defined(RD_ENABLED)
#include "adapter_count.h"
#include "core/os/os.h"
#if defined(__x86_64__)
static bool command_os_mesa() {
	OS *os = OS::get_singleton();
	return CommandAdapter::managed_hasvk(os->get_environment("COMMAND_OS_GRAPHICS_DRIVER").utf8().get_data(),
			os->get_environment("VK_DRIVER_FILES").utf8().get_data());
}
#else
#include "servers/rendering/rendering_context_driver.h"
#include "servers/rendering/rendering_device.h"

#include <stdlib.h>

static bool command_os_mesa() {
	OS *os = OS::get_singleton();
	const CharString selection = os->get_environment("COMMAND_OS_GRAPHICS_DRIVER").utf8();
	String icd = os->get_environment("VK_DRIVER_FILES");
	if (icd.is_empty()) icd = os->get_environment("VK_ICD_FILENAMES");
	if (icd.is_empty() && CommandAdapter::use_system_manifest([os](const char *name) {
			return !os->get_environment(name).is_empty();
		})) {
		icd = "/opt/command-os/graphics/current/share/vulkan/icd.d/broadcom_icd.aarch64.json";
	}
	char *path = icd.begins_with("/opt/command-os/") ? realpath(icd.utf8().get_data(), nullptr) : nullptr;
	const bool selected = CommandAdapter::command_mesa(selection.get_data(), path ? path : "");
	free(path);
	return selected;
}

static void report_single_adapter() {
	OS *os = OS::get_singleton();
	RenderingDevice *rd = RenderingDevice::get_singleton();
	const auto *context = rd ? rd->get_context_driver() : nullptr;
	if (!context || context->device_get_count() != 1) {
		return;
	}
	const auto &gpu = context->device_get(0);
	bool asked = false;
	for (const String &arg : os->get_cmdline_full_args()) {
		if (arg == "--" || arg == "++") {
			break;
		}
		if (arg == "--gpu-index" || arg.begins_with("--gpu-index=")) {
			asked = true;
		}
	}
	const bool automatic = os->get_current_rendering_driver_name() == "vulkan" &&
			command_os_mesa() &&
			os->get_environment("GODOT_ONE_MODE") == "lean" &&
			os->get_environment("GODOT_ONE_FRAME") == "auto" && rd->get_device_name() == gpu.name;
	if (CommandAdapter::single_v3d(context->device_get_count(), gpu.vendor, gpu.name.utf8().get_data(),
				Engine::get_singleton()->get_gpu_index(), asked, !os->get_environment("GODOT_RENDER_FAILED").is_empty(), automatic)) {
		CoreBind::Engine::get_singleton()->set_meta("command_single_v3d", true);
	}
}
#endif
#endif
#if defined(MACOS_ENABLED) && defined(VULKAN_ENABLED)
#include "core/io/file_access.h"
#include "core/os/os.h"
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <unistd.h>
extern "C" int sandbox_check(int, const char *, int, ...);

[[noreturn]] static void refuse_graphics(const char *reason) {
	// Core startup has no normal teardown yet. Running global destructors
	// here can abort while the engine's allocators still own live objects.
	OS::get_singleton()->printerr("%s\n", reason);
	std::fflush(stderr);
	std::_Exit(EXIT_FAILURE);
}
#endif

#if defined(WINDOWS_ENABLED) && defined(COMMAND_WINDOWS_DOZEN)
#include "windows_dozen.h"
#include "command_sim_windows.h"
#endif

extern "C" GDExtensionBool command_physics_init(GDExtensionInterfaceGetProcAddress, GDExtensionClassLibraryPtr, GDExtensionInitialization *);

void initialize_command_module(ModuleInitializationLevel p_level) {
#if defined(__linux__) && defined(__aarch64__) && defined(VULKAN_ENABLED) && defined(RD_ENABLED)
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		report_single_adapter();
	}
#endif
#if defined(WINDOWS_ENABLED) && defined(COMMAND_WINDOWS_DOZEN)
	if (p_level == MODULE_INITIALIZATION_LEVEL_CORE) {
		StudioDozen::prepare();
		if (CoreBind::Engine::get_singleton()->has_meta("command_mesa_kit")) {
			OneFrame::require_mesa();
		}
		if (!CommandSimPackage::prepare()) {
			StudioDozen::refuse("unapproved Command simulation package");
		}
	} else if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		StudioDozen::confirm();
		ClassDB::register_abstract_class<CommandSimPackage>();
	}
#endif
	if (p_level == MODULE_INITIALIZATION_LEVEL_CORE) {
#if defined(__linux__) && (defined(__aarch64__) || defined(__x86_64__)) && defined(VULKAN_ENABLED) && defined(RD_ENABLED)
		if (command_os_mesa()) {
			// The managed driver requires One. Keep a caller's stricter lean budget.
			const bool lean = OS::get_singleton()->get_environment("GODOT_ONE_MODE") == "lean";
			OneFrame::require_mesa();
			if (lean) OS::get_singleton()->set_environment("GODOT_ONE_MODE", "lean");
		}
#endif
#if defined(MACOS_ENABLED) && defined(VULKAN_ENABLED)
		// Tools can also run outside the app. A provisioned player requires the bundled ICD.
		const String contents = OS::get_singleton()->get_executable_path().get_base_dir().get_base_dir();
		const String metadata = contents.path_join("Resources/command-graphics.json");
		const String manifest = contents.path_join("Resources/vulkan/icd.d/kosmic.json");
		const String loader = contents.path_join("Frameworks/libvulkan.1.dylib");
		const String driver = contents.path_join("Frameworks/libvulkan_kosmickrisp.dylib");
		if (contents.ends_with("/Contents") && (FileAccess::exists(metadata) || FileAccess::exists(manifest) ||
				FileAccess::exists(loader) || FileAccess::exists(driver))) {
			OS *os = OS::get_singleton();
			if (!FileAccess::exists(metadata) || !FileAccess::exists(manifest) || !FileAccess::exists(loader) || !FileAccess::exists(driver)) {
				refuse_graphics("Incomplete Studio Mesa Vulkan kit.");
			}
			for (const char *name : { "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE" }) {
				os->unset_environment(name);
			}
			os->set_environment("VK_DRIVER_FILES", manifest);
			if (os->get_environment("VK_DRIVER_FILES") != manifest) {
				refuse_graphics("Cannot select the Studio Mesa manifest.");
			}
			// Keep the mapped loader alive for Volk and the life of the renderer.
			static void *vulkan_loader = dlopen(loader.utf8().get_data(), RTLD_NOW | RTLD_LOCAL);
			if (!vulkan_loader) {
				refuse_graphics(dlerror());
			}
			// This is a launch requirement. Only dispatch receipts prove actual execution.
			CoreBind::Engine::get_singleton()->set_meta("command_mesa_kit", true);
			// MetalFX's asynchronous MPSGraph prewarm aborts when it cannot
			// create its cache. Play keeps the game inside the project sandbox.
			OneFrame::restricted = sandbox_check(getpid(), nullptr, 0) != 0;
			OneFrame::require_mesa();
			ProjectSettings::get_singleton()->set_setting("rendering/rendering_device/driver.macos", "vulkan");
			ProjectSettings::get_singleton()->set_setting("rendering/rendering_device/fallback_to_opengl3", false);
		}
#endif
		// big pictures on 3D things come from disk only as big as they are seen (a game's own project.godot is read after this)
		ProjectSettings::get_singleton()->set_setting("rendering/textures/streaming/enabled", true);
		ProjectSettings::get_singleton()->set_setting("rendering/textures/streaming/max_lod", 4);
	}
	if (p_level == MODULE_INITIALIZATION_LEVEL_SERVERS) {
		// a game that does not say which physics has Jolt (Godot's own is not in here)
		const StringName physics = "physics/3d/physics_engine";
		if (const String asked = GLOBAL_GET(physics); asked.is_empty() || asked == "DEFAULT") {
			ProjectSettings::get_singleton()->set_setting(physics, "Jolt Physics");
		}
		static const GDExtensionInitializationFunction start = &command_physics_init;
		GDExtensionManager::get_singleton()->load_extension_from_function("libgodot://command", GDExtensionPtr<const GDExtensionInitializationFunction>(&start));
	}
}

void uninitialize_command_module(ModuleInitializationLevel p_level) {}
