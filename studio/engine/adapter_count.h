#pragma once
#include <cstdint>
#include <string_view>

namespace CommandAdapter {
// An explicit discovery filter can bypass the system driver even when
// neither of the single-manifest environment variables is present.
template <class HasValue>
constexpr bool use_system_manifest(HasValue set) {
	return !set("VK_DRIVER_FILES") && !set("VK_ICD_FILENAMES") &&
			!set("VK_ADD_DRIVER_FILES") && !set("VK_LOADER_DRIVERS_SELECT") &&
			!set("VK_LOADER_DRIVERS_DISABLE");
}

// Only opt in on the managed Intel desktop when both selectors agree.
// Ordinary Linux Vulkan installations keep their own renderer choice.
constexpr bool managed_hasvk(std::string_view selection, std::string_view icd) {
	return selection == "command" && icd == "/opt/command-os/desktop-mesa27-joint-v/hasvk.json";
}

// Command OS publishes the default via a symlink. A rollback driver must
// remain a rollback even if the previous login used the Command prefix.
constexpr bool command_mesa(std::string_view selection, std::string_view resolved_icd) {
	const bool managed = resolved_icd == "/opt/command-os/mesa-command/share/vulkan/icd.d/broadcom_icd.aarch64.json" ||
			resolved_icd == "/opt/command-os/mesa-next-de4ef02374f7/share/vulkan/icd.d/broadcom_icd.aarch64.json";
	return selection == "command" || ((selection.empty() || selection == "default") && managed);
}

// Only consider a fresh automatic start. Never choose an index, alter the
// discovery cache, or persist this observation for a different player.
constexpr bool single_v3d(uint32_t count, uint32_t vendor, std::string_view name,
		int32_t requested, bool explicit_index, bool failed, bool automatic_vulkan) {
	if (!automatic_vulkan || failed || explicit_index || requested != -1 ||
			count != 1 || vendor != 0x14e4 || name.substr(0, 7) != "V3D 7.1") {
		return false;
	}
	for (size_t i = 7; i < name.size();) {
		if (name[i++] != '.' || i == name.size() || name[i] < '0' || name[i] > '9') {
			return false;
		}
		while (i < name.size() && name[i] >= '0' && name[i] <= '9') {
			++i;
		}
	}
	return true;
}
} // namespace CommandAdapter
