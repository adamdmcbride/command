#!/usr/bin/env python3
# Command Engine, Skirmish AI host (GPL v2 or later).
#
# Reads Recoil's Skirmish AI interface (ai_interface/ExternalAI/Interface/
# SSkirmishAICallback.h and AISEvents.h, Recoil 2026.06.08) and writes the
# code that carries it between the two processes (see sim/ai_host/README.md):
#
#   generated/host_proxy.inc     the AI host process: one C function per
#                                callback entry that sends the call's
#                                arguments to the match and copies the answer
#                                back; FillCallbackTable() in the header's order
#   generated/link_dispatch.inc  the match side: Dispatch() reads one call,
#                                runs aih_impl::<name> where callbacks_impl.cpp
#                                has AIH_IMPL(<name>), otherwise counts it as a
#                                stub and answers neutrally (0, false, "",
#                                nothing written), and writes the answer
#   generated/events.inc         the 27 event structs: Encode<Event>() for the
#                                match side, DecodeAndDeliver() for the host
#   generated/commands.inc       the 90 command structs of Engine_handleCommand:
#                                EncodeCommand()/ReadCommandAnswer() for the
#                                host, DecodeAndHandleCommand() for the match
#   generated/callbacks.tsv      one row per entry: index, name, group, where
#                                the answer comes from, status, and an estimate
#                                of BARb's use (--barb)
#
#   python3 sim/ai_host/tools/ai_callbacks.py [--barb DIR] [--check] [--out DIR]
#
# The build runs it with --out (the .inc files are not in Git); callbacks.tsv
# is, so a change of the table or of AIH_IMPL shows in review.
#
# --barb DIR: BARb's source (AI/Skirmish/BARb/src/circuit of the oracle's
# Recoil checkout). The estimate is a name match of the C++ wrapper's method
# name (Unit_getPos -> GetPos) in BARb's own code, so it is an upper bound:
# GetName matches every class. The exact list comes from a run's call counts.
# --check: write nothing; exit 1 when a generated file would change.
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
IFACE = os.path.join(ROOT, "ai_interface", "ExternalAI", "Interface")
HEADER = os.path.join(IFACE, "SSkirmishAICallback.h")
EVENTS = os.path.join(IFACE, "AISEvents.h")
COMMANDS = os.path.join(IFACE, "AISCommands.h")
IMPL = os.path.join(ROOT, "link", "callbacks_impl.cpp")
GEN = os.path.join(ROOT, "generated")

ENTRY = re.compile(r"([A-Za-z_][\w\s\*]*?)\s*\(\s*CALLING_CONV\s*\*\s*(\w+)\s*\)\s*\(([^;]*?)\)\s*;", re.S)
# entries whose void* argument has a meaning per call; both sides are written by hand
MANUAL = {"Engine_handleCommand", "Engine_executeCommand", "File_getContent"}


def strip_comments(text):
	text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
	return re.sub(r"//[^\n]*", " ", text)


def split_param(p):
	m = re.match(r"^(.*?)(\w+)$", p.strip(), re.S)
	if m is None:
		raise SystemExit(f"cannot read parameter '{p}'")
	return " ".join(m.group(1).split()).replace(" *", "*"), m.group(2)


def parse(header_text):
	out = []
	body = strip_comments(header_text)
	start = body.index("struct SSkirmishAICallback")
	for m in ENTRY.finditer(body, start):
		ret = " ".join(m.group(1).split())
		params = [split_param(p) for p in m.group(3).split(",") if p.strip()]
		out.append({"name": m.group(2), "ret": ret, "params": params})
	return out


def classify(entry):
	"""Each parameter after skirmishAIId as (kind, ctype, name, extra)."""
	ps = entry["params"][1:]
	names = [n for _t, n in ps]
	kinds = []
	skip = set()
	for t, n in ps:
		if n in skip:
			kinds.append(("size", t, n, None))
			continue
		base = t.replace("const ", "").strip()
		if base in ("int", "float", "bool", "short", "char"):
			kinds.append(("in", base, n, None))
		elif base in ("char*", "char* const") and t.startswith("const"):
			kinds.append(("in_str", t, n, None))
		elif base == "float*" and re.search(r"F3$", n):
			kinds.append(("in_f3", t, n, 3))
		elif re.search(r"[FS](\d)_out$", n):
			k = int(re.search(r"[FS](\d)_out$", n).group(1))
			kinds.append(("out_fixed", base[:-1], n, k))
		elif base.endswith("*") and (n + "_sizeMax") in names:
			skip.add(n + "_sizeMax")
			elem = t[:-1].strip()
			kinds.append(("out_str" if elem == "char" else "out_arr", elem, n, n + "_sizeMax"))
		elif base == "char**" and t.startswith("const"):
			kinds.append(("out_strs_unbounded", "const char*", n, None))
		elif base == "void*":
			kinds.append(("manual", t, n, None))
		else:
			raise SystemExit(f"{entry['name']}: parameter kind of '{t} {n}' unknown")
	return kinds


DEFS_PREFIX = ("UnitDef_", "WeaponDef_", "FeatureDef_", "Mod_", "Resource_")
DEFS_NAMES = {"getUnitDefs", "getUnitDefByName", "getWeaponDefs", "getWeaponDefByName", "getFeatureDefs",
              "getResources", "getResourceByName"}
