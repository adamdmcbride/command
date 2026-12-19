// Included only in the Dozen player. The exporter independently approves the
// player itself and the full inventory. This check runs in the renderer PID.
#pragma once

#include "command_sim_policy.h"
#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/extension/gdextension_manager.h"
#include "core/io/file_access_pack.h"
#include "core/os/os.h"
#include <windows.h>
#include <tlhelp32.h>

namespace CommandSimWindows {
using CommandSimPolicy::Text;
constexpr const char *descriptor_path = "res://commandsim.gdextension";

inline String normalized(const WCHAR *path) {
	return String::utf16(reinterpret_cast<const char16_t *>(path)).replace_char('\\', '/');
}

inline String image(HMODULE module) {
	WCHAR buffer[4096];
	const DWORD count = GetModuleFileNameW(module, buffer, 4096);
	return count && count < 4096 ? normalized(buffer) : String();
}

inline bool physical(HANDLE file, const String &expected) {
	BY_HANDLE_FILE_INFORMATION info;
	WCHAR path[4096];
	const DWORD count = GetFinalPathNameByHandleW(file, path, 4096, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	return count && count < 4096 && normalized(path) == "//?/" + expected &&
			GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
			!(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

// Hash the actual held handle and require a complete read. Keep writes and
// renames denied through extension loading, menu checks and gameplay.
inline HANDLE pin_file(const String &path, Text sha) {
	const HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16().get_data()), GENERIC_READ,
			FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (file == INVALID_HANDLE_VALUE) return file;
	CryptoCore::SHA256Context hash;
	LARGE_INTEGER size;
	unsigned char block[32768], result[32];
	if (physical(file, path) && GetFileSizeEx(file, &size) && size.QuadPart > 0 && hash.start() == OK) {
		while (size.QuadPart > 0) {
			const DWORD need = size.QuadPart < 32768 ? DWORD(size.QuadPart) : 32768;
			DWORD got = 0;
			if (!ReadFile(file, block, need, &got, nullptr) || got != need || hash.update(block, got) != OK) break;
			size.QuadPart -= got;
		}
		if (size.QuadPart == 0 && hash.finish(result) == OK && sha == String::hex_encode_buffer(result, 32).utf8().get_data()) return file;
	}
	CloseHandle(file);
	return INVALID_HANDLE_VALUE;
}

class Probe {
	HANDLE dll = INVALID_HANDLE_VALUE;
	HANDLE pck = INVALID_HANDLE_VALUE;
	Text name;

	static String root() { return image(nullptr).get_base_dir(); }

public:
	static uint32_t process() { return GetCurrentProcessId(); }
	static CommandSimPolicy::Player player() { return CommandSimPolicy::player(image(nullptr).get_file().utf8().get_data()); }
	static bool matches_arch(Text arch) { return arch == Engine::get_singleton()->get_architecture_name().utf8().get_data(); }

	static bool packed_command() {
		ProjectSettings *project = ProjectSettings::get_singleton();
		return project->is_using_datapack() && project->get_resource_path().is_empty() &&
				String(project->get_setting("application/config/name")) == "Command" &&
				PackedData::get_singleton()->has_path(descriptor_path);
	}

	// The Studio launcher inserts the explicit sibling pack first. A direct
	// standalone may also use ordinary implicit Command.pck discovery.
	static bool main_pack(bool direct) {
		CommandSimPolicy::PackArguments args(direct);
		const String sibling = root().path_join("Command.pck");
		for (const String &arg : OS::get_singleton()->get_cmdline_full_args()) {
			args.add(arg.utf8().get_data(), arg.replace_char('\\', '/') == sibling);
		}
		return args.valid();
	}

	static bool clean_directory(Text leaf) {
		WCHAR buffer[4096];
		const DWORD count = GetCurrentDirectoryW(4096, buffer);
		const String dir = root();
		if (!count || count >= 4096 || dir.is_empty() || normalized(buffer) != dir ||
				FileAccess::exists("res://bin/" + String::utf8(leaf.data(), leaf.size()))) return false;
		// The Windows loader tries CWD/bin before falling back to the sibling.
		const auto bin = dir.path_join("bin").utf16();
		return GetFileAttributesW(reinterpret_cast<LPCWSTR>(bin.get_data())) == INVALID_FILE_ATTRIBUTES &&
				GetLastError() == ERROR_FILE_NOT_FOUND;
	}

	static bool no_preload() {
		return !GetModuleHandleW(L"commandsim_gdextension.windows.x86_64.dll") &&
				!GetModuleHandleW(L"commandsim_gdextension.windows.arm64.dll");
	}

	static bool descriptor(Text expected) {
		return expected == FileAccess::get_sha256(descriptor_path).utf8().get_data();
	}

	bool pin(Text leaf, Text expected, Text pack) {
		name = leaf;
		pck = pin_file(root().path_join("Command.pck"), pack);
		if (pck == INVALID_HANDLE_VALUE) return false;
		dll = pin_file(root().path_join(String::utf8(leaf.data(), leaf.size())), expected);
		return dll != INVALID_HANDLE_VALUE;
	}

	bool same_directory() const {
		return clean_directory(name) && physical(pck, root().path_join("Command.pck"));
	}

	// A basename lookup is ambiguous if a second copy is resident. Inspect
	// only this renderer, require one image and an entry point in that image.
	bool loaded_sibling() const {
		const String leaf = String::utf8(name.data(), name.size());
		const String path = root().path_join(leaf);
		if (!physical(dll, path)) return false;
		const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, process());
		if (list == INVALID_HANDLE_VALUE) return false;
		MODULEENTRY32W entry = {};
		entry.dwSize = sizeof(entry);
		int matches = 0;
		bool valid = false;
		for (BOOL more = Module32FirstW(list, &entry); more; more = Module32NextW(list, &entry)) {
			if (normalized(entry.szModule).nocasecmp_to(leaf) != 0) continue;
			++matches;
			HMODULE owner = nullptr;
			const auto init = GetProcAddress(entry.hModule, "commandsim_library_init");
			valid = entry.th32ProcessID == process() && image(entry.hModule) == path && init &&
					GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
							reinterpret_cast<LPCWSTR>(init), &owner) && owner == entry.hModule;
		}
		const DWORD result = GetLastError();
		CloseHandle(list);
		return result == ERROR_NO_MORE_FILES && matches == 1 && valid;
	}

	static bool registered() {
		GDExtensionManager *manager = GDExtensionManager::get_singleton();
		if (!manager->is_extension_loaded(descriptor_path)) return false;
		const Ref<GDExtension> extension = manager->get_extension(descriptor_path);
		for (const String &path : manager->get_loaded_extensions()) {
			if (path != descriptor_path && path != "libgodot://command") return false;
		}
		return extension.is_valid() && extension->is_library_open() && ClassDB::class_exists("CommandSimNative") &&
				ClassDB::is_gdextension("CommandSimNative") && ClassDB::can_instantiate("CommandSimNative");
	}
};
} // namespace CommandSimWindows

class CommandSimPackage : public Object {
	GDCLASS(CommandSimPackage, Object);
	inline static CommandSimPolicy::Session session;
	inline static CommandSimWindows::Probe probe;

	static bool ready(const Variant &p_override) {
		return session.ready(probe, p_override.get_type() == Variant::NIL ||
				(p_override.get_type() == Variant::STRING && FileAccess::exists(String(p_override))));
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_static_method("CommandSimPackage", D_METHOD("ready", "library"), &CommandSimPackage::ready);
	}

public:
	static bool prepare() { return session.prepare(probe, CommandSimPolicy::approved); }
};
