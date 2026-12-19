#!/usr/bin/env python3
"""What the state hash says of a unit, a weapon, a feature, a projectile and a team, as
a list tests/test_state_hash.inc plants a change in, field by field.

  state_hash_fields.py          writes tests/state_hash_fields.inc
  state_hash_fields.py --check  exit code 1 when that file is not what the sources say

Read from the sources (the members named inside sink.Put and HashBits), so that a field
somebody adds to the hash is planted in too."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "core/src")
OUT = os.path.join(ROOT, "tests/state_hash_fields.inc")
# (file, from, to, what it walks over, {its name there: our name})
WALKS = [
    ("sim.cpp", "void Sim::HashUnit(", "\n}\n", "UNIT", {"u": "u", "m": "u.mover", "b": "u.builder", "cai": "u.cai", "f": "u.factory", "lua": "u.builder.lua"}),
    ("sim.cpp", "sink.U64(rng_.gen.val)", "\n\t}\n", "FEATURE", {"f": "ft"}),
    ("air_move.cpp", "void Sim::HashAir(", "\n}\n", "UNIT", {"u": "u", "a": "u.air"}),
    ("transport.cpp", "void Sim::HashTransport(", "\n}\n", "UNIT", {"u": "u", "t": "u.tr", "da": "u.expDamages[0]", "tu": "u.tr.transported[0]"}),
    ("weapon.cpp", "void Sim::HashWeapons(", "WeaponTarget& t = u.ws.curTarget", "WEAPON", {"w": "w", "t": "w.currentTarget"}),
    ("weapon.cpp", "WeaponTarget& t = u.ws.curTarget", "\n}\n", "UNIT", {"u": "u", "t": "u.ws.curTarget"}),
    ("damage.cpp", "void Sim::HashCombat(", "for (const Feature& f", "UNIT", {"u": "u", "cs": "u.cs", "pv": "u.cs.pieceVols[0]"}),
    ("damage.cpp", "for (const Feature& f : features_) {", "\n\t}\n", "FEATURE", {"f": "ft"}),
    ("damage.cpp", "for (const Projectile& p : projectiles_) {", "\n\t}\n", "PROJECTILE", {"p": "p"}),
    ("damage.cpp", "for (const auto& bucket : waitingDamages_) {", "\n\t}\n", "WAITING", {"wd": "wd"}),
    ("damage.cpp", "for (const MapDamageExplo& e", "}", "EXPLOSION", {"e": "ex"}),
    ("economy.cpp", "void Sim::HashEconomy(", "unitTrapChecks_", "TEAM", {"t": "team", "ts": "team.CurrentStats()"}),
    ("economy.cpp", "const UnitEconomy& e = u.eco;", "\n\t}\n", "UNIT", {"u": "u", "e": "u.eco", "sq": "u.eco.metalAreaOfControl[0]"}),
    ("economy.cpp", "unitsToBeRemoved_.size()", "\n}\n", "WIND", {"env_": "env"}),
    ("unit_los.cpp", "const UnitLosState& s", "\n\t}\n", "UNIT", {"s": "u.los"}),
]


def said(text):
    """The argument lists of sink.Put, part.Mix, HashBits arrays and braced loops over values."""
    out = []
    for m in re.finditer(r"(?:sink\.Put|part\.Mix|sink\.U64)\(|\] = \{|: \{", text):
        depth, at = 1, m.end()
        while depth:
            depth += {"(": 1, "{": 1, ")": -1, "}": -1}.get(text[at], 0)
            at += 1
        out.append(text[m.end():at - 1])
    return "\n".join(out)


def fields():
    found = []
    for name, begin, end, kind, names in WALKS:
        text = open(os.path.join(SRC, name)).read()
        at = text.index(begin)
        body = text[at:text.index(end, at + len(begin))]
        for m in re.finditer(r"(?<![\w.>])(%s)((?:\.\w+|\[\d\])+)(?![\w(]|->)" % "|".join(names), re.sub(r"//.*", "", said(body))):
            path = m.group(2)
            if path in (".queue", ".cs", ".def") or path.endswith(".udef"):
                continue
            row = "HASHED_%s(%s%s)" % (kind, names[m.group(1)], path)
            if row not in found:
                found.append(row)
    return found


def main():
    text = "// Written by state_hash_fields.py from what the hash says.\n" + "\n".join(fields()) + "\n"
    if "--check" in sys.argv:
        same = os.path.exists(OUT) and open(OUT).read() == text
        print("STATE_HASH_FIELDS %s fields=%d" % ("PASS" if same else "FAIL: run sim/tests/state_hash_fields.py", text.count("HASHED_")))
        return 0 if same else 1
    open(OUT, "w").write(text)
    print(text.count("HASHED_"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
