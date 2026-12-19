// See system_game_mode_source.h.
#include "system_game_mode_source.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/string.hpp>

#include "system_game_mode.h"

using namespace godot;

namespace {

Dictionary ToDictionary(const gamemode::Report& report) {
	Dictionary d;
	d["system"] = String(report.system.c_str());
	d["offered"] = report.offered;
	d["setting"] = report.setting;
	d["active"] = report.active;
	d["declared"] = report.declared;
	d["bundle"] = String::utf8(report.bundle.c_str());
	d["category"] = String::utf8(report.category.c_str());
	d["supports_key"] = report.supports_key;
	d["thread_qos"] = String(report.thread_qos.c_str());
	d["os_major"] = report.os_major;
	d["os_minor"] = report.os_minor;
	d["requested"] = report.requested;
	d["high_qos"] = report.high_qos;
	d["games_threads"] = report.games_threads;
	d["hags"] = report.hags;
	d["gpu_preference"] = report.gpu_preference;
	d["library"] = report.library;
	d["cores"] = report.cores;
	d["cores_allowed"] = report.cores_allowed;
	d["governor"] = String(report.governor.c_str());
	d["note"] = String::utf8(report.note.c_str());
	return d;
}

}  // namespace

void SystemGameMode::_bind_methods() {
	ClassDB::bind_method(D_METHOD("report"), &SystemGameMode::report);
	ClassDB::bind_method(D_METHOD("begin", "options"), &SystemGameMode::begin);
	ClassDB::bind_method(D_METHOD("end"), &SystemGameMode::end);
	ClassDB::bind_method(D_METHOD("games_task_here", "join"), &SystemGameMode::games_task_here);
}

Dictionary SystemGameMode::report() { return ToDictionary(gamemode::Read()); }

Dictionary SystemGameMode::begin(const Dictionary& options) {
	gamemode::Options o;
	o.high_qos = bool(options.get("high_qos", true));
	o.linux_gamemode = bool(options.get("linux_gamemode", false));
	return ToDictionary(gamemode::Begin(o));
}

void SystemGameMode::end() { gamemode::End(); }

bool SystemGameMode::games_task_here(bool join) { return gamemode::GamesTaskHere(join); }
