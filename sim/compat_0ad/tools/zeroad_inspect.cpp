// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
//   zeroad_inspect [--mod DIR]... template NAME   resolved template, one path=value per line
//   zeroad_inspect [--mod DIR]... templates       every placeable template
//   zeroad_inspect [--mod DIR]... check-all       loads every template, reports failures
//   zeroad_inspect replay PATH/commands.txt       summary of a replay
// --mod mounts in order: give 0 A.D.'s "mod" first, then "public", then user mods.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "zeroad/replay.h"
#include "zeroad/template_loader.h"

using namespace zeroad;

int main(int argc, char** argv) {
	Vfs vfs;
	int i = 1;
	for (; i + 1 < argc && std::strcmp(argv[i], "--mod") == 0; i += 2) vfs.Mount(argv[i + 1]);
	if (i >= argc) { std::fprintf(stderr, "usage: see the header of zeroad_inspect.cpp\n"); return 2; }
	const std::string cmd = argv[i];

	if (cmd == "replay" && i + 1 < argc) {
		std::ifstream in(argv[i + 1], std::ios::binary);
		std::ostringstream ss;
		ss << in.rdbuf();
		Replay r;
		std::string err;
		if (!ParseReplay(ss.str(), r, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
		std::map<std::string, int> types;
		size_t cmds = 0;
		int ms = 0;
		for (const ReplayTurn& t : r.turns) {
			ms += t.lengthMs;
			for (const ReplayCommand& c : t.commands) { ++cmds; ++types[c.parsed.Str("type", "?")]; }
		}
		std::printf("engine %s\nmap %s\nturns %zu (%.1f min)\ncommands %zu\n", r.EngineVersion().c_str(), r.Map().c_str(), r.turns.size(), ms / 60000.0, cmds);
		for (const auto& [type, n] : types) std::printf("  %-24s %d\n", type.c_str(), n);
		return 0;
	}

	TemplateLoader loader(vfs);
	if (cmd == "template" && i + 1 < argc) {
		const ParamNode* n = loader.Load(argv[i + 1]);
		if (!n) { std::fprintf(stderr, "%s\n", loader.Error().c_str()); return 1; }
		std::fputs(n->Dump().c_str(), stdout);
		for (const std::string& w : loader.Warnings()) std::fprintf(stderr, "warning: %s\n", w.c_str());
		return 0;
	}
	if (cmd == "templates") {
		for (const std::string& t : loader.FindTemplates()) std::printf("%s\n", t.c_str());
		return 0;
	}
	if (cmd == "check-all") {
		int ok = 0, bad = 0;
		for (const std::string& t : loader.FindTemplates()) {
			if (loader.Load(t)) ++ok;
			else { ++bad; std::printf("FAIL %s: %s\n", t.c_str(), loader.Error().c_str()); }
		}
		std::printf("%d templates loaded, %d failed, %zu warnings\n", ok, bad, loader.Warnings().size());
		return bad ? 1 : 0;
	}
	std::fprintf(stderr, "unknown command %s\n", cmd.c_str());
	return 2;
}
