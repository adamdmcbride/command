// What the operating system's game mode is for this program, and the few requests a
// program itself may make while a match is played. Knows no game and no Godot, and
// nothing here is read by the simulation: it changes how fast the machine runs the
// program, never what the program computes. See docs/GAME_MODE_SUPPORT.md.
//
//   macOS    Game Mode is the system's own: it turns on for a program that declares
//            itself a game (Info.plist LSApplicationCategoryType public.app-category.
//            *games, LSSupportsGameMode) when it is shown full screen. Nothing can be
//            asked; what the bundle declares and the calling thread's QoS class are
//            read.
//   Windows  Game Mode is on by default for the program in front. Godot itself raises
//            the process and joins its main thread to MMCSS "Games". Asked here: no
//            power throttling (EcoQoS) for the process while a match runs; optionally
//            a thread joined to MMCSS "Games". Read: the Game Mode setting, hardware
//            GPU scheduling, the player's GPU choice for this program.
//   Linux    Feral GameMode (gamemoded) when it is installed: asked for only when the
//            player wants it (libgamemode.so.0 is opened at run time; never needed).
//            Read: its status, the cores this process may use, the CPU governor.
#pragma once

#include <string>

namespace gamemode {

// Every number: 1 yes, 0 no, -1 not known / not on this system.
struct Report {
	std::string system;          // "macOS", "Windows", "Linux", "other"
	int offered = -1;            // the system has a game mode for this machine
	int setting = -1;            // the player's system setting allows it (Windows)
	int active = -1;             // known to be on for this process now (Linux)
	int declared = -1;           // the program says it is a game (macOS bundle)
	std::string bundle;          // macOS bundle identifier
	std::string category;        // macOS LSApplicationCategoryType
	int supports_key = -1;       // macOS LSSupportsGameMode
	std::string thread_qos;      // macOS QoS class of the calling thread
	int os_major = -1, os_minor = -1;
	int requested = 0;           // a match asked (Begin) and has not ended
	int high_qos = -1;           // Windows: power throttling switched off for the process by us
	int games_threads = 0;       // threads joined to MMCSS "Games" by us
	int hags = -1;               // Windows hardware-accelerated GPU scheduling
	int gpu_preference = -1;     // Windows Settings > Graphics for this program: 0 let Windows decide, 1 power saving, 2 high performance
	int library = -1;            // Linux libgamemode.so.0 found
	int cores = -1;              // processors online
	int cores_allowed = -1;      // of them, those this process may run on (Linux affinity)
	std::string governor;        // Linux cpu0 cpufreq governor
	std::string note;            // why a request was not made or failed
};

struct Options {
	bool high_qos = true;          // Windows: no EcoQoS for the process during a match
	bool linux_gamemode = false;   // Linux: ask gamemoded (it may pin cores: off by default)
};

Report Read();
// For a match: makes what Options allow and says what is now true. Counted: what a
// later Begin asks in addition is asked then; the last End undoes all of it (the
// system decides again). End without Begin does nothing.
Report Begin(const Options& options);
void End();
// Windows: the calling thread joins (or leaves) MMCSS "Games". Elsewhere false.
bool GamesTaskHere(bool join);

}  // namespace gamemode
