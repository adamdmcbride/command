// BAR native simulation tooling (GPL v2 or later).
//
// The game's definitions under mod options, natively (multiplied_defs.h):
//
//   barsim_defs raw   --vfs DIR --lua DIR [key=value ...] > raw.json
//       what gamedata/defs.lua returns (LuaHost::RunDefsParser)
//   barsim_defs make  --vfs DIR --data DIR --out DIR [--base key=value]... [key=value ...]
//       the definition files with BAR's multipliers (MakeMultipliedDefs);
//       --lua defaults to DATA/lua; --changes prints every changed field;
//       --ai-export FILE: Recoil's AI definition answers too (OUT/ai_def_export.json)
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "barsim_lua/host.h"
#include "barsim_lua/multiplied_defs.h"

using namespace barsim;

namespace {

int Usage() {
	std::fprintf(stderr,
		"usage: barsim_defs raw --vfs DIR --lua DIR [key=value ...]\n"
		"       barsim_defs make --vfs DIR --data DIR --out DIR [--lua DIR] [--ai-export FILE] [--base key=value]... [--changes] [key=value ...]\n");
	return 2;
}

bool Option(const char* arg, std::map<std::string, std::string>& into) {
	const char* eq = std::strchr(arg, '=');
	if (eq == nullptr || eq == arg) return false;
	into[std::string(arg, size_t(eq - arg))] = eq + 1;
	return true;
}

}  // namespace

int main(int argc, char** argv) {
	if (argc < 2) return Usage();
	const std::string mode = argv[1];
	std::string vfs, lua, data, out, aiExport;
	bool changes = false;
	std::map<std::string, std::string> options, base;
	for (int i = 2; i < argc; i++) {
		const std::string a = argv[i];
		if (a == "--vfs" && i + 1 < argc) vfs = argv[++i];
		else if (a == "--lua" && i + 1 < argc) lua = argv[++i];
		else if (a == "--data" && i + 1 < argc) data = argv[++i];
		else if (a == "--out" && i + 1 < argc) out = argv[++i];
		else if (a == "--ai-export" && i + 1 < argc) aiExport = argv[++i];
		else if (a == "--base" && i + 1 < argc) { if (!Option(argv[++i], base)) return Usage(); }
		else if (a == "--changes") changes = true;
		else if (!Option(argv[i], options)) return Usage();
	}
	if (mode == "raw") {
		if (vfs.empty() || lua.empty()) return Usage();
		lua::HostConfig config;
		config.vfsDir = vfs;
		config.luaDefsDir = lua;
		config.modOptions = options;
		Json raw;
		std::string error;
		if (!lua::LuaHost::RunDefsParser(config, raw, error)) {
			std::fprintf(stderr, "barsim_defs: %s\n", error.c_str());
			return 1;
		}
		const std::string text = lua::JsonText(raw);
		std::fwrite(text.data(), 1, text.size(), stdout);
		std::fputc('\n', stdout);
		return 0;
	}
	if (mode == "make") {
		if (vfs.empty() || data.empty() || out.empty()) return Usage();
		lua::MultipliedDefsSpec spec;
		spec.vfsDir = vfs;
		spec.dataDir = data;
		spec.luaDir = lua.empty() ? data + "/lua" : lua;
		spec.baseModOptions = base;
		spec.modOptions = base;
		for (const auto& kv : options) spec.modOptions[kv.first] = kv.second;
		spec.outDir = out;
		spec.aiDefExport = aiExport;
		lua::MultipliedDefsReport report;
		std::string error;
		const bool ok = lua::MakeMultipliedDefs(spec, report, error);
		for (const std::string& m : report.mismatches) std::printf("MISMATCH %s\n", m.c_str());
		if (changes) for (const std::string& c : report.changes) std::printf("CHANGE %s\n", c.c_str());
		std::printf("BARSIM_DEFS %s checked=%d changed=%d mismatches=%zu%s%s\n", ok ? "PASS" : "FAIL", report.checkedFields,
		            report.changedFields, report.mismatches.size(), ok ? "" : " error=", ok ? "" : error.c_str());
		return ok ? 0 : 1;
	}
	return Usage();
}
