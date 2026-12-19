// See machine_state.h.
#include "machine_state.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <CoreFoundation/CoreFoundation.h>
#if TARGET_OS_OSX
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#endif
#include <mach/mach.h>
#include <notify.h>
#include <sys/sysctl.h>
#if !TARGET_OS_OSX
#include "apple_device.h"
#endif
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace machine {

namespace {

namespace fs = std::filesystem;

// The beginning of a small file; a device tree's text ends with a zero byte.
std::string Text(const std::string& path) {
	std::string text;
	if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
		char buffer[16384];
		const size_t n = std::fread(buffer, 1, sizeof buffer, f);
		text.assign(buffer, n);
		std::fclose(f);
	}
	while (!text.empty() && (text.back() == '\0' || text.back() == '\n' || text.back() == ' ' || text.back() == '\r')) text.pop_back();
	return text;
}

bool Number(const std::string& path, double* out) {
	const std::string text = Text(path);
	char* end = nullptr;
	const double value = std::strtod(text.c_str(), &end);
	if (end == text.c_str()) return false;
	*out = value;
	return true;
}

std::vector<std::string> Entries(const std::string& dir, const char* prefix) {
	std::vector<std::string> names;
	std::error_code error;
	for (fs::directory_iterator it(dir, error), last; !error && it != last; it.increment(error)) {
		const std::string name = it->path().filename().string();
		if (name.rfind(prefix, 0) == 0) names.push_back(name);
	}
	std::sort(names.begin(), names.end());
	return names;
}

void Heat(const std::string& root, State* s) {
	const std::string dir = root + "/sys/class/thermal";
	bool processor = false;
	for (const std::string& name : Entries(dir, "thermal_zone")) {
		const std::string zone = dir + "/" + name;
		double milli = 0;
		// (a sensor that is off answers nothing, zero or an absurd number)
		if (!Number(zone + "/temp", &milli) || milli <= 0 || milli > 150000) continue;
		const std::string type = Text(zone + "/type");
		const bool is = type.find("cpu") != std::string::npos || type.find("pkg") != std::string::npos || type.find("soc") != std::string::npos || type.find("CPU") != std::string::npos;
		if ((processor && !is) || (processor == is && milli / 1000 <= s->celsius)) continue;
		processor = processor || is;
		s->celsius = milli / 1000;
		s->limitCelsius = -1;
		for (int trip = 0; trip < 16; ++trip) {
			const std::string base = zone + "/trip_point_" + std::to_string(trip);
			const std::string kind = Text(base + "_type");
			if (kind.empty()) break;
			double limit = 0;
			if ((kind == "passive" || kind == "hot") && Number(base + "_temp", &limit) && limit > 0 && limit <= 150000 && (s->limitCelsius < 0 || limit / 1000 < s->limitCelsius)) s->limitCelsius = limit / 1000;
		}
	}
	// what the fastest kind of core may do now, of what it could do
	double best = -1;
	const std::string frequencies = root + "/sys/devices/system/cpu/cpufreq";
	for (const std::string& name : Entries(frequencies, "policy")) {
		double most = 0, allowed = 0;
		if (!Number(frequencies + "/" + name + "/cpuinfo_max_freq", &most) || most <= 0 || most < best) continue;
		if (!Number(frequencies + "/" + name + "/scaling_max_freq", &allowed) || allowed <= 0) continue;
		best = most;
		s->frequency = std::min(allowed / most, 1.0);
	}
}

// 0x50000 or 50000 (hexadecimal either way)
void Firmware(const std::string& root, State* s) {
	std::string text = Text(root + "/sys/devices/platform/soc/soc:firmware/get_throttled");
	if (text.empty()) text = Text(root + "/sys/devices/platform/axi/soc:firmware/get_throttled");
#if !defined(_WIN32)
	if (text.empty() && s->model.find("Raspberry Pi") != std::string::npos) {
		const std::string program = root + "/usr/bin/vcgencmd";
		std::error_code error;
		// (a root with a quote in it is nobody's)
		if (fs::exists(program, error) && program.find('\'') == std::string::npos) {
			if (std::FILE* p = popen(("'" + program + "' get_throttled 2>/dev/null").c_str(), "r")) {
				char buffer[128];
				if (std::fgets(buffer, sizeof buffer, p) != nullptr) text = buffer;
				pclose(p);
				// (an error message is no number)
				text = (text.rfind("throttled=", 0) == 0) ? text.substr(10) : std::string();
			}
		}
	}
#endif
	if (!text.empty()) {
		char* end = nullptr;
		const unsigned long long bits = std::strtoull(text.c_str(), &end, 16);
		const bool whole = *end == '\0' || *end == '\n' || *end == '\r';
		if (end != text.c_str() && whole && bits <= 0xFFFFFFFFull) s->throttled = int64_t(bits);
	}
	if (s->throttled >= 0) return;
	// without it: the voltage alarm a Pi's kernel keeps
	const std::string monitors = root + "/sys/class/hwmon";
	for (const std::string& name : Entries(monitors, "hwmon")) {
		double alarm = 0;
		if (Text(monitors + "/" + name + "/name") == "rpi_volt" && Number(monitors + "/" + name + "/in0_lcrit_alarm", &alarm)) s->throttled = (alarm > 0) ? int64_t(kUnderVoltage) : 0;
	}
}

void Power(const std::string& root, State* s) {
	const std::string dir = root + "/sys/class/power_supply";
	bool mains = false, off = false, battery = false, discharging = false;
	for (const std::string& name : Entries(dir, "")) {
		const std::string supply = dir + "/" + name;
		const std::string type = Text(supply + "/type");
		if (type == "Battery") {
			// (a mouse's battery is not the machine's)
			if (Text(supply + "/scope") == "Device") continue;
			battery = true;
			discharging = discharging || Text(supply + "/status") == "Discharging";
			double percent = 0;
			if (Number(supply + "/capacity", &percent)) s->charge = int(percent);
		} else if (type == "Mains" || type.rfind("USB", 0) == 0) {
			double online = 0;
			if (Number(supply + "/online", &online)) (online > 0 ? mains : off) = true;
		}
	}
	if (mains) s->source = kMains;
	else if (battery && (discharging || off)) s->source = kBattery;
	else if (battery) s->source = kMains;
	// (no supply at all says nothing: a board does not know what feeds it)
	const std::string profile = Text(root + "/sys/firmware/acpi/platform_profile");
	if (!profile.empty()) s->saver = (profile == "low-power") ? 1 : 0;
}

double Percent(const std::string& text, const char* line) {
	const size_t at = text.find(line);
	if (at == std::string::npos) return -1;
	const size_t average = text.find("avg10=", at);
	if (average == std::string::npos) return -1;
	return std::strtod(text.c_str() + average + 6, nullptr);
}

void Memory(const std::string& root, State* s) {
	const std::string text = Text(root + "/proc/meminfo");
	const auto megabytes = [&](const char* key) -> int64_t {
		size_t at = text.find(key);
		while (at != std::string::npos && at != 0 && text[at - 1] != '\n') at = text.find(key, at + 1);
		return (at == std::string::npos) ? -1 : std::strtoll(text.c_str() + at + std::strlen(key), nullptr, 10) / 1024;
	};
	s->memoryTotal = megabytes("MemTotal:");
	s->memoryAvailable = megabytes("MemAvailable:");
	s->swapTotal = megabytes("SwapTotal:");
	s->swapFree = megabytes("SwapFree:");
	const std::string stalls = Text(root + "/proc/pressure/memory");
	s->stallSome = Percent(stalls, "some ");
	s->stallFull = Percent(stalls, "full ");
	s->cpuStall = Percent(Text(root + "/proc/pressure/cpu"), "some ");
}

#if defined(__APPLE__)
int64_t Notified(const char* name) {
	int token = 0;
	uint64_t value = 0;
	if (notify_register_check(name, &token) != NOTIFY_STATUS_OK) return -1;
	const bool ok = notify_get_state(token, &value) == NOTIFY_STATUS_OK;
	notify_cancel(token);
	return ok ? int64_t(value) : -1;
}

State ReadMac() {
	State s;
	// OSThermalPressureLevel on macOS: nominal 0, moderate 1, heavy 2, trapping 3, sleeping 4
	const int64_t level = Notified("com.apple.system.thermalpressurelevel");
	if (level >= 0) s.pressure = int(std::min<int64_t>(level, 3));
	const int64_t saver = Notified("com.apple.system.lowpowermode");
	if (saver >= 0) s.saver = saver != 0;
#if TARGET_OS_OSX  // (iOS has no public power-source API: the source stays unknown)
	if (CFTypeRef info = IOPSCopyPowerSourcesInfo()) {
		if (CFStringRef type = IOPSGetProvidingPowerSourceType(info)) {
			if (CFStringCompare(type, CFSTR(kIOPMACPowerKey), 0) == kCFCompareEqualTo) s.source = kMains;
			else if (CFStringCompare(type, CFSTR(kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo) s.source = kBattery;
		}
		CFRelease(info);
	}
#endif
	uint64_t total = 0;
	size_t size = sizeof total;
	if (sysctlbyname("hw.memsize", &total, &size, nullptr, 0) == 0) s.memoryTotal = int64_t(total >> 20);
	vm_statistics64_data_t pages;
	mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
	const mach_port_t host = mach_host_self();
	vm_size_t page = 0;
	if (host_page_size(host, &page) == KERN_SUCCESS && host_statistics64(host, HOST_VM_INFO64, host_info64_t(&pages), &count) == KERN_SUCCESS)
		s.memoryAvailable = int64_t((uint64_t(pages.free_count) + pages.inactive_count + pages.purgeable_count) * page >> 20);
	mach_port_deallocate(mach_task_self(), host);
	// 1 normal, 2 warning, 4 critical
	int pressure = 0;
	size = sizeof pressure;
	if (sysctlbyname("kern.memorystatus_vm_pressure_level", &pressure, &size, nullptr, 0) == 0 && pressure > 0) s.memoryPressure = (pressure >= 4) ? 2 : (pressure >= 2 ? 1 : 0);
#if !TARGET_OS_OSX
	// iPhone, iPad, Apple TV (APPLE-FIX): the system's own heat (thermalState:
	// nominal, fair, serious, critical) and Low Power Mode; and the memory this app
	// may hold before the system ends it, not the device's: a budget of all of the
	// device's memory is one iOS ends the app for
	const apple::Process app = apple::ReadProcess();
	if (app.thermal >= 0) s.pressure = std::min(app.thermal, 3);
	if (app.lowPower >= 0) s.saver = app.lowPower;
	if (app.appLimitMb > 0) {
		s.deviceMemory = s.memoryTotal;
		s.memoryTotal = app.appLimitMb;
		s.memoryAvailable = app.appAvailableMb;
		s.memoryPressure = -1;             // (of the device: the app's limit says more)
	}
#endif
	return s;
}
#elif defined(_WIN32)
State ReadWindows() {
	State s;
	SYSTEM_POWER_STATUS power;
	if (GetSystemPowerStatus(&power)) {
		if (power.ACLineStatus <= 1) s.source = power.ACLineStatus;
		if (power.BatteryLifePercent <= 100) s.charge = power.BatteryLifePercent;
		// (Windows 10 on: battery saver)
		if (power.SystemStatusFlag <= 1) s.saver = power.SystemStatusFlag;
	}
	MEMORYSTATUSEX memory;
	memory.dwLength = sizeof memory;
	if (GlobalMemoryStatusEx(&memory)) {
		s.memoryTotal = int64_t(memory.ullTotalPhys >> 20);
		s.memoryAvailable = int64_t(memory.ullAvailPhys >> 20);
	}
	return s;
}
#endif

}  // namespace

State ReadLinux(const std::string& root) {
	State s;
	s.model = Text(root + "/proc/device-tree/model");
	Heat(root, &s);
	Firmware(root, &s);
	Power(root, &s);
	Memory(root, &s);
	return s;
}

State Read(const std::string& root) {
	if (!root.empty()) return ReadLinux(root);
#if defined(__APPLE__)
	return ReadMac();
#elif defined(_WIN32)
	return ReadWindows();
#else
	return ReadLinux(root);
#endif
}

MachineWatch::~MachineWatch() {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		quit_ = true;
	}
	wake_.notify_all();
	if (thread_.joinable()) thread_.join();
}

bool MachineWatch::Latest(State* out) {
	std::lock_guard<std::mutex> lock(mutex_);
	if (!thread_.joinable()) thread_ = std::thread([this] { Work(); });
	if (read_) *out = state_;
	return read_;
}

void MachineWatch::Work() {
	std::unique_lock<std::mutex> lock(mutex_);
	while (!quit_) {
		lock.unlock();
		const State now = Read(root_);
		lock.lock();
		state_ = now;
		read_ = true;
		wake_.wait_for(lock, std::chrono::milliseconds(everyMs_), [&] { return quit_; });
	}
}

}  // namespace machine
