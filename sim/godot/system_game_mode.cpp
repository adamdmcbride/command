// See system_game_mode.h.
#include "system_game_mode.h"

#include <cstdio>
#include <cstring>
#include <mutex>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <sys/sysctl.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <sched.h>
#include <unistd.h>
#endif

namespace gamemode {

namespace {

std::mutex mutex_;
int begun_ = 0;                // Begin()s not yet ended
int games_threads_ = 0;
std::string note_;

#if defined(_WIN32)
bool high_qos_ = false;

// (by name: no import library, and nothing missing on an older Windows stops the load)
template <typename F>
F Function(const wchar_t* library, const char* name) {
	HMODULE module = GetModuleHandleW(library);
	if (module == nullptr) module = LoadLibraryW(library);
	return module == nullptr ? nullptr : reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

// processthreadsapi.h, Windows 8 and later; written out for headers that lack it
struct PowerThrottlingState {
	ULONG Version;
	ULONG ControlMask;
	ULONG StateMask;
};
constexpr int kProcessPowerThrottling = 4;          // PROCESS_INFORMATION_CLASS
constexpr ULONG kPowerThrottlingVersion = 1;        // PROCESS_POWER_THROTTLING_CURRENT_VERSION
constexpr ULONG kExecutionSpeed = 0x1;              // PROCESS_POWER_THROTTLING_EXECUTION_SPEED
using SetProcessInformationFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);

bool PowerThrottling(ULONG control, ULONG state) {
	const auto set = Function<SetProcessInformationFn>(L"kernel32.dll", "SetProcessInformation");
	if (set == nullptr) return false;
	PowerThrottlingState value{kPowerThrottlingVersion, control, state};
	return set(GetCurrentProcess(), kProcessPowerThrottling, &value, sizeof value) != 0;
}

int RegistryNumber(HKEY root, const wchar_t* key, const wchar_t* name) {
	DWORD value = 0, size = sizeof value;
	if (RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return -1;
	return int(value);
}

std::wstring RegistryText(HKEY root, const wchar_t* key, const wchar_t* name) {
	wchar_t text[512];
	DWORD size = sizeof text;
	if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS) return {};
	return text;
}

thread_local HANDLE games_task_ = nullptr;
#elif defined(__linux__)
// libgamemode's own entry points (gamemode_client.h calls the same, by these names)
struct Library {
	void* handle = nullptr;
	int (*start)() = nullptr;
	int (*end)() = nullptr;
	int (*status)() = nullptr;
	const char* (*error)() = nullptr;
	bool tried = false;
};
Library gamemode_;
bool asked_ = false;

Library& Open() {
	if (!gamemode_.tried) {
		gamemode_.tried = true;
		for (const char* name : {"libgamemode.so.0", "libgamemode.so"}) {
			gamemode_.handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
			if (gamemode_.handle != nullptr) break;
		}
		if (gamemode_.handle != nullptr) {
			gamemode_.start = reinterpret_cast<int (*)()>(dlsym(gamemode_.handle, "real_gamemode_request_start"));
			gamemode_.end = reinterpret_cast<int (*)()>(dlsym(gamemode_.handle, "real_gamemode_request_end"));
			gamemode_.status = reinterpret_cast<int (*)()>(dlsym(gamemode_.handle, "real_gamemode_query_status"));
			gamemode_.error = reinterpret_cast<const char* (*)()>(dlsym(gamemode_.handle, "real_gamemode_error_string"));
			if (gamemode_.start == nullptr || gamemode_.end == nullptr || gamemode_.status == nullptr) {
				dlclose(gamemode_.handle);
				gamemode_ = Library{};
				gamemode_.tried = true;
			}
		}
	}
	return gamemode_;
}

std::string FirstLine(const char* path) {
	char line[128] = {};
	if (std::FILE* f = std::fopen(path, "r")) {
		if (std::fgets(line, sizeof line, f) == nullptr) line[0] = 0;
		std::fclose(f);
	}
	std::string text = line;
	while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
	return text;
}
#endif

#if defined(__APPLE__)
std::string Text(CFTypeRef value) {
	if (value == nullptr || CFGetTypeID(value) != CFStringGetTypeID()) return {};
	char text[256] = {};
	if (!CFStringGetCString(static_cast<CFStringRef>(value), text, sizeof text, kCFStringEncodingUTF8)) return {};
	return text;
}

const char* QosName(qos_class_t qos) {
	switch (qos) {
		case QOS_CLASS_USER_INTERACTIVE: return "user_interactive";
		case QOS_CLASS_USER_INITIATED: return "user_initiated";
		case QOS_CLASS_DEFAULT: return "default";
		case QOS_CLASS_UTILITY: return "utility";
		case QOS_CLASS_BACKGROUND: return "background";
		default: return "unspecified";
	}
}
#endif

void Version(Report& report) {
#if defined(__APPLE__)
	char text[32] = {};
	size_t size = sizeof text;
	if (sysctlbyname("kern.osproductversion", text, &size, nullptr, 0) == 0) std::sscanf(text, "%d.%d", &report.os_major, &report.os_minor);
#elif defined(_WIN32)
	// (GetVersionEx lies to programs without a manifest; the kernel's numbers do not)
	using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
	if (const auto get = Function<RtlGetVersionFn>(L"ntdll.dll", "RtlGetVersion")) {
		OSVERSIONINFOW info{};
		info.dwOSVersionInfoSize = sizeof info;
		if (get(&info) == 0) {
			report.os_major = int(info.dwMajorVersion);
			report.os_minor = int(info.dwBuildNumber);   // (Windows 10 and 11 are both 10: the build says which)
		}
	}
#else
	(void)report;
#endif
}

Report ReadLocked() {
	Report report;
	report.requested = begun_ > 0 ? 1 : 0;
	report.games_threads = games_threads_;
	report.note = note_;
	Version(report);
#if defined(__APPLE__)
	report.system = "macOS";
	int arm = 0;
	size_t size = sizeof arm;
	if (sysctlbyname("hw.optional.arm64", &arm, &size, nullptr, 0) != 0) arm = 0;
	// (Apple: macOS 14 or later on Apple silicon)
	report.offered = (report.os_major >= 14 && arm == 1) ? 1 : 0;
	if (CFBundleRef bundle = CFBundleGetMainBundle()) {
		report.bundle = Text(CFBundleGetIdentifier(bundle));
		report.category = Text(CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("LSApplicationCategoryType")));
		CFTypeRef supports = CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("LSSupportsGameMode"));
		if (supports != nullptr && CFGetTypeID(supports) == CFBooleanGetTypeID()) report.supports_key = CFBooleanGetValue(static_cast<CFBooleanRef>(supports)) ? 1 : 0;
	}
	const std::string& category = report.category;
	const bool game = category == "public.app-category.games" ||
	                  (category.rfind("public.app-category.", 0) == 0 && category.size() > 6 && category.compare(category.size() - 6, 6, "-games") == 0);
	// (an explicit NO turns it off; without the key macOS 26 "might not" turn it on)
	report.declared = (game && report.supports_key != 0) ? 1 : 0;
	report.thread_qos = QosName(qos_class_self());
	report.cores = int(sysconf(_SC_NPROCESSORS_ONLN));
#elif defined(_WIN32)
	report.system = "Windows";
	report.offered = report.os_major >= 10 ? 1 : 0;
	// (Settings > Gaming > Game Mode; not written until the player changes it: on)
	const int setting = RegistryNumber(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled");
	report.setting = setting < 0 ? 1 : (setting != 0 ? 1 : 0);
	const int hags = RegistryNumber(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode");
	report.hags = hags == 2 ? 1 : (hags == 1 ? 0 : -1);
	wchar_t path[MAX_PATH * 2] = {};
	const DWORD length = GetModuleFileNameW(nullptr, path, DWORD(sizeof path / sizeof path[0]));
	if (length > 0 && length < sizeof path / sizeof path[0]) {
		const std::wstring choice = RegistryText(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", path);
		const size_t at = choice.find(L"GpuPreference=");
		report.gpu_preference = (at == std::wstring::npos) ? 0 : int(choice[at + 14] - L'0');
		if (report.gpu_preference < 0 || report.gpu_preference > 2) report.gpu_preference = -1;
	}
	report.high_qos = high_qos_ ? 1 : 0;
	SYSTEM_INFO info{};
	GetSystemInfo(&info);
	report.cores = int(info.dwNumberOfProcessors);
#elif defined(__linux__)
	report.system = "Linux";
	Library& library = Open();
	report.library = library.handle != nullptr ? 1 : 0;
	report.offered = report.library;
	if (library.status != nullptr) {
		const int status = library.status();       // 0 off, 1 on, 2 on and this process registered
		report.active = status == 2 ? 1 : (status >= 0 ? 0 : -1);
	}
	report.cores = int(sysconf(_SC_NPROCESSORS_ONLN));
	cpu_set_t allowed;
	CPU_ZERO(&allowed);
	if (sched_getaffinity(0, sizeof allowed, &allowed) == 0) report.cores_allowed = CPU_COUNT(&allowed);
	report.governor = FirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
#else
	report.system = "other";
#endif
	return report;
}

}  // namespace

Report Read() {
	const std::lock_guard<std::mutex> lock(mutex_);
	return ReadLocked();
}

Report Begin(const Options& options) {
	const std::lock_guard<std::mutex> lock(mutex_);
	if (begun_ == 0) note_.clear();
	++begun_;
	// (what this one asks and an earlier one did not, is asked now)
#if defined(_WIN32)
	// HighQoS: ControlMask names the mechanism, StateMask 0 switches it off
	if (options.high_qos && !high_qos_) {
		high_qos_ = PowerThrottling(kExecutionSpeed, 0);
		if (!high_qos_) note_ = "SetProcessInformation(ProcessPowerThrottling) failed";
	}
#elif defined(__linux__)
	if (options.linux_gamemode && !asked_) {
		Library& library = Open();
		if (library.start == nullptr) {
			note_ = "libgamemode.so.0 not found";
		} else if (library.start() == 0) {
			asked_ = true;
		} else {
			note_ = library.error != nullptr ? library.error() : "gamemode_request_start failed";
		}
	}
#else
	(void)options;
#endif
	return ReadLocked();
}

void End() {
	const std::lock_guard<std::mutex> lock(mutex_);
	if (begun_ == 0 || --begun_ > 0) return;
#if defined(_WIN32)
	if (high_qos_) PowerThrottling(0, 0);          // (the system decides again)
	high_qos_ = false;
#elif defined(__linux__)
	if (asked_ && gamemode_.end != nullptr) gamemode_.end();
	asked_ = false;
#endif
}

bool GamesTaskHere(bool join) {
#if defined(_WIN32)
	using SetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
	using PriorityFn = BOOL(WINAPI*)(HANDLE, int);
	using RevertFn = BOOL(WINAPI*)(HANDLE);
	if (join == (games_task_ != nullptr)) return games_task_ != nullptr;
	if (join) {
		const auto set = Function<SetFn>(L"avrt.dll", "AvSetMmThreadCharacteristicsW");
		DWORD index = 0;
		games_task_ = set != nullptr ? set(L"Games", &index) : nullptr;
		if (games_task_ == nullptr) return false;
		// (normal within the task: Godot's main thread has "critical"; this one waits on nobody)
		if (const auto priority = Function<PriorityFn>(L"avrt.dll", "AvSetMmThreadPriority")) priority(games_task_, 0 /* AVRT_PRIORITY_NORMAL */);
	} else {
		if (const auto revert = Function<RevertFn>(L"avrt.dll", "AvRevertMmThreadCharacteristics")) revert(games_task_);
		games_task_ = nullptr;
	}
	const std::lock_guard<std::mutex> lock(mutex_);
	games_threads_ += join ? 1 : -1;
	return join;
#else
	(void)join;
	return false;
#endif
}

}  // namespace gamemode
