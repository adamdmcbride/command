// What the machine this runs on says about its heat, its power and its memory.
// Knows no game and no Godot. Whatever a system does not say stays unknown (-1):
// nothing is guessed, and nothing here is read by the simulation.
//
//   Linux    thermal zones and their trip points, cpufreq, pressure stall
//            information, meminfo, power supplies, and a Raspberry Pi's firmware
//            (the kernel's get_throttled, its voltage alarm, else vcgencmd)
//   macOS    the thermal pressure level, low power mode, memory pressure level
//   iOS      the thermal state, Low Power Mode, and as memory the app's own limit
//            (apple_device.h): total is what the app may hold, available what it
//            may still take; the device's memory is deviceMemory
//   Windows  power source, battery saver, memory load
//
// A read touches files and may start a program (vcgencmd): not for a thread that
// draws. MachineWatch below reads on a thread of its own.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace machine {

enum Source { kSourceUnknown = -1, kBattery = 0, kMains = 1 };
// Bits of a Raspberry Pi's get_throttled. The upper ones say "since the start".
enum Throttled : uint32_t { kUnderVoltage = 1u << 0, kCapped = 1u << 1, kThrottled = 1u << 2, kSoftLimit = 1u << 3 };

struct State {
	std::string model;            // "Raspberry Pi 5 Model B Rev 1.0" (Linux devices that say it)
	// heat
	double celsius = -1;          // of the processor; the hottest zone where none is the processor's
	double limitCelsius = -1;     // the least of that zone's passive or hot trip points
	int pressure = -1;            // what the system itself says: 0 none, 1 some, 2 much, 3 critical
	int64_t throttled = -1;       // get_throttled; -1: nobody says
	double frequency = -1;        // the fastest processor kind: what it is allowed / could do at most (1.0: all)
	// power
	int source = kSourceUnknown;
	int charge = -1;              // percent
	int saver = -1;               // the player asked the system to save power
	// memory (MB)
	int64_t memoryTotal = -1, memoryAvailable = -1, swapTotal = -1, swapFree = -1;
	int64_t deviceMemory = -1;    // iOS: the device's, where memoryTotal is the app's limit
	double stallSome = -1, stallFull = -1;   // percent of the last 10 s in which something, or everything, waited for memory
	int memoryPressure = -1;      // the system's own word: 0 none, 1 some, 2 much
	double cpuStall = -1;         // percent of the last 10 s in which something waited for a processor

	bool Now(Throttled bit) const { return throttled >= 0 && (uint64_t(throttled) & bit) != 0; }
	bool Since(Throttled bit) const { return throttled >= 0 && (uint64_t(throttled) & (uint64_t(bit) << 16)) != 0; }
};

// `root` is put before every path (tests: a directory made to look like a system);
// with a root only files under it are read, as Linux, on any system.
State Read(const std::string& root = "");
// For the tests of what the files say.
State ReadLinux(const std::string& root);

// Reads every `everyMs` on a thread of its own, from the first Latest() on.
class MachineWatch {
public:
	explicit MachineWatch(std::string root = "", int everyMs = 2000) : root_(std::move(root)), everyMs_(everyMs) {}
	~MachineWatch();
	MachineWatch(const MachineWatch&) = delete;
	MachineWatch& operator=(const MachineWatch&) = delete;
	// False until something was read.
	bool Latest(State* out);

private:
	void Work();
	std::string root_;
	int everyMs_;
	std::mutex mutex_;
	std::condition_variable wake_;
	std::thread thread_;
	bool quit_ = false, read_ = false;
	State state_;
};

}  // namespace machine
