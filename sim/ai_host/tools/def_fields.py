#!/usr/bin/env python3
# Command Engine, Skirmish AI host (GPL v2 or later).
#
# Which definition entries of the AI interface the exported Lua definitions
# answer, read from Recoil 2026.06.08's own source:
#
#   skirmishAiCallback_UnitDef_getBuildTime  returns  getUnitDefById(...)->buildTime
#   LuaUnitDefs.cpp                          has      ADD_FLOAT("buildTime", ud.buildTime)
#
# so UnitDef_getBuildTime is the "buildTime" of the unit's entry in
# lua_unitdefs.json (which the oracle exported from that very Lua table; the
# Lua table holds the member's own value, no scale). A resource-indexed entry
# (UnitDef_getCost(resourceId): ud->cost[resourceId]) maps to the two keys
# of cost.metal and cost.energy ("=0": a component Recoil fixes at 0). What does not match this way stays out and
# is listed with the reason, to be written by hand.
#
#   python3 sim/ai_host/tools/def_fields.py RECOIL_CHECKOUT
#
# Writes sim/ai_host/generated/def_fields.tsv (in Git; ai_callbacks.py reads it):
#   entry  table(unit|weapon|feature)  kind(field|resource|movedef)  lua_key  lua_key_energy  recoil_expression
# and def_fields_unmapped.tsv: entry, the expression, why.
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GEN = os.path.join(os.path.dirname(HERE), "generated")

# resource-pack components Recoil's UnitDef constructor fixes at 0.0f (UnitDef.cpp:
# windGenerator and tidalGenerator are {0, energy}, makesResources {metal, 0})
ZERO_COMPONENT = {"windGenerator.metal", "tidalGenerator.metal", "makesResources.energy"}

TABLES = {"UnitDef": ("unit", "LuaUnitDefs.cpp", "ud"), "WeaponDef": ("weapon", "LuaWeaponDefs.cpp", "wd"),
          "FeatureDef": ("feature", "LuaFeatureDefs.cpp", "fd")}


def strip_comments(text):
	text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
	return re.sub(r"//[^\n]*", " ", text)


def lua_members(path, var):
	"""member expression -> first Lua key that exposes it"""
	out = {}
	for m in re.finditer(r"ADD_(?:FLOAT|INT|BOOL|STRING)\(\s*\"(\w+)\"\s*,\s*([^;]*?)\)\s*;", strip_comments(open(path, encoding="utf-8").read())):
		key, expr = m.group(1), " ".join(m.group(2).split())
		expr = re.sub(r"^" + var + r"\.", "", expr)
		out.setdefault(expr, key)
	return out


def main():
	recoil = sys.argv[1]
	impl = strip_comments(open(os.path.join(recoil, "rts/ExternalAI/SSkirmishAICallbackImpl.cpp"), encoding="utf-8").read())
	rows, unmapped = [], []
	# LuaUnitDefs.cpp MoveDefTable: HSTR_PUSH_*(L, "key", md->member)
	lud = strip_comments(open(os.path.join(recoil, "rts/Lua/LuaUnitDefs.cpp"), encoding="utf-8").read())
	movedef = {}
	for m in re.finditer(r"HSTR_PUSH_\w+\(L,\s*\"(\w+)\"\s*,\s*md->([\w.]+)\)", lud):
		movedef.setdefault(m.group(2), m.group(1))
	for prefix, (table, lua_file, var) in TABLES.items():
		members = lua_members(os.path.join(recoil, "rts/Lua", lua_file), var)
		for m in re.finditer(r"EXPORT\(([^)]*)\)\s*skirmishAiCallback_(" + prefix + r"_\w+)\s*\(([^)]*)\)\s*\{(.*?)\n\}", impl, re.S):
			ret, name, params, body = m.group(1).strip(), m.group(2), m.group(3), " ".join(m.group(4).split())
			nparams = len([p for p in params.split(",") if p.strip()])
			mv = re.fullmatch(r"return getUnitDefMoveDefById\(skirmishAIId, \w+\)->([\w.]+)(\.c_str\(\))?;", body)
			if mv and nparams == 2:
				if mv.group(1) in movedef:
					rows.append((name, table, "movedef", movedef[mv.group(1)], "", "moveDef->" + mv.group(1)))
				else:
					unmapped.append((name, mv.group(1), "the Lua moveDef table has no key for it"))
				continue
			simple = re.fullmatch(r"return get\w+DefById\(skirmishAIId, \w+\)->([\w.]+)(\.c_str\(\))?;", body)
			if simple and nparams == 2:
				member = simple.group(1)
				if member in members:
					rows.append((name, table, "field", members[member], "", member))
				else:
					unmapped.append((name, member, "the Lua table has no key for it"))
				continue
			res = re.search(r"return \w+->(\w+)\[resourceId\];", body)
			if res and nparams == 3:
				member = res.group(1)
				mk, ek = members.get(member + ".metal"), members.get(member + ".energy")
				# (UnitDef.cpp sets these components to 0.0f and nothing else writes them)
				if member + ".metal" in ZERO_COMPONENT: mk = "=0"
				if member + ".energy" in ZERO_COMPONENT: ek = "=0"
				if mk and ek:
					rows.append((name, table, "resource", mk, ek, member + "[resourceId]"))
				else:
					unmapped.append((name, member, "no Lua key for both resources"))
				continue
			unmapped.append((name, body[:160], "a sub-object (weapon mount, shield, damage)" if name.count("_") > 1 else "not a plain member read"))
	os.makedirs(GEN, exist_ok=True)
	with open(os.path.join(GEN, "def_fields.tsv"), "w", encoding="utf-8") as f:
		f.write("entry\ttable\tkind\tlua_key\tlua_key_energy\trecoil_expression\n")
		for r in sorted(rows):
			f.write("\t".join(r) + "\n")
	with open(os.path.join(GEN, "def_fields_unmapped.tsv"), "w", encoding="utf-8") as f:
		f.write("entry\trecoil\twhy\n")
		for r in sorted(unmapped):
			f.write("\t".join(x.replace("\t", " ") for x in r) + "\n")
	print(f"mapped {len(rows)}, by hand {len(unmapped)}")


if __name__ == "__main__":
	main()
