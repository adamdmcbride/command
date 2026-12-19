#!/usr/bin/env python3
# Command Engine, Skirmish AI host (GPL v2 or later).
#
# Checks the definition entries the host answers from the exported Lua
# definitions (generated/def_fields.tsv) against Recoil's own answers to the
# same entries (BarsimDefExport, tests/def_export_ai.cpp, run on the oracle):
# for every entry and every definition, the value as float32 / int / bool /
# string must be the same.
#
#   python3 -I sim/ai_host/tools/check_def_fields.py EXPORT.json LUA_DEFS_DIR
#
# Prints one line per entry that differs anywhere (with the first definition
# where it does) and a summary line DEF_FIELDS_CHECK entries=N equal=E differ=D
# missing=M. Exit 0 when nothing differs.
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TSV = os.path.join(os.path.dirname(HERE), "generated", "def_fields.tsv")
FILES = {"unit": "lua_unitdefs.json", "weapon": "lua_weapondefs.json", "feature": "lua_featuredefs.json"}


def load(path):
	return json.loads(open(path, "rb").read().decode("latin-1"))


def f32(v):
	return struct.unpack("f", struct.pack("f", float(v)))[0]


def same(lua, rec):
	if isinstance(rec, str) and rec in ("nan", "inf", "-inf"):
		return isinstance(lua, (int, float)) and str(f32(lua)) == rec.replace("inf", "inf")
	if isinstance(rec, bool) or isinstance(lua, bool):
		return bool(lua) == bool(rec)
	if isinstance(rec, (int, float)):
		if not isinstance(lua, (int, float)):
			return False
		a, b = f32(lua), f32(rec)
		return a == b or (math.isnan(a) and math.isnan(b))
	if rec is None:
		return lua in (None, "")
	return str(lua) == str(rec)


def main():
	export, lua_dir = load(sys.argv[1]), sys.argv[2]
	lua = {t: {d["id"]: d for d in load(os.path.join(lua_dir, f)) if "id" in d} for t, f in FILES.items()}
	rows = [l.split("\t") for l in open(TSV, encoding="utf-8").read().splitlines()[1:]]
	equal = differ = missing = 0
	for entry, table, kind, key, ekey, _expr in rows:
		bad = None
		seen = 0
		for sid, answers in export.get(table, {}).items():
			if entry not in answers:
				continue
			d = lua[table].get(int(sid))
			if d is None:
				continue
			seen += 1
			rec = answers[entry]
			if kind == "resource":
				vals = [0.0 if k == "=0" else d.get(k) for k in (key, ekey)]
				ok = all(same(v, r) for v, r in zip(vals, rec))
				got = vals
			elif kind == "movedef":
				got = (d.get("moveDef") or {}).get(key)
				ok = same(got, rec)
			else:
				got = d.get(key)
				ok = same(got, rec)
			if not ok and bad is None:
				bad = (sid, got, rec)
		if seen == 0:
			missing += 1
			print(f"MISSING {entry}: not in the export")
		elif bad is None:
			equal += 1
		else:
			differ += 1
			print(f"DIFFER {entry} ({key}): first at {table} {bad[0]}: Lua {bad[1]!r}, Recoil {bad[2]!r}")
	print(f"DEF_FIELDS_CHECK entries={len(rows)} equal={equal} differ={differ} missing={missing}")
	return 0 if differ == 0 else 1


if __name__ == "__main__":
	sys.exit(main())
