#pragma once
#include <cstdint>
#include <string_view>

namespace CommandAdapter {
// Command OS publishes the default via a symlink. A rollback driver must
// remain a rollback even if the previous login used the Command prefix.
constexpr bool command_mesa(std::string_view selection, std::string_view resolved_icd) {
	return selection == "command" || ((selection.empty() || selection == "default") &&
			resolved_icd == "/opt/command-os/mesa-command/share/vulkan/icd.d/broadcom_icd.aarch64.json");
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
