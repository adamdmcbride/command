// What a machine says about heat, power and memory (godot/machine_state.h), from
// directories made to look like systems. On Linux also the system itself.
#include "machine_state.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
static int checks = 0, failures = 0;
#define CHECK(what) do { ++checks; if (!(what)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #what); } } while (0)
static bool Near(double a, double b) { return std::fabs(a - b) < 1e-6; }

static fs::path base;
static int made = 0;

struct Tree {
	std::string root = (base / std::to_string(made++)).string();
	Tree() { fs::create_directories(root); }
	Tree& Put(const std::string& path, const std::string& text) {
		const fs::path file = root + path;
		fs::create_directories(file.parent_path());
		std::ofstream(file, std::ios::binary) << text;
		return *this;
	}
	machine::State Read() const { return machine::Read(root); }
};

static void Nothing() {
	const machine::State s = Tree().Read();
	CHECK(s.model.empty() && s.celsius < 0 && s.limitCelsius < 0 && s.pressure < 0 && s.throttled < 0 && s.frequency < 0);
	CHECK(s.source == machine::kSourceUnknown && s.charge < 0 && s.saver < 0 && s.memoryTotal < 0 && s.memoryAvailable < 0 && s.stallSome < 0 && s.cpuStall < 0);
	CHECK(!s.Now(machine::kThrottled) && !s.Since(machine::kThrottled));
}