HOST_PREFIX = ("Engine_Version_", "SkirmishAI_", "DataDirs_", "File_", "Log_")
HOST_NAMES = {"getNumSkirmishAIs", "getMaxSkirmishAIs", "getNumTeams"}
# Map entries that do not change after the match is loaded
MAP_STATIC = {"Map_getChecksum", "Map_getStartPos", "Map_getWidth", "Map_getHeight",
              "Map_getMinHeight", "Map_getMaxHeight", "Map_getName", "Map_getHumanName", "Map_getHash",
              "Map_getMaxResource", "Map_getExtractorRadius", "Map_getMinWind", "Map_getMaxWind",
              "Map_getTidalStrength", "Map_getGravity", "Map_getWaterDamage",
              "Map_isDeformable", "Map_getHardness", "Map_getHardnessModifierMap", "Map_getResourceMapSpotsPositions",
              "Map_getResourceMapSpotsAverageIncome", "Map_getResourceMapSpotsNearest"}


def source_of(name):
	"""defs: definition tables, the same for the whole match (the host may keep
	an answer); host: the host process answers alone (version, options, files,
	log); command: Engine_handleCommand; static: the map as loaded; drawing:
	debug drawing, no effect on play; live: match state as the AI's ally team
	may know it."""
	if name.startswith(DEFS_PREFIX) or name in DEFS_NAMES:
		return "defs"
	if name.startswith(HOST_PREFIX) or name in HOST_NAMES:
		return "host"
	if name in ("Engine_handleCommand", "Engine_executeCommand"):
		return "command"
	if name.startswith("Debug_"):
		return "drawing"
	if name in MAP_STATIC:
		return "static"
	return "live"


def group_of(name):
	return name.split("_", 1)[0] if "_" in name else "(root)"


def wrapper_method(name):
	last = name.rsplit("_", 1)[-1]
	return last[:1].upper() + last[1:]


def barb_hits(barb_dir, entries):
	text = []
	for dirpath, _dirs, files in os.walk(barb_dir):
		for f in sorted(files):
			if f.endswith((".cpp", ".h", ".hpp", ".as")):
				with open(os.path.join(dirpath, f), encoding="utf-8", errors="replace") as fh:
					text.append(strip_comments(fh.read()))
	blob = "\n".join(text)
	cache = {}
	hits = {}
	for e in entries:
		m = wrapper_method(e["name"])
		if m not in cache:
			cache[m] = len(re.findall(r"\b" + re.escape(m) + r"\s*\(", blob))
		hits[e["name"]] = cache[m]
	return hits


DEF_FIELDS = os.path.join(GEN, "def_fields.tsv")
DEF_TABLE = {"unit": 0, "weapon": 1, "feature": 2}


def def_fields():
	"""entry -> (table, kind, lua key, energy key) from generated/def_fields.tsv
	(tools/def_fields.py): definition entries answered from the exported Lua
	definitions without a hand-written function."""
	out = {}
	if os.path.exists(DEF_FIELDS):
		for line in open(DEF_FIELDS, encoding="utf-8").read().splitlines()[1:]:
			f = line.split("\t")
			out[f[0]] = (f[1], f[2], f[3], f[4])
	return out


def implemented_names():
	"""AIH_IMPL(<name>) in every link/*.cpp"""
	names = set()
	link = os.path.dirname(IMPL)
	for f in sorted(os.listdir(link)):
		if not f.endswith(".cpp"):
			continue
		with open(os.path.join(link, f), encoding="utf-8") as fh:
			text = re.sub(r"^\s*#\s*define[^\n]*", "", strip_comments(fh.read()), flags=re.M)
			names |= set(re.findall(r"\bAIH_IMPL\(\s*(\w+)\s*\)", text))
	return names


DEFS = {}
WIRE_SCALAR = {"int": "I32", "float": "F32", "bool": "Bool", "short": "I16", "char": "Char"}


def ret_kind(ret):
	if ret == "void":
		return None
	if ret == "const char*":
		return "Str"
	return WIRE_SCALAR[ret]


def header(what, entries, impl):
	return [
		f"// Generated by sim/ai_host/tools/ai_callbacks.py from Recoil 2026.06.08's {what}.",
		"// Do not edit. Implement an entry in sim/ai_host/link/callbacks_impl.cpp with",
		"// AIH_IMPL(<name>) and run the tool again.",
		f"// {len(entries)} entries, {sum(1 for e in entries if e['name'] in impl)} implemented.",
		"",
	]


