#include "../adapter_count.h"

using CommandAdapter::single_v3d;
constexpr bool detected(std::string_view name) {
	return single_v3d(1, 0x14e4, name, -1, false, false, true);
}
static_assert(detected("V3D 7.1"));
static_assert(detected("V3D 7.1.10.2"));
static_assert(!detected("V3D 7.10"));
static_assert(!detected("V3D 7.1."));
static_assert(!detected("V3D 7.1.x"));
static_assert(!detected("V3D 7.1..1"));
static_assert(!detected(""));
constexpr bool matrix() {
	for (unsigned count = 0; count < 4; ++count) {
		for (unsigned flags = 0; flags < 32; ++flags) {
			bool result = single_v3d(count, (flags & 1) ? 1 : 0x14e4, "V3D 7.1",
					(flags & 2) ? 0 : -1, flags & 4, flags & 8, !(flags & 16));
			if (result != (count == 1 && flags == 0)) {
				return false;
			}
		}
	}
	return true;
}
static_assert(matrix());

constexpr bool default_manifest_with(std::string_view variable) {
	return CommandAdapter::use_system_manifest([variable](const char *name) { return variable == name; });
}
static_assert(default_manifest_with(""));
static_assert(!default_manifest_with("VK_DRIVER_FILES"));
static_assert(!default_manifest_with("VK_ICD_FILENAMES"));
static_assert(!default_manifest_with("VK_ADD_DRIVER_FILES"));
static_assert(!default_manifest_with("VK_LOADER_DRIVERS_SELECT"));
static_assert(!default_manifest_with("VK_LOADER_DRIVERS_DISABLE"));

constexpr auto command_icd = "/opt/command-os/mesa-command/share/vulkan/icd.d/broadcom_icd.aarch64.json";
constexpr auto board_icd = "/opt/command-os/mesa-next-de4ef02374f7/share/vulkan/icd.d/broadcom_icd.aarch64.json";
static_assert(CommandAdapter::command_mesa("", board_icd));
static_assert(CommandAdapter::command_mesa("default", board_icd));
static_assert(!CommandAdapter::command_mesa("27", board_icd));
static_assert(!CommandAdapter::command_mesa("", "/opt/command-os/mesa-next-other/share/vulkan/icd.d/broadcom_icd.aarch64.json"));
static_assert(CommandAdapter::command_mesa("", command_icd));
static_assert(CommandAdapter::command_mesa("default", command_icd));
static_assert(CommandAdapter::command_mesa("command", ""));
static_assert(!CommandAdapter::command_mesa("27", command_icd));
static_assert(!CommandAdapter::command_mesa("26.2.8", command_icd));
static_assert(!CommandAdapter::command_mesa("default", "/opt/command-os/mesa27/share/vulkan/icd.d/broadcom_icd.aarch64.json"));
static_assert(!CommandAdapter::command_mesa("", ""));

constexpr auto intel_icd = "/opt/command-os/desktop-mesa27-joint-v/hasvk.json";
static_assert(CommandAdapter::managed_hasvk("command", intel_icd));
static_assert(!CommandAdapter::managed_hasvk("", intel_icd));
static_assert(!CommandAdapter::managed_hasvk("default", intel_icd));
static_assert(!CommandAdapter::managed_hasvk("command", ""));
static_assert(!CommandAdapter::managed_hasvk("command", board_icd));
static_assert(!CommandAdapter::managed_hasvk("command", "/opt/command-os/desktop-mesa27-joint-v/hasvk.json:other"));
