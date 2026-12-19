// Command's Windows template only. No sidecar or environment approvals.
#pragma once

#include <cstdint>
#include <string_view>

namespace CommandSimPolicy {
using Text = std::string_view;
enum class Role { NONE, STANDALONE, LAUNCHER };
enum class Player { OTHER, STANDALONE, PORTABLE, AVX2 };

inline Player player(Text name) {
	if (name == "Command.exe") return Player::STANDALONE;
	if (name == "Command.exe.portable.exe") return Player::PORTABLE;
	if (name == "Command.exe.avx2.exe") return Player::AVX2;
	return Player::OTHER;
}

inline Text library(Text arch) {
	if (arch == "x86_64") return "commandsim_gdextension.windows.x86_64.dll";
	if (arch == "arm64") return "commandsim_gdextension.windows.arm64.dll";
	return {};
}

inline bool digest(Text value) {
	return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == Text::npos;
}

// Only the implicit standalone and the launcher's first, explicit pack
// are supported. A token consumed by some other option is not a delimiter.
class PackArguments {
	enum State { FIRST, VALUE, OPTIONS, GPU, USER, INVALID };
	State state = FIRST;
	bool implicit;
	bool gpu = false;

public:
	explicit PackArguments(bool direct) : implicit(direct) {}
	void add(Text arg, bool sibling) {
		if (state == USER || state == INVALID) return;
		if (state == VALUE) {
			state = sibling ? OPTIONS : INVALID;
		} else if (state == GPU) {
			state = !arg.empty() && arg.find_first_not_of("0123456789") == Text::npos ? OPTIONS : INVALID;
		} else if (state == FIRST && arg == "--main-pack") {
			state = VALUE;
		} else if (state == FIRST && !implicit) {
			state = INVALID;
		} else if (arg == "--" || arg == "++") {
			state = USER;
		} else if (!gpu && arg == "--gpu-index") {
			state = GPU;
			gpu = true;
		} else {
			state = arg == "--windowed" || arg == "--fullscreen" ? OPTIONS : INVALID;
		}
	}
	bool valid() const { return state == OPTIONS || state == USER || (state == FIRST && implicit); }
};

struct Approval {
	Role role = Role::NONE;
	Text arch;
	Text dll_sha;
	Text pack_sha;
};

// Future values must match the independently reviewed final Windows app.
// No Windows application is currently approved.
inline constexpr Approval approved{};
inline constexpr Text descriptor_sha = "ecbe52e44cbc098674321fe1ade1048f052de0df2c9a89938c43a12e56c609b3";

// The native adapter holds the checked file handles for the renderer lifetime.
// A later clean working directory or ready class cannot repair a failed start.
class Session {
	uint32_t pid = 0;

public:
	template <class Probe>
	bool prepare(Probe &os, const Approval &pins) {
		pid = 0;
		const Player exe = os.player();
		if (exe == Player::OTHER || !os.packed_command()) return true;
		const bool direct = exe == Player::STANDALONE;
		const Text dll = library(pins.arch);
		if (pins.role != (direct ? Role::STANDALONE : Role::LAUNCHER) ||
				dll.empty() || !os.matches_arch(pins.arch) || !digest(pins.dll_sha) || !digest(pins.pack_sha) ||
				!os.main_pack(direct) || !os.clean_directory(dll) || !os.no_preload() ||
				!os.descriptor(descriptor_sha) || !os.pin(dll, pins.dll_sha, pins.pack_sha)) {
			return false;
		}
		pid = os.process();
		return pid != 0;
	}

	template <class Probe>
	bool ready(Probe &os, bool explicit_file_ok) const {
		return pid != 0 && pid == os.process() && explicit_file_ok && os.same_directory() &&
				os.loaded_sibling() && os.registered();
	}
};
} // namespace CommandSimPolicy