def render_proxy(entries, impl):
	L = header("SSkirmishAICallback.h", entries, impl)
	L.append(f"#define AIH_CALLBACK_COUNT {len(entries)}")
	L.append("")
	L.append("namespace aih_proxy {")
	for i, e in enumerate(entries):
		if e["name"] in MANUAL:
			continue
		kinds = classify(e)
		params = ", ".join(f"{t} {n}" for t, n in e["params"])
		L.append(f"static {e['ret']} CALLING_CONV {e['name']}({params}) {{")
		L.append(f"\taih::Writer w = aih::BeginCall({i}, {e['params'][0][1]});")
		for kind, t, n, extra in kinds:
			if kind == "in":
				L.append(f"\tw.{WIRE_SCALAR[t]}({n});")
			elif kind == "in_str":
				L.append(f"\tw.Str({n});")
			elif kind == "in_f3":
				L.append(f"\tw.F32s({n}, 3);")
			elif kind in ("out_arr", "out_str"):
				L.append(f"\tw.Bool({n} != nullptr); w.I32({extra});")
			elif kind == "out_strs_unbounded":
				L.append(f"\tw.Bool({n} != nullptr);")
		rk = ret_kind(e["ret"])
		reads = rk is not None or any(k in ("out_fixed", "out_arr", "out_str", "out_strs_unbounded") for k, *_x in kinds)
		L.append(f"\taih::Reader r = aih::Call({i}, w);" if reads else f"\taih::Call({i}, w);")
		if rk == "Str":
			L.append("\tbool isNull = false;")
			L.append("\tconst std::string s = r.Str(&isNull);")
			L.append("\tconst char* ret = isNull ? nullptr : aih::Intern(s);")
		elif rk is not None:
			L.append(f"\tconst {e['ret']} ret = r.{rk}();")
		for kind, t, n, extra in kinds:
			if kind == "out_fixed":
				L.append(f"\tr.Into({n}, {extra});")
			elif kind == "out_arr":
				if t == "const char*":
					L.append(f"\tr.InternInto({n}, {extra});")
				else:
					L.append(f"\tr.Into({n}, {extra});")
			elif kind == "out_str":
				L.append(f"\tr.StrInto({n}, {extra});")
			elif kind == "out_strs_unbounded":
				L.append(f"\tr.InternInto({n}, -1);")
		if rk is not None:
			L.append("\treturn ret;")
		L.append("}")
	L.append("}  // namespace aih_proxy")
	L.append("")
	L.append("static const char* const kCallbackNames[AIH_CALLBACK_COUNT] = {")
	L.extend(f"\t\"{e['name']}\"," for e in entries)
	L.append("};")
	L.append("")
	L.append("// 1: the answer is the same for the whole match (the host may keep it)")
	L.append("static const unsigned char kCallbackKeep[AIH_CALLBACK_COUNT] = {")
	L.extend(f"\t{1 if source_of(e['name']) in ('defs', 'static') else 0},  // {e['name']}" for e in entries)
	L.append("};")
	L.append("")
	for i, e in enumerate(entries):
		if e["name"] in MANUAL:
			L.append(f"#define AIH_INDEX_{e['name']} {i}")
	L.append("")
	L.append("static void FillCallbackTable(SSkirmishAICallback& cb) {")
	for e in entries:
		ns = "aih_manual" if e["name"] in MANUAL else "aih_proxy"
		L.append(f"\tcb.{e['name']} = &{ns}::{e['name']};")
	L.append("}")
	return "\n".join(L) + "\n"


def zero_of(t):
	return {"int": "0", "float": "0.0f", "bool": "false", "short": "0", "char": "'\\0'"}[t]


