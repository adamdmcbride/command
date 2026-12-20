#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace adaptive {
// A Command OS kit may further restrict the live device. Never replay a file as
// dispatcher commands. In particular, samples, approvals and handoffs are local.
struct DriverCaps {
	uint64_t textures;
	bool compute, storage, sgsr, handoff;
	bool filtered = false;
	bool raster_sgsr = false;

	bool full() const { return textures >= 48 && compute && storage; }

	bool restrict_to(std::string_view file, const std::string &key) {
		if (file.size() > 4096 || key.empty() || key.find_first_of("\"\r\n") != std::string::npos) return false;
		if (file.ends_with("\n")) file.remove_suffix(1);
		if (file.ends_with("\r")) file.remove_suffix(1);
		const std::string prefix = "machine key=\"" + key + "\" api=vulkan has=";
		if (!file.starts_with(prefix)) return false;
		file.remove_prefix(prefix.size());
		if (file.empty() || file.front() == ',' || file.back() == ',' || file.find(",,") != file.npos ||
				file.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_,") != file.npos) return false;
		const std::string list = "," + std::string(file) + ",";
		compute &= list.find(",compute,") != list.npos;
		storage &= list.find(",storage_images,") != list.npos;
		uint64_t ceiling = 0;
		for (unsigned slots : {16, 32, 48, 64, 128}) {
			if (slots <= textures && list.find(",sampled_images_" + std::to_string(slots) + ",") != list.npos) ceiling = slots;
		}
		textures = ceiling;
		filtered = true;
		return true;
	}

	std::string tokens() const {
		std::string result;
		auto add = [&](const std::string &token) {
			if (!result.empty()) result += ',';
			result += token;
		};
		if (compute) add("compute");
		if (storage) add("storage_images");
		for (unsigned slots : {16, 32, 48, 64, 128})
			if (textures >= slots) add("sampled_images_" + std::to_string(slots));
		if (sgsr && (full() || raster_sgsr)) add("studio_sgsr");
		if (full() && handoff) add("mesa_handoff");
		return result;
	}
};
} // namespace adaptive
