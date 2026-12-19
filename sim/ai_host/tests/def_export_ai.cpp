// Command Engine, Skirmish AI host (GPL v2 or later).
//
// BarsimDefExport: a Skirmish AI that does nothing in the match. On EVENT_INIT
// it asks the engine, through the AI interface itself, every definition entry
// for every unit, weapon and feature definition (generated/def_export.inc),
// and the category names of the 32 bits, and writes the answers as JSON to
// the file its option "out" names. Run on the oracle, it gives Recoil's own
// answers, which the AI host then gives (link/defs_impl.cpp) and which check
// the answers it builds from the exported Lua definitions.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ExternalAI/Interface/AISEvents.h"
#include "ExternalAI/Interface/SSkirmishAICallback.h"
#include "System/ExportDefines.h"

namespace {

class Out {
public:
	explicit Out(FILE* f) : f_(f) {}
	void Open(char c) { std::fputc(c, f_); first_.push_back(true); }
	void Close(char c) { std::fputc(c, f_); first_.pop_back(); }
	void Sep() { if (!first_.back()) std::fputc(',', f_); first_.back() = false; }
	void Key(const char* k) { Sep(); Str(k); std::fputc(':', f_); }
	void PutF(float v) {
		if (std::isfinite(v)) std::fprintf(f_, "%.9g", double(v));
		else std::fprintf(f_, "\"%s\"", std::isnan(v) ? "nan" : (v > 0 ? "inf" : "-inf"));
	}
	void PutI(int v) { std::fprintf(f_, "%d", v); }
	void PutB(bool v) { std::fputs(v ? "true" : "false", f_); }
	void PutS(const char* s) { if (s == nullptr) std::fputs("null", f_); else Str(s); }
	void PutF3(const float* v) { Open('['); for (int i = 0; i < 3; ++i) { Sep(); PutF(v[i]); } Close(']'); }

private:
	void Str(const char* s) {
		std::fputc('"', f_);
		for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0; ++p) {
			if (*p == '"' || *p == '\\') std::fprintf(f_, "\\%c", *p);
			else if (*p < 0x20) std::fprintf(f_, "\\u%04x", *p);
			else if (*p < 0x80) std::fputc(*p, f_);
			else std::fprintf(f_, "\\u%04x", *p);   // one byte a character, as demo.py does
		}
		std::fputc('"', f_);
	}
	FILE* f_;
	std::vector<bool> first_;
};

#include "def_export.inc"

const SSkirmishAICallback* g_cb = nullptr;

int Export(int ai) {
	const char* path = g_cb->SkirmishAI_OptionValues_getValueByKey(ai, "out");
	if (path == nullptr || *path == '\0') { g_cb->Log_log(ai, "BarsimDefExport: no option \"out\""); return 1; }
	FILE* f = std::fopen(path, "w");
	if (f == nullptr) { g_cb->Log_log(ai, "BarsimDefExport: cannot write the file"); return 1; }
	// unbuffered: if an entry takes the engine down, the file ends at it
	std::setvbuf(f, nullptr, _IONBF, 0);
	Out o(f);
	o.Open('{');
	o.Key("schema"); o.PutS("barsim.ai_def_export.v1");
	o.Key("engine"); o.PutS(g_cb->Engine_Version_getNormal(ai));
	o.Key("categories");
	o.Open('[');
	for (int bit = 0; bit < 32; ++bit) {
		char name[256] = {0};
		g_cb->Game_getCategoryName(ai, int(1u << bit), name, int(sizeof(name)));
		o.Sep(); o.PutS(name);
	}
	o.Close(']');
	o.Key("WeaponDef_getNumDamageTypes"); o.PutI(g_cb->WeaponDef_getNumDamageTypes(ai));
	// units: ids from getUnitDefs
	{
		const int n = g_cb->getUnitDefs(ai, nullptr, 0);
		std::vector<int> ids(size_t(n > 0 ? n : 0));
		if (n > 0) g_cb->getUnitDefs(ai, ids.data(), n);
		o.Key("unit"); o.Open('{');
		for (const int id : ids) { char k[16]; std::snprintf(k, sizeof(k), "%d", id); o.Key(k); o.Open('{'); Export_unit(g_cb, ai, id, o); o.Close('}'); }
		o.Close('}');
	}
	{
		const int n = g_cb->getWeaponDefs(ai);
		o.Key("weapon"); o.Open('{');
		for (int id = 0; id < n; ++id) { char k[16]; std::snprintf(k, sizeof(k), "%d", id); o.Key(k); o.Open('{'); Export_weapon(g_cb, ai, id, o); o.Close('}'); }
		o.Close('}');
	}
	{
		// getFeatureDefs counts the dummy definition 0 and writes one id fewer
		const int n = g_cb->getFeatureDefs(ai, nullptr, 0);
		std::vector<int> ids(size_t(n > 1 ? n - 1 : 0));
		if (n > 1) g_cb->getFeatureDefs(ai, ids.data(), n - 1);
		o.Key("featureDefsCount"); o.PutI(n);
		o.Key("feature"); o.Open('{');
		for (const int id : ids) { char k[16]; std::snprintf(k, sizeof(k), "%d", id); o.Key(k); o.Open('{'); Export_feature(g_cb, ai, id, o); o.Close('}'); }
		o.Close('}');
	}
	o.Close('}');
	std::fclose(f);
	g_cb->Log_log(ai, "BarsimDefExport: written");
	return 0;
}

}  // namespace

extern "C" {

EXPORT(int) init(int /*skirmishAIId*/, const struct SSkirmishAICallback* callback) {
	g_cb = callback;
	return 0;
}

EXPORT(int) release(int /*skirmishAIId*/) { return 0; }

EXPORT(int) handleEvent(int skirmishAIId, int topic, const void* /*data*/) {
	static bool done = false;
	if (topic == EVENT_INIT && !done) {
		done = true;
		return Export(skirmishAIId) == 0 ? 0 : 0;   // the match goes on either way
	}
	return 0;
}

}  // extern "C"