static Tree Pi5() {
	Tree t;
	t.Put("/proc/device-tree/model", std::string("Raspberry Pi 5 Model B Rev 1.0") + '\0');
	t.Put("/sys/class/thermal/thermal_zone0/type", "cpu-thermal\n").Put("/sys/class/thermal/thermal_zone0/temp", "61250\n");
	t.Put("/sys/class/thermal/thermal_zone0/trip_point_0_type", "critical\n").Put("/sys/class/thermal/thermal_zone0/trip_point_0_temp", "110000\n");
	t.Put("/sys/class/thermal/thermal_zone0/trip_point_1_type", "active\n").Put("/sys/class/thermal/thermal_zone0/trip_point_1_temp", "50000\n");
	t.Put("/sys/class/thermal/thermal_zone0/trip_point_2_type", "passive\n").Put("/sys/class/thermal/thermal_zone0/trip_point_2_temp", "85000\n");
	t.Put("/sys/devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "2400000\n").Put("/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq", "1800000\n");
	t.Put("/proc/meminfo", "MemTotal:        4137460 kB\nMemFree:          100000 kB\nMemAvailable:    2048000 kB\nSwapCached:            8 kB\nSwapTotal:        524272 kB\nSwapFree:         262136 kB\n");
	t.Put("/proc/pressure/memory", "some avg10=3.25 avg60=1.00 avg300=0.10 total=123\nfull avg10=1.50 avg60=0.40 avg300=0.02 total=45\n");
	t.Put("/proc/pressure/cpu", "some avg10=12.50 avg60=1.00 avg300=0.10 total=123\n");
	return t;
}

static void Pi() {
	Tree t = Pi5();
	machine::State s = t.Read();
	CHECK(s.model == "Raspberry Pi 5 Model B Rev 1.0");
	CHECK(Near(s.celsius, 61.25) && Near(s.limitCelsius, 85) && Near(s.frequency, 0.75));
	CHECK(s.memoryTotal == 4040 && s.memoryAvailable == 2000 && s.swapTotal == 511 && s.swapFree == 255);
	CHECK(Near(s.stallSome, 3.25) && Near(s.stallFull, 1.5) && Near(s.cpuStall, 12.5));
	CHECK(s.throttled < 0 && s.source == machine::kSourceUnknown && s.pressure < 0);
#ifndef _WIN32   // (a colon in a folder's name)
	// the firmware's word, hexadecimal with or without 0x
	t.Put("/sys/devices/platform/soc/soc:firmware/get_throttled", "50005\n");
	s = t.Read();
	CHECK(s.throttled == 0x50005 && s.Now(machine::kUnderVoltage) && s.Now(machine::kThrottled) && !s.Now(machine::kCapped));
	CHECK(s.Since(machine::kUnderVoltage) && s.Since(machine::kThrottled) && !s.Since(machine::kSoftLimit));
	t.Put("/sys/devices/platform/soc/soc:firmware/get_throttled", "0x0\n");
	CHECK(t.Read().throttled == 0);
	// rubbish is unknown
	t.Put("/sys/devices/platform/soc/soc:firmware/get_throttled", "soft fault\n");
	CHECK(t.Read().throttled < 0);
	t.Put("/sys/devices/platform/soc/soc:firmware/get_throttled", "fffffffffffffffff\n");
	CHECK(t.Read().throttled < 0);
#endif
	// the voltage alarm stands in
	t.Put("/sys/class/hwmon/hwmon0/name", "cpu_thermal\n").Put("/sys/class/hwmon/hwmon1/name", "rpi_volt\n").Put("/sys/class/hwmon/hwmon1/in0_lcrit_alarm", "1\n");
	s = t.Read();
	CHECK(s.Now(machine::kUnderVoltage) && !s.Now(machine::kThrottled));
	t.Put("/sys/class/hwmon/hwmon1/in0_lcrit_alarm", "0\n");
	CHECK(t.Read().throttled == 0);
}

static void Vcgencmd() {
#if !defined(_WIN32)
	Tree t = Pi5();
	const auto program = [&](const std::string& body) {
		t.Put("/usr/bin/vcgencmd", "#!/bin/sh\n" + body + "\n");
		fs::permissions(t.root + "/usr/bin/vcgencmd", fs::perms::owner_all);
	};
	program("[ \"$1\" = get_throttled ] && echo throttled=0xe0008");
	machine::State s = t.Read();
	CHECK(s.throttled == 0xe0008 && s.Now(machine::kSoftLimit) && s.Since(machine::kCapped));
	program("echo 'VCHI initialization failed'; exit 1");
	CHECK(t.Read().throttled < 0);
	program("echo 'error=2 error_msg=\"Invalid\"'");      // (a number, of another kind)
	CHECK(t.Read().throttled < 0);
	// no Pi: nothing is started
	Tree other;
	other.Put("/proc/device-tree/model", "Pine64 RockPro64").Put("/usr/bin/vcgencmd", "#!/bin/sh\necho throttled=0x4\n");
	fs::permissions(other.root + "/usr/bin/vcgencmd", fs::perms::owner_all);
	CHECK(other.Read().throttled < 0);
#endif
}

static void Zones() {
	// the processor's zone counts, not a hotter other one; sensors that are off do not
	Tree t;
	t.Put("/sys/class/thermal/thermal_zone0/type", "acpitz").Put("/sys/class/thermal/thermal_zone0/temp", "91000");
	t.Put("/sys/class/thermal/thermal_zone1/type", "x86_pkg_temp").Put("/sys/class/thermal/thermal_zone1/temp", "55000");
	t.Put("/sys/class/thermal/thermal_zone2/type", "iwlwifi_1").Put("/sys/class/thermal/thermal_zone2/temp", "-274000");
	t.Put("/sys/class/thermal/thermal_zone3/type", "cpu-off").Put("/sys/class/thermal/thermal_zone3/temp", "0");
	CHECK(Near(t.Read().celsius, 55));
	// without the processor's: the hottest
	Tree u;
	u.Put("/sys/class/thermal/thermal_zone0/type", "bat").Put("/sys/class/thermal/thermal_zone0/temp", "31000");
	u.Put("/sys/class/thermal/thermal_zone1/type", "acpitz").Put("/sys/class/thermal/thermal_zone1/temp", "47000");
	CHECK(Near(u.Read().celsius, 47));
	// of two processor zones the hotter, with its own limit; the order does not matter
	Tree v;
	v.Put("/sys/class/thermal/thermal_zone0/type", "cpu-big").Put("/sys/class/thermal/thermal_zone0/temp", "80000").Put("/sys/class/thermal/thermal_zone0/trip_point_0_type", "passive").Put("/sys/class/thermal/thermal_zone0/trip_point_0_temp", "95000");
	v.Put("/sys/class/thermal/thermal_zone1/type", "cpu-little").Put("/sys/class/thermal/thermal_zone1/temp", "70000").Put("/sys/class/thermal/thermal_zone1/trip_point_0_type", "passive").Put("/sys/class/thermal/thermal_zone1/trip_point_0_temp", "75000");
	CHECK(Near(v.Read().celsius, 80) && Near(v.Read().limitCelsius, 95));
	// of the kinds of cores the fastest one's limit
	Tree w;
	w.Put("/sys/devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "1800000").Put("/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq", "1800000");
	w.Put("/sys/devices/system/cpu/cpufreq/policy4/cpuinfo_max_freq", "2400000").Put("/sys/devices/system/cpu/cpufreq/policy4/scaling_max_freq", "1200000");
	CHECK(Near(w.Read().frequency, 0.5));
}

static void Supplies() {
	Tree none;
	CHECK(none.Read().source == machine::kSourceUnknown);
	Tree laptop;
	laptop.Put("/sys/class/power_supply/AC/type", "Mains").Put("/sys/class/power_supply/AC/online", "0");
	laptop.Put("/sys/class/power_supply/BAT0/type", "Battery").Put("/sys/class/power_supply/BAT0/status", "Discharging").Put("/sys/class/power_supply/BAT0/capacity", "41");
	machine::State s = laptop.Read();
	CHECK(s.source == machine::kBattery && s.charge == 41 && s.saver < 0);
	laptop.Put("/sys/class/power_supply/AC/online", "1").Put("/sys/class/power_supply/BAT0/status", "Charging").Put("/sys/firmware/acpi/platform_profile", "low-power\n");
	s = laptop.Read();
	CHECK(s.source == machine::kMains && s.saver == 1);
	laptop.Put("/sys/firmware/acpi/platform_profile", "balanced\n");
	CHECK(laptop.Read().saver == 0);
	Tree mouse;
	mouse.Put("/sys/class/power_supply/hidpp_battery_0/type", "Battery").Put("/sys/class/power_supply/hidpp_battery_0/scope", "Device").Put("/sys/class/power_supply/hidpp_battery_0/status", "Discharging").Put("/sys/class/power_supply/hidpp_battery_0/capacity", "9");
	CHECK(mouse.Read().source == machine::kSourceUnknown && mouse.Read().charge < 0);
}

static void Broken() {
	Tree t;
	t.Put("/proc/meminfo", "MemTotal:\nMemAvailableX: 9 kB\n").Put("/proc/pressure/memory", "").Put("/sys/class/thermal/thermal_zone0/temp", "hot").Put("/sys/devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "0");
	const machine::State s = t.Read();
	CHECK(s.memoryTotal <= 0 && s.memoryAvailable < 0 && s.stallSome < 0 && s.celsius < 0 && s.frequency < 0);
}

static void Watch() {
	Tree t = Pi5();
	machine::State s;
	{
		machine::MachineWatch watch(t.root, 5);
		CHECK(!watch.Latest(&s));              // (nothing read yet: it starts here)
		for (int i = 0; i < 2000 && !watch.Latest(&s); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
		CHECK(Near(s.celsius, 61.25));
		t.Put("/sys/class/thermal/thermal_zone0/temp", "82000\n");
		for (int i = 0; i < 2000 && !Near(s.celsius, 82); ++i) { watch.Latest(&s); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
		CHECK(Near(s.celsius, 82));
	}
	// ends at once, however long it would have slept
	const auto began = std::chrono::steady_clock::now();
	{ machine::MachineWatch slow(t.root, 600000); slow.Latest(&s); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
	CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(30));
	{ machine::MachineWatch never(t.root, 5); }
}

int main(int argc, char** argv) {
	base = fs::temp_directory_path() / ("machine_state_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	Nothing();
	Pi();
	Vcgencmd();
	Zones();
	Supplies();
	Broken();
	Watch();
	fs::remove_all(base);
	const machine::State s = machine::Read();
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
	CHECK(s.memoryTotal > 0 && s.memoryAvailable > 0 && s.memoryAvailable <= s.memoryTotal);
#endif
	if (argc > 1 && std::string(argv[1]) == "--show")
		std::printf("model=%s celsius=%g limit=%g pressure=%d throttled=%lld frequency=%g source=%d charge=%d saver=%d memory=%lld/%lld swap=%lld/%lld stall=%g/%g memory_pressure=%d cpu_stall=%g\n", s.model.c_str(), s.celsius, s.limitCelsius, s.pressure, (long long)s.throttled, s.frequency, s.source, s.charge, s.saver, (long long)s.memoryAvailable, (long long)s.memoryTotal, (long long)s.swapFree, (long long)s.swapTotal, s.stallSome, s.stallFull, s.memoryPressure, s.cpuStall);
	std::printf("MACHINE_STATE_TESTS checks=%d failures=%d\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