def render_dispatch(entries, impl):
	L = header("SSkirmishAICallback.h", entries, impl)
	L.append(f"#define AIH_CALLBACK_COUNT {len(entries)}")
	L.append("")
	L.append("namespace aih_impl {")
	for e in entries:
		if e["name"] in impl:
			params = ", ".join(f"{t} {n}" for t, n in e["params"])
			L.append(f"{e['ret']} {e['name']}({params});")
	L.append("}  // namespace aih_impl")
	L.append("")
	L.append("namespace aih_defs {")
	L.append("extern const char* const kZero;   // a resource component Recoil fixes at 0")
	L.append("// the exported Lua definition's value (table 0 unit, 1 weapon, 2 feature; sub: a nested table)")
	L.append("const barsim::Json& Value(int table, int defId, const char* key, const char* sub);")
	L.append("// Recoil's answer from the oracle's definition export (tests/def_export_ai.cpp), or null")
	L.append("const barsim::Json* Exported(int table, int defId, const char* entry);")
	L.append("const barsim::Json& At(const barsim::Json& array, int index);   // null past the end")
	L.append("float AsF32(const barsim::Json& v);")
	L.append("int AsI32(const barsim::Json& v);")
	L.append("bool AsBool(const barsim::Json& v);")
	L.append("short AsI16(const barsim::Json& v);")
	L.append("const char* AsStr(const barsim::Json& v);")
	L.append("}  // namespace aih_defs")
	L.append("")
	L.append("namespace aih_names {")
	L.append("static const char* const kNames[AIH_CALLBACK_COUNT] = {")
	L.extend(f"\t\"{e['name']}\"," for e in entries)
	L.append("};")
	L.append("}  // namespace aih_names")
	for i, e in enumerate(entries):
		if e["name"] in MANUAL:
			L.append(f"#define AIH_INDEX_{e['name']} {i}")
	L.append("")
	L.append("// One call: read its arguments, answer it. False: the call is not one this")
	L.append("// table knows or its arguments do not read (the host is then stopped).")
	L.append("static bool Dispatch(int index, int skirmishAIId, aih::Reader& r, aih::Writer& w, aih::StubCounter& stubs) {")
	L.append("\tswitch (index) {")
	for i, e in enumerate(entries):
		if e["name"] in MANUAL:
			continue
		kinds = classify(e)
		L.append(f"\tcase {i}: {{  // {e['name']}")
		args = ["skirmishAIId"]
		outs = []
		for kind, t, n, extra in kinds:
			if kind == "in":
				L.append(f"\t\tconst {t} {n} = r.{WIRE_SCALAR[t]}();")
				args.append(n)
			elif kind == "in_str":
				L.append(f"\t\tconst std::string {n}_s = r.Str();")
				args.append(f"{n}_s.c_str()")
			elif kind == "in_f3":
				L.append(f"\t\tfloat {n}[3]; r.F32sInto({n}, 3);")
				args.append(n)
			elif kind == "size":
				args.append(n)
			elif kind == "out_fixed":
				L.append(f"\t\taih::OutBuffer<{t}> {n}_b({extra});")
				args.append(f"{n}_b.Data()")
				outs.append((kind, n))
			elif kind in ("out_arr", "out_str"):
				L.append(f"\t\tconst bool {n}_has = r.Bool(); const int {extra} = r.I32();")
				L.append(f"\t\taih::OutBuffer<{t}> {n}_b({n}_has ? {extra} : 0);")
				args.append(f"({n}_has ? {n}_b.Data() : nullptr)")
				outs.append((kind, n))
			elif kind == "out_strs_unbounded":
				L.append(f"\t\tconst bool {n}_has = r.Bool();")
				L.append(f"\t\taih::OutBuffer<const char*> {n}_b(0);")
				args.append(f"({n}_has ? {n}_b.Data() : nullptr)")
				outs.append((kind, n))
		L.append("\t\tif (!r.Ok()) return false;")
		unbounded = [n for k, n in outs if k == "out_strs_unbounded"]
		rk = ret_kind(e["ret"])
		shape = export_shape(e)
		if shape in ("scalar", "resource", "mount", "f3", "mount_f3"):
			# Recoil's own answer, when the oracle's definition export is there
			table = DEF_TABLE[DEF_GROUPS[e["name"].split("_", 1)[0]]]
			L.append(f"\t\tif (const barsim::Json* x = aih_defs::Exported({table}, {args[1]}, \"{e['name']}\")) {{")
			if shape == "scalar":
				L.append(f"\t\t\tw.{rk}(aih_defs::As{rk}(*x));")
			elif shape in ("resource", "mount"):
				L.append(f"\t\t\tw.{rk}(aih_defs::As{rk}(aih_defs::At(*x, {args[2]})));")
			elif shape in ("f3", "mount_f3"):
				n = outs[0][1]
				src = "*x" if shape == "f3" else f"aih_defs::At(*x, {args[2]})"
				L.append(f"\t\t\tconst barsim::Json& a = {src};")
				L.append(f"\t\t\tfor (int k = 0; k < 3; ++k) {n}_b.Data()[k] = aih_defs::AsF32(aih_defs::At(a, k));")
				L.append(f"\t\t\t{n}_b.Send(w);")
			L.append("\t\t\treturn true;")
			L.append("\t\t}")
		df = DEFS.get(e["name"]) if e["name"] not in impl else None
		if df is not None:
			table, kind, key, ekey = df
			def lit(k):
				return "aih_defs::kZero" if k == "=0" else f"\"{k}\""
			if kind == "resource":
				keyexpr = f"(resourceId == 0 ? {lit(key)} : resourceId == 1 ? {lit(ekey)} : aih_defs::kZero)"
			else:
				keyexpr = lit(key)
			sub = "\"moveDef\"" if kind == "movedef" else "nullptr"
			L.append(f"\t\tconst barsim::Json& v = aih_defs::Value({DEF_TABLE[table]}, {args[1]}, {keyexpr}, {sub});")
			L.append(f"\t\tif (v.IsNull()) stubs.Count({i}, skirmishAIId);")
			L.append(f"\t\tw.{rk}(aih_defs::As{rk}(v));")
			L.append("\t\treturn true;")
			L.append("\t}")
			continue
		if e["name"] in impl:
			if unbounded:
				# Recoil's custom params: a first call without arrays tells the size
				nulls = ["nullptr" if any(a.startswith(f"({u}_has") for u in unbounded) else a for a in args]
				L.append(f"\t\tconst int count = aih_impl::{e['name']}({', '.join(nulls)});")
				for u in unbounded:
					L.append(f"\t\t{u}_b.Resize({u}_has ? count : 0);")
			call = f"aih_impl::{e['name']}({', '.join(args)})"
			if rk is None:
				L.append(f"\t\t{call};")
			elif rk == "Str":
				L.append(f"\t\tconst char* ret = {call};")
			else:
				L.append(f"\t\tconst {e['ret']} ret = {call};")
		else:
			L.append(f"\t\tstubs.Count({i}, skirmishAIId);")
			if rk == "Str":
				L.append("\t\tconst char* ret = \"\";")
			elif rk is not None:
				L.append(f"\t\tconst {e['ret']} ret = {zero_of(e['ret'])};")
			unused = [a for a in args[1:] if a.isidentifier()] + [f"{n}_has" for k, n in outs if k == "out_strs_unbounded"]
			if unused:
				L.append("\t\t" + " ".join(f"(void){a};" for a in unused))
		if rk == "Str":
			L.append("\t\tw.Str(ret);")
		elif rk is not None:
			L.append(f"\t\tw.{rk}(ret);")
		for _k, n in outs:
			L.append(f"\t\t{n}_b.Send(w);")
		L.append("\t\treturn true;")
		L.append("\t}")
	L.append("\tdefault:")
	L.append("\t\treturn false;")
	L.append("\t}")
	L.append("}")
	return "\n".join(L) + "\n"


def parse_events(text):
	body = strip_comments(text)
	topics = {}
	for m in re.finditer(r"\bEVENT_(\w+)\s*=\s*(\d+)", body):
		topics[m.group(1)] = int(m.group(2))
	structs = {}
	for m in re.finditer(r"struct S(\w+)Event\s*\{(.*?)\};", body, re.S):
		structs[m.group(1).lower()] = (m.group(1), [split_param(f) for f in m.group(2).split(";") if f.strip()])
	out = []
	for topic, num in sorted(topics.items(), key=lambda kv: kv[1]):
		if topic == "NULL":
			continue
		key = topic.replace("_", "").lower()
		if key not in structs:
			raise SystemExit(f"no struct for EVENT_{topic}")
		name, fields = structs[key]
		out.append({"topic": topic, "num": num, "name": name, "struct": f"S{name}Event", "fields": fields})
	return out


