#include "machine_state_source.h"

#include <algorithm>

#include <godot_cpp/core/class_db.hpp>

using namespace godot;

void MachineStateSource::open(const String& root, int every_ms) {
	watch_ = std::make_unique<machine::MachineWatch>(std::string(root.utf8().get_data()), std::max(every_ms, 5));
}

Dictionary MachineStateSource::latest() {
	Dictionary d;
	if (!watch_) watch_ = std::make_unique<machine::MachineWatch>();
	machine::State s;
	if (!watch_->Latest(&s)) return d;
	d["model"] = String::utf8(s.model.c_str());
	d["celsius"] = s.celsius;
	d["limit_celsius"] = s.limitCelsius;
	d["pressure"] = s.pressure;
	d["throttled"] = s.throttled;
	d["frequency"] = s.frequency;
	d["source"] = s.source;
	d["charge"] = s.charge;
	d["saver"] = s.saver;
	d["memory_total_mb"] = s.memoryTotal;
	d["memory_available_mb"] = s.memoryAvailable;
	d["device_memory_mb"] = s.deviceMemory;
	d["swap_total_mb"] = s.swapTotal;
	d["swap_free_mb"] = s.swapFree;
	d["stall_some"] = s.stallSome;
	d["stall_full"] = s.stallFull;
	d["memory_pressure"] = s.memoryPressure;
	d["cpu_stall"] = s.cpuStall;
	return d;
}

void MachineStateSource::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "root", "every_ms"), &MachineStateSource::open);
	ClassDB::bind_method(D_METHOD("latest"), &MachineStateSource::latest);
}
