// See engine_memory.h.
#include "engine_memory.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>

#if defined(__APPLE__)
#include <fcntl.h>
#include <mach/mach.h>
#include <unistd.h>
#elif defined(__linux__)
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <malloc.h>
#include <psapi.h>
#endif
#if !defined(_WIN32)
#include <cerrno>
#include <cstdint>
#include <signal.h>
#include <sys/types.h>
#endif

namespace godot {

namespace {

#if defined(__linux__)
// "Name:   123 kB" of a file under /proc, in bytes; -1 without it.
int64_t proc_line(const char* path, const char* name) {
	FILE* file = std::fopen(path, "r");
	if (!file) return -1;
	char line[256];
	long long found = -1;
	const size_t length = std::strlen(name);
	while (std::fgets(line, sizeof line, file)) {
		if (std::strncmp(line, name, length) == 0 && line[length] == ':' && std::sscanf(line + length + 1, "%lld", &found) == 1) {
			found *= 1024;
			break;
		}
	}
	std::fclose(file);
	return found;
}
#endif

// What var_to_bytes wrote of nothing, booleans, numbers, texts, plain arrays and plain
// dictionaries. Every length is checked against what is left.
class Reader {
public:
	Reader(const uint8_t* data, size_t size, bool frozen) : at_(data), end_(data + size), frozen_(frozen) {}

	bool read(Variant& out, int depth) {
		uint32_t head;
		if (depth > 512 || !word(head)) return false;
		const uint32_t type = head & 0xFF, flags = head >> 16;
		if (head & 0xFF00) return false;
		switch (type) {
			case Variant::NIL:
				out = Variant();
				return flags == 0;
			case Variant::BOOL: {
				uint32_t value;
				if (flags != 0 || !word(value)) return false;
				out = value != 0;
				return true;
			}
			case Variant::INT: {
				if (flags > 1) return false;
				if (flags == 1) {
					int64_t value;
					if (!take(&value, 8)) return false;
					out = value;
				} else {
					int32_t value;
					if (!take(&value, 4)) return false;
					out = int64_t(value);
				}
				return true;
			}
			case Variant::FLOAT: {
				if (flags > 1) return false;
				if (flags == 1) {
					double value;
					if (!take(&value, 8)) return false;
					out = value;
				} else {
					float value;
					if (!take(&value, 4)) return false;
					out = double(value);
				}
				return true;
			}
			case Variant::STRING: {
				uint32_t length;
				if (flags != 0 || !word(length) || length > size_t(end_ - at_)) return false;
				const size_t padded = (size_t(length) + 3) & ~size_t(3);
				if (padded > size_t(end_ - at_)) return false;
				const std::string_view text(reinterpret_cast<const char*>(at_), length);
				at_ += padded;
				const auto found = texts_.find(text);
				if (found != texts_.end()) {
					out = found->second;
					return true;
				}
				out = String::utf8(text.data(), int64_t(text.size()));
				texts_.emplace(text, out);         // (the bytes outlive the reader)
				return true;
			}
			case Variant::DICTIONARY: {
				uint32_t count;
				if (flags != 0 || !word(count) || (count & 0x80000000u) || size_t(count) * 8 > size_t(end_ - at_)) return false;
				Dictionary dictionary;
				for (uint32_t index = 0; index < count; ++index) {
					Variant key, value;
					if (!read(key, depth + 1) || !read(value, depth + 1)) return false;
					dictionary[key] = value;
				}
				if (frozen_) dictionary.make_read_only();
				out = dictionary;
				return true;
			}
			case Variant::ARRAY: {
				uint32_t count;
				if (flags != 0 || !word(count) || (count & 0x80000000u) || size_t(count) * 4 > size_t(end_ - at_)) return false;
				Array array;
				array.resize(count);
				for (uint32_t index = 0; index < count; ++index) {
					Variant value;
					if (!read(value, depth + 1)) return false;
					array[index] = value;
				}
				if (frozen_) array.make_read_only();
				out = array;
				return true;
			}
			default:
				return false;
		}
	}

	bool done() const { return at_ == end_; }

private:
	bool take(void* to, size_t size) {
		if (size_t(end_ - at_) < size) return false;
		std::memcpy(to, at_, size);
		at_ += size;
		return true;
	}
	bool word(uint32_t& to) { return take(&to, 4); }