def render_events(events):
	L = [
		"// Generated by sim/ai_host/tools/ai_callbacks.py from Recoil 2026.06.08's AISEvents.h. Do not edit.",
		f"// {len(events)} events.",
		"",
		"#if defined(AIH_LINK_SIDE)",
	]
	for ev in events:
		if ev["topic"] == "INIT":
			continue
		params = []
		puts = []
		for t, n in ev["fields"]:
			if n.endswith("_size"):
				continue
			if t == "int*":
				params.append(f"const std::vector<int>& {n}")
				puts.append(f"\tw.I32(int({n}.size())); for (const int v : {n}) w.I32(v);")
			elif t == "float*":
				params.append(f"const float* {n}")
				puts.append(f"\tw.F32s({n}, 3);")
			elif t == "const char*":
				params.append(f"const std::string& {n}")
				puts.append(f"\tw.Str({n}.c_str());")
			else:
				params.append(f"{t} {n}")
				puts.append(f"\tw.{WIRE_SCALAR[t]}({n});")
		L.append(f"inline void Encode{ev['name']}(aih::Writer& w{''.join(', ' + p for p in params)}) {{")
		L.append(f"\tw.I32({ev['num']});  // EVENT_{ev['topic']}")
		L.extend(puts)
		L.append("}")
	L.append("#endif  // AIH_LINK_SIDE")
	L.append("")
	L.append("#if defined(AIH_HOST_SIDE)")
	L.append("// Reads one event (its topic first) and hands it to the AI. False: unreadable.")
	L.append("// EVENT_INIT carries only savedGame; the host fills in the id and its table.")
	L.append("static bool DecodeAndDeliver(aih::Reader& r, int skirmishAIId, const SSkirmishAICallback* callback,")
	L.append("                             int (CALLING_CONV *handleEvent)(int, int, const void*), int& result) {")
	L.append("\tconst int topic = r.I32();")
	L.append("\tswitch (topic) {")
	for ev in events:
		L.append(f"\tcase {ev['num']}: {{  // EVENT_{ev['topic']}")
		L.append(f"\t\tstruct {ev['struct']} e;")
		if ev["topic"] == "INIT":
			L.append("\t\te.skirmishAIId = skirmishAIId; e.callback = callback; e.savedGame = r.Bool();")
		else:
			for t, n in ev["fields"]:
				if n.endswith("_size"):
					continue
				if t == "int*":
					L.append(f"\t\tstd::vector<int> {n}_v(size_t(std::max(0, std::min(r.I32(), 1 << 20))));")
					L.append(f"\t\tfor (int& v : {n}_v) v = r.I32();")
					L.append(f"\t\te.{n} = {n}_v.data(); e.{n}_size = int({n}_v.size());")
				elif t == "float*":
					L.append(f"\t\tfloat {n}_v[3]; r.F32sInto({n}_v, 3); e.{n} = {n}_v;")
				elif t == "const char*":
					L.append(f"\t\tconst std::string {n}_v = r.Str(); e.{n} = {n}_v.c_str();")
				else:
					L.append(f"\t\te.{n} = r.{WIRE_SCALAR[t]}();")
		L.append("\t\tif (!r.Ok()) return false;")
		L.append("\t\tresult = handleEvent(skirmishAIId, topic, &e);")
		L.append("\t\treturn true;")
		L.append("\t}")
	L.append("\tdefault:")
	L.append("\t\treturn false;")
	L.append("\t}")
	L.append("}")
	L.append("#endif  // AIH_HOST_SIDE")
	return "\n".join(L) + "\n"


def parse_commands(text):
	"""The command structs, each with the topic its closing line names
	(`}; //$ COMMAND_UNIT_MOVE Unit_moveTo`). Commented-out structs are skipped."""
	text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
	lines = []
	for line in text.splitlines():
		if line.strip().startswith("//"):
			continue
		tag = re.search(r"//\$\s*(COMMAND_\w+)", line)
		line = re.sub(r"//.*$", "", line)
		if tag:
			line += f" @@{tag.group(1)}@@"
		lines.append(line)
	body = "\n".join(lines)
	topics = {m.group(1): int(m.group(2)) for m in re.finditer(r"\b(COMMAND_\w+)\s*=\s*(\d+)", body)}
	out = []
	for m in re.finditer(r"struct (S\w+Command)\s*\{(.*?)\}\s*;\s*@@(COMMAND_\w+)@@", body, re.S):
		fields = [split_param(f) for f in m.group(2).split(";") if f.strip()]
		out.append({"struct": m.group(1), "topic": m.group(3), "num": topics[m.group(3)], "fields": fields})
	return out


def command_field_kind(t, n, names):
	if n.endswith("_size") and n[:-5] in names:
		return "size"
	if n == "ret_outData":
		return "ret_outdata"
	if n == "inData" and "inSize" in names:
		return "lua_in"      # inSize bytes, or up to the terminator when inSize < 0
	if n == "inSize" and "inData" in names:
		return "lua_size"
	if n == "texData":
		return "skip"        # debug drawing; not sent
	if n.startswith("ret_"):
		if t == "float*" and n.endswith("F3_out"):
			return "ret_f3"
		return "ret"
	if t in ("float*", "const float*") and n.endswith("F3"):
		return "f3"
	if t == "short*" and n.endswith("S3"):
		return "s3"
	if t in ("int*", "float*", "const int*") and (n + "_size") in names:
		return "array"
	if t == "const char*":
		return "str"
	if t in ("int", "float", "bool", "short"):
		return "scalar"
	raise SystemExit(f"command field '{t} {n}' unknown")


def render_commands(cmds):
	L = [
		"// Generated by sim/ai_host/tools/ai_callbacks.py from Recoil 2026.06.08's AISCommands.h. Do not edit.",
		f"// {len(cmds)} commands. In: every field but ret_*; back: the return value, then the ret_* fields.",
		"",
		"#if defined(AIH_HOST_SIDE)",
		"static bool EncodeCommand(int topic, const void* data, aih::Writer& w) {",
		"\tswitch (topic) {",
	]
	for c in cmds:
		names = [n for _t, n in c["fields"]]
		L.append(f"\tcase {c['num']}: {{  // {c['topic']}")
		if not any(command_field_kind(t, n, names) not in ("ret", "ret_f3", "ret_outdata", "skip", "size", "lua_size") for t, n in c["fields"]):
			L.append("\t\t(void)data;")
			L.append("\t\treturn true;")
			L.append("\t}")
			continue
		L.append(f"\t\tconst struct {c['struct']}* c = static_cast<const struct {c['struct']}*>(data);")
		for t, n in c["fields"]:
			k = command_field_kind(t, n, names)
			if k == "scalar":
				L.append(f"\t\tw.{WIRE_SCALAR[t]}(c->{n});")
			elif k == "lua_in":
				L.append(f"\t\tif (c->{n} == nullptr) w.Str(static_cast<const char*>(nullptr));")
				L.append(f"\t\telse w.Str(std::string(c->{n}, c->inSize < 0 ? std::strlen(c->{n}) : size_t(c->inSize)));")
			elif k == "str":
				L.append(f"\t\tw.Str(c->{n});")
			elif k == "f3":
				L.append(f"\t\tw.F32s(c->{n}, 3);")
			elif k == "s3":
				L.append(f"\t\tfor (int i = 0; i < 3; ++i) w.I16(c->{n} != nullptr ? c->{n}[i] : 0);")
			elif k == "array":
				el = "F32" if "float" in t else "I32"
				L.append(f"\t\t{{ const int n = (c->{n} != nullptr) ? std::max(0, std::min(c->{n}_size, 1 << 20)) : 0; w.I32(n);")
				L.append(f"\t\t  for (int i = 0; i < n; ++i) w.{el}(c->{n}[i]); }}")
		L.append("\t\treturn true;")
		L.append("\t}")
	L += ["\tdefault:", "\t\treturn false;", "\t}", "}", ""]
	L.append("static void ReadCommandAnswer(int topic, void* data, aih::Reader& r) {")
	L.append("\tswitch (topic) {")
	for c in cmds:
		rets = [(t, n) for t, n in c["fields"] if n.startswith("ret_")]
		if not rets:
			continue
		L.append(f"\tcase {c['num']}: {{  // {c['topic']}")
		L.append(f"\t\tstruct {c['struct']}* c = static_cast<struct {c['struct']}*>(data);")
		for t, n in rets:
			k = command_field_kind(t, n, [x for _t, x in c["fields"]])
			if k == "ret_outdata":
				L.append(f"\t\tr.StrInto(c->{n}, MAX_RESPONSE_SIZE);")
			elif k == "ret_f3":
				L.append(f"\t\t{{ float v[3]; r.F32sInto(v, 3); if (c->{n} != nullptr) for (int i = 0; i < 3; ++i) c->{n}[i] = v[i]; }}")
			else:
				L.append(f"\t\tc->{n} = r.{WIRE_SCALAR[t]}();")
		L.append("\t\tbreak;")
		L.append("\t}")
	L += ["\tdefault:", "\t\tbreak;", "\t}", "}", "#endif  // AIH_HOST_SIDE", ""]
	L.append("#if defined(AIH_LINK_SIDE)")
	L.append("// Reads one command into its Recoil struct, lets `handle` do it, writes the")
	L.append("// answer. False: the topic is unknown or the fields do not read.")
	L.append("template <typename Handle>")
	L.append("static bool DecodeAndHandleCommand(int topic, aih::Reader& r, aih::Writer& w, Handle&& handle) {")
	L.append("\tswitch (topic) {")
	for c in cmds:
		names = [n for _t, n in c["fields"]]
		L.append(f"\tcase {c['num']}: {{  // {c['topic']}")
		L.append(f"\t\tstruct {c['struct']} c;")
		L.append("\t\tstd::memset(&c, 0, sizeof(c));")
		for t, n in c["fields"]:
			k = command_field_kind(t, n, names)
			if k == "scalar":
				L.append(f"\t\tc.{n} = r.{WIRE_SCALAR[t]}();")
			elif k == "lua_in":
				L.append(f"\t\tbool {n}_null = false; const std::string {n}_s = r.Str(&{n}_null);")
				L.append(f"\t\tc.{n} = {n}_null ? nullptr : {n}_s.c_str(); c.inSize = {n}_null ? 0 : int({n}_s.size());")
			elif k == "str":
				L.append(f"\t\tbool {n}_null = false; const std::string {n}_s = r.Str(&{n}_null); c.{n} = {n}_null ? nullptr : {n}_s.c_str();")
			elif k == "f3":
				L.append(f"\t\tfloat {n}_v[3]; r.F32sInto({n}_v, 3); c.{n} = {n}_v;")
			elif k == "s3":
				L.append(f"\t\tshort {n}_v[3]; for (short& v : {n}_v) v = r.I16(); c.{n} = {n}_v;")
			elif k == "array":
				el, rd = ("float", "F32") if "float" in t else ("int", "I32")
				L.append(f"\t\tstd::vector<{el}> {n}_v(size_t(std::max(0, std::min(r.I32(), 1 << 20))));")
				L.append(f"\t\tfor ({el}& v : {n}_v) v = r.{rd}();")
				L.append(f"\t\tc.{n} = {n}_v.data(); c.{n}_size = int({n}_v.size());")
			elif k == "ret_outdata":
				L.append(f"\t\tstd::vector<char> {n}_v(MAX_RESPONSE_SIZE, '\\0'); c.{n} = {n}_v.data();")
			elif k == "ret_f3":
				L.append(f"\t\tfloat {n}_v[3] = {{0.0f, 0.0f, 0.0f}}; c.{n} = {n}_v;")
		L.append("\t\tif (!r.Ok()) return false;")
		L.append(f"\t\tw.I32(handle(topic, static_cast<void*>(&c)));")
		for t, n in c["fields"]:
			k = command_field_kind(t, n, names)
			if k == "ret_outdata":
				L.append(f"\t\t{n}_v.back() = '\\0'; w.Str({n}_v.data());")
			elif k == "ret_f3":
				L.append(f"\t\tw.F32s({n}_v, 3);")
			elif k == "ret":
				L.append(f"\t\tw.{WIRE_SCALAR[t]}(c.{n});")
		L.append("\t\treturn true;")
		L.append("\t}")
	L += ["\tdefault:", "\t\treturn false;", "\t}", "}", "#endif  // AIH_LINK_SIDE"]
	return "\n".join(L) + "\n"