	const uint8_t *at_, *end_;
	bool frozen_;
	std::unordered_map<std::string_view, Variant> texts_;
};

}  // namespace

void EngineMemory::_bind_methods() {
	ClassDB::bind_static_method("EngineMemory", D_METHOD("process"), &EngineMemory::process);
	ClassDB::bind_static_method("EngineMemory", D_METHOD("release_free"), &EngineMemory::release_free);
	ClassDB::bind_static_method("EngineMemory", D_METHOD("unpack", "bytes", "frozen"), &EngineMemory::unpack);
	ClassDB::bind_static_method("EngineMemory", D_METHOD("sync_file", "path"), &EngineMemory::sync_file);
	ClassDB::bind_static_method("EngineMemory", D_METHOD("process_alive", "pid"), &EngineMemory::process_alive);
}

Dictionary EngineMemory::process() {
	int64_t held = -1, available = -1;
#if defined(__APPLE__)
	task_vm_info_data_t info;
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) held = int64_t(info.phys_footprint);
	vm_statistics64_data_t system;
	mach_msg_type_number_t words = HOST_VM_INFO64_COUNT;
	const mach_port_t host = mach_host_self();
	if (host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&system), &words) == KERN_SUCCESS)
		available = int64_t(system.free_count + system.inactive_count) * int64_t(vm_kernel_page_size);
	mach_port_deallocate(mach_task_self(), host);
#elif defined(__linux__)
	held = proc_line("/proc/self/smaps_rollup", "Pss");
	if (held < 0) held = proc_line("/proc/self/status", "VmRSS");
	available = proc_line("/proc/meminfo", "MemAvailable");
#elif defined(_WIN32)
	PROCESS_MEMORY_COUNTERS_EX info{};
	if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof info)) held = int64_t(info.PrivateUsage);
	MEMORYSTATUSEX system{};
	system.dwLength = sizeof system;
	if (GlobalMemoryStatusEx(&system)) available = int64_t(system.ullAvailPhys);
#endif
	Dictionary row;
	row["held"] = held;
	row["available"] = available;
	return row;
}

int64_t EngineMemory::release_free() {
	// (macOS 27 keeps freed pages until the system wants them: malloc_zone_pressure_relief
	// was tried and gives nothing back)
#if defined(__linux__) && defined(__GLIBC__)
	const int64_t before = proc_line("/proc/self/status", "VmRSS");
	malloc_trim(0);
	const int64_t after = proc_line("/proc/self/status", "VmRSS");
	return before > after ? before - after : 0;
#elif defined(_WIN32)
	_heapmin();
	return 0;
#else
	return 0;
#endif
}

Dictionary EngineMemory::unpack(const PackedByteArray& bytes, bool frozen) {
	Dictionary row;
	Variant value;
	bool ok = false;
	if (bytes.size() >= 4) {
		Reader reader(bytes.ptr(), size_t(bytes.size()), frozen);
		ok = reader.read(value, 0) && reader.done();
	}
	row["ok"] = ok;
	if (ok) row["value"] = value;
	return row;
}

bool EngineMemory::sync_file(const String& path) {
#if defined(__APPLE__) || defined(__linux__)
	const CharString name = path.utf8();
	const int file = ::open(name.get_data(), O_RDONLY);
	if (file < 0) return false;
	const bool synced = ::fsync(file) == 0;
	::close(file);
	const CharString folder = path.get_base_dir().utf8();
	const int directory = ::open(folder.get_data(), O_RDONLY);
	if (directory >= 0) {
		::fsync(directory);
		::close(directory);
	}
	return synced;
#elif defined(_WIN32)
	const Char16String name = path.utf16();
	const HANDLE file = CreateFileW(reinterpret_cast<const wchar_t*>(name.get_data()), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	// (one somebody else reads just now is not to be had: it is written, and reaches the disk when Windows likes)
	if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
	const bool synced = FlushFileBuffers(file) != 0;
	CloseHandle(file);
	return synced;
#else
	return true;
#endif
}

bool EngineMemory::process_alive(int64_t pid) {
	if (pid <= 0) return false;
#if defined(_WIN32)
	const HANDLE there = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
	if (there == nullptr) return GetLastError() == ERROR_ACCESS_DENIED;
	DWORD code = 0;
	const bool alive = GetExitCodeProcess(there, &code) && code == STILL_ACTIVE;
	CloseHandle(there);
	return alive;
#else
	if (pid > INT32_MAX) return false;
	return ::kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
}

}  // namespace godot