DEF_GROUPS = {"UnitDef": "unit", "WeaponDef": "weapon", "FeatureDef": "feature"}
# entries an export must not call for every definition: Recoil dereferences
# the unit's move definition without a check (only when isMoveDataAvailable)
# or needs an argument there is no one value of
# Recoil 2026.06.08 leaves two entries of the table unset (null): Game_getMode and
# WeaponDef_isSoundTrigger; an AI that calls them takes the engine down
EXPORT_SKIP = {"UnitDef_MoveData_getDepthMod", "WeaponDef_isSoundTrigger"}


def export_shape(e):
	"""How the definition export (tests/def_export_ai.cpp) asks an entry for one
	definition, or None: scalar, resource, mount, f3, mount_f3, ids, yard, params."""
	group = e["name"].split("_", 1)[0]
	if group not in DEF_GROUPS or e["name"] in EXPORT_SKIP:
		return None
	sig = tuple(k for k, *_x in classify(e))
	if sig == ("in",):
		return "scalar"
	names = [n for _t, n in e["params"][1:]]
	if sig == ("in", "in") and names[1] == "resourceId":
		return "resource"
	if sig == ("in", "in") and names[1] == "weaponMountId":
		return "mount"
	if sig == ("in", "out_fixed"):
		return "f3"
	if sig == ("in", "in", "out_fixed") and names[1] == "weaponMountId":
		return "mount_f3"
	if sig == ("in", "out_arr", "size"):
		return "ids"
	if sig == ("in", "in", "out_arr", "size") and names[1] == "facing":
		return "yard"
	if sig == ("in", "out_strs_unbounded", "out_strs_unbounded"):
		return "params"
	return None


def render_export(entries):
	"""The export AI's body: for every definition, every entry export_shape
	knows, as JSON (one object per definition, keyed by entry name)."""
	put = {"float": "PutF", "int": "PutI", "bool": "PutB", "short": "PutI", "const char*": "PutS", "char": "PutI"}
	L = ["// Generated by sim/ai_host/tools/ai_callbacks.py from Recoil 2026.06.08's SSkirmishAICallback.h. Do not edit.", ""]
	for group, table in DEF_GROUPS.items():
		L.append(f"static void Export_{table}(const SSkirmishAICallback* cb, int ai, int id, Out& o) {{")
		if group == "UnitDef":
			L.append("\tconst bool move = cb->UnitDef_isMoveDataAvailable(ai, id);")
			L.append("\tconst int mounts = cb->UnitDef_getWeaponMounts(ai, id);")
		for e in entries:
			if not e["name"].startswith(group + "_"):
				continue
			shape = export_shape(e)
			if shape is None:
				continue
			n = e["name"]
			guard = "if (move) " if "_MoveData_" in n else ""
			ret = e["ret"]
			if shape == "scalar":
				L.append(f"\t{guard}{{ o.Key(\"{n}\"); o.{put[ret]}(cb->{n}(ai, id)); }}")
			elif shape == "resource":
				L.append(f"\t{guard}{{ o.Key(\"{n}\"); o.Open('['); for (int r = 0; r < 2; ++r) {{ o.Sep(); o.{put[ret]}(cb->{n}(ai, id, r)); }} o.Close(']'); }}")
			elif shape == "mount":
				L.append(f"\t{guard}{{ o.Key(\"{n}\"); o.Open('['); for (int m = 0; m < mounts; ++m) {{ o.Sep(); o.{put[ret]}(cb->{n}(ai, id, m)); }} o.Close(']'); }}")
			elif shape == "f3":
				L.append(f"\t{guard}{{ float v[3] = {{0, 0, 0}}; cb->{n}(ai, id, v); o.Key(\"{n}\"); o.PutF3(v); }}")
			elif shape == "mount_f3":
				L.append(f"\t{guard}{{ o.Key(\"{n}\"); o.Open('['); for (int m = 0; m < mounts; ++m) {{ float v[3] = {{0, 0, 0}}; cb->{n}(ai, id, m, v); o.Sep(); o.PutF3(v); }} o.Close(']'); }}")
			elif shape == "ids":
				el = classify(e)[1][1]
				L.append(f"\t{guard}{{ const int k = cb->{n}(ai, id, nullptr, 0); std::vector<{el}> v(size_t(k > 0 ? k : 0)); if (k > 0) cb->{n}(ai, id, v.data(), k);")
				L.append(f"\t  o.Key(\"{n}\"); o.Open('['); for (const auto x : v) {{ o.Sep(); o.PutF(float(x)); }} o.Close(']'); }}")
			elif shape == "yard":
				L.append(f"\t{guard}{{ o.Key(\"{n}\"); o.Open('['); for (int f = 0; f < 4; ++f) {{ const int k = cb->{n}(ai, id, f, nullptr, 0); std::vector<short> v(size_t(k > 0 ? k : 0)); if (k > 0) cb->{n}(ai, id, f, v.data(), k);")
				L.append("\t  o.Sep(); o.Open('['); for (const short x : v) { o.Sep(); o.PutI(x); } o.Close(']'); } o.Close(']'); }")
			elif shape == "params":
				L.append(f"\t{guard}{{ const int k = cb->{n}(ai, id, nullptr, nullptr); std::vector<const char*> ks(size_t(k > 0 ? k : 0)), vs(ks.size()); if (k > 0) cb->{n}(ai, id, ks.data(), vs.data());")
				L.append("\t  o.Key(\"" + n + "\"); o.Open('['); for (size_t i = 0; i < ks.size(); ++i) { o.Sep(); o.Open('['); o.Sep(); o.PutS(ks[i]); o.Sep(); o.PutS(vs[i]); o.Close(']'); } o.Close(']'); }")
		L.append("}")
		L.append("")
	return "\n".join(L) + "\n"


def render_tsv(entries, impl, hits):
	rows = ["index\tname\tgroup\tsource\tstatus\tbarb_static_hits"]
	for i, e in enumerate(entries):
		h = "" if hits is None else str(hits[e["name"]])
		status = "implemented" if e["name"] in impl else ("manual" if e["name"] in MANUAL else ("deffield" if e["name"] in DEFS else "stub"))
		rows.append(f"{i}\t{e['name']}\t{group_of(e['name'])}\t{source_of(e['name'])}\t{status}\t{h}")
	return "\n".join(rows) + "\n"


def write(path, text, check):
	old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
	if old == text:
		return False
	if not check:
		os.makedirs(os.path.dirname(path), exist_ok=True)
		with open(path, "w", encoding="utf-8") as fh:
			fh.write(text)
	return True


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--barb")
	ap.add_argument("--check", action="store_true")
	ap.add_argument("--out", help="where the .inc files go (the build folder); default generated/")
	args = ap.parse_args()
	inc_dir = args.out or GEN
	with open(HEADER, encoding="utf-8") as fh:
		entries = parse(fh.read())
	# The header names 596 entries; 6 of them are commented out (File_locateForReading,
	# File_locateForWriting, Unit_getResourceInfos, WeaponDef_getDamages,
	# WeaponDef_Damage_getType, WeaponDef_getTdfId), so the struct has 590.
	if len(entries) != 590:
		raise SystemExit(f"expected 590 entries in Recoil 2026.06.08's table, read {len(entries)}")
	for e in entries:
		classify(e)
	with open(EVENTS, encoding="utf-8") as fh:
		events = parse_events(fh.read())
	if len(events) != 27:
		raise SystemExit(f"expected 27 events (28 topics with EVENT_NULL), read {len(events)}")
	with open(COMMANDS, encoding="utf-8") as fh:
		cmds = parse_commands(fh.read())
	if len(cmds) != 90:
		raise SystemExit(f"expected 90 command structs, read {len(cmds)}")
	global DEFS
	DEFS = def_fields()
	impl = implemented_names()
	unknown = impl - {e["name"] for e in entries}
	if unknown:
		raise SystemExit(f"AIH_IMPL of names not in the table: {sorted(unknown)}")
	if impl & MANUAL:
		raise SystemExit(f"written by hand, not with AIH_IMPL: {sorted(impl & MANUAL)}")
	tsv = os.path.join(GEN, "callbacks.tsv")
	hits = barb_hits(args.barb, entries) if args.barb else None
	if hits is None and os.path.exists(tsv):
		# keep the estimate a run with --barb wrote
		old = {}
		for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
			f = line.split("\t")
			old[f[1]] = f[5] if len(f) > 5 else ""
		hits = old if any(v != "" for v in old.values()) else None
	changed = write(os.path.join(inc_dir, "host_proxy.inc"), render_proxy(entries, impl), args.check)
	changed |= write(os.path.join(inc_dir, "link_dispatch.inc"), render_dispatch(entries, impl), args.check)
	changed |= write(os.path.join(inc_dir, "events.inc"), render_events(events), args.check)
	changed |= write(os.path.join(inc_dir, "commands.inc"), render_commands(cmds), args.check)
	changed |= write(os.path.join(inc_dir, "def_export.inc"), render_export(entries), args.check)
	changed |= write(tsv, render_tsv(entries, impl, hits), args.check)
	by_source = {}
	for e in entries:
		by_source[source_of(e["name"])] = by_source.get(source_of(e["name"]), 0) + 1
	print(f"{len(entries)} entries, {len(impl)} implemented, {len(set(DEFS) - impl)} from the definitions, {len(MANUAL)} by hand; {len(events)} events, {len(cmds)} commands; by source: " +
	      ", ".join(f"{k} {v}" for k, v in sorted(by_source.items())))
	if hits is not None:
		used = sum(1 for v in hits.values() if str(v) not in ("", "0"))
		print(f"BARb name matches: {used} entries (upper bound)")
	if args.check and changed:
		print("generated files are out of date", file=sys.stderr)
		return 1
	return 0


if __name__ == "__main__":
	sys.exit(main())
