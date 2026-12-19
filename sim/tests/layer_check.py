#!/usr/bin/env python3
"""Checks the layering of sim/ (docs/NEXT_ENGINE_ARCHITECTURE_2026-11-25.md section 2).

  layer_check.py [--rules sim/tests/layer_rules.json] [--list] [--tighten] [--plant KIND]

Reads every #include of the C/C++ files under the directories the rules name, puts each
file in a layer by the rules' file lists, and fails on
  - an include of a higher layer (L1 platform < L2 world < L3 rules = scripts < L4 session
    < L5 view < L6 hosts < L7 tools), or of a pair the rules forbid (view and rules,
    session and world, core and Lua);
  - a Godot header outside the hosts, a Recoil header anywhere, the profiler outside L1;
  - a game's names in the core (comments stripped): commander names, RunsGadget(,
    Bar*/bar* identifiers, IsCommanderName, luaStandIn;
  - a CMake target with a source of another layer, or a link the rules forbid;
unless the rules' ratchet lists that violation (today's, which may only shrink; token
counts per file may only fall). --list prints every violation, ratcheted or not.
--tighten writes the ratchet from this tree (only ever smaller: a new violation is
refused; --seed-ratchet accepts them, once, reviewed by hand). --plant KIND adds one violation in memory (include, godot, token, link) and
must fail: the check's own test. Exit 0 pass, 1 fail. Standard library only.
"""
import argparse
import fnmatch
import json
import os
import posixpath
import re
import sys

SIM = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTS = (".cpp", ".cc", ".c", ".h", ".hpp", ".inc", ".inl")
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.M)


def strip_comments(text):
    """C/C++ comments out, strings and characters kept (a small scanner)."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            seg = text[i:n if j < 0 else j + 2]
            out.append("\n" * seg.count("\n"))
            i = n if j < 0 else j + 2
        elif c in "\"'":
            # raw strings R"x(...)x"
            if c == '"' and i > 0 and text[i - 1] == "R":
                m = re.match(r'"([^(\s]*)\(', text[i:])
                if m:
                    end = text.find(")" + m.group(1) + '"', i)
                    end = n if end < 0 else end + len(m.group(1)) + 2
                    out.append(text[i:end])
                    i = end
                    continue
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


class Tree:
    def __init__(self, sim, rules):
        self.sim, self.rules = sim, rules
        self.files = []
        for d in rules["scan"]:
            base = os.path.join(sim, d)
            for dp, dns, fns in os.walk(base):
                dns[:] = sorted(x for x in dns if not x.endswith(".nosync"))
                for fn in sorted(fns):
                    if fn.endswith(EXTS):
                        rel = os.path.relpath(os.path.join(dp, fn), sim).replace(os.sep, "/")
                        if not any(fnmatch.fnmatch(rel, s) for s in rules["skip"]):
                            self.files.append(rel)
        self.files = sorted(set(self.files))
        self.fileset = set(self.files)

    def layer(self, rel):
        for name, pats in self.rules["layers"]:
            if any(fnmatch.fnmatch(rel, p) for p in pats):
                return name
        return None

    def resolve(self, rel, quote, inc):
        """The included file under sim/, or None (system or outside)."""
        cands = []
        if quote == '"':
            cands.append(posixpath.normpath(posixpath.join(posixpath.dirname(rel), inc)))
        top = rel.split("/")[0]
        for d in ("core/include", "lua/include", top + "/include", top + "/src", top):
            cands.append(posixpath.normpath(posixpath.join(d, inc)))
        for c in cands:
            if c in self.fileset:
                return c
        return None


def check(sim, rules, plant=None):
    tree = Tree(sim, rules)
    order = rules["order"]
    violations = []   # (kind, key, text)
    unplaced = []
    includes = 0
    edges = []
    texts = {}
    for rel in tree.files:
        text = open(os.path.join(sim, rel), encoding="utf-8", errors="replace").read()
        texts[rel] = text
        if tree.layer(rel) is None:
            unplaced.append(rel)
        for m in INCLUDE.finditer(strip_comments(text)):
            includes += 1
            edges.append((rel, m.group(1), m.group(2)))
    if plant == "include":
        edges.append(("core/src/fmath.cpp", '"', "barsim/sim.h"))
    if plant == "godot":
        edges.append(("core/src/sim.cpp", "<", "godot_cpp/core/class_db.hpp"))
    for rel, quote, inc in edges:
        lf = tree.layer(rel)
        target = tree.resolve(rel, quote, inc)
        if target is None:
            for ext in rules["external"]:
                if re.search(ext["pattern"], inc) and lf not in ext["allowed"]:
                    violations.append(("includes", "%s -> %s [%s]" % (rel, inc, ext["rule"]), ext["why"]))
            continue
        lt = tree.layer(target)
        if lf is None or lt is None or target == rel:
            continue
        if order[lt] > order[lf]:
            violations.append(("includes", "%s -> %s [up %s>%s]" % (rel, target, lf, lt), "a layer includes lower layers only"))
        for fb in rules["forbidden"]:
            if lf not in fb["from"]:
                continue
            hit = lt in fb.get("to", []) or any(fnmatch.fnmatch(target, p) for p in fb.get("to_paths", []))
            if hit:
                violations.append(("includes", "%s -> %s [%s]" % (rel, target, fb["rule"]), fb["why"]))

    # game tokens in the core
    tok = rules["tokens"]
    counts = {}
    for rel in tree.files:
        if not any(rel == s or rel.startswith(s + "/") for s in tok["scope"]):
            continue
        code = strip_comments(texts[rel])
        if plant == "token" and rel == "core/src/fmath.cpp":
            code += '\nstatic const char* planted = "armcom";\n'
        for name, pat in sorted(tok["patterns"].items()):
            n = len(re.findall(pat, code))
            if n:
                counts["%s|%s" % (name, rel)] = n

    # CMake targets
    tg = rules["targets"]
    cm_path = os.path.join(sim, tg["file"])
    cmake = strip_cmake(open(cm_path, encoding="utf-8").read()) if os.path.exists(cm_path) else ""
    sources, links = parse_cmake(cmake)
    if plant == "link":
        links.setdefault("barsim_core", []).append("barsim_lua")
    target_viol = []
    for t, layers in sorted(tg["layers"].items()):
        for s in sources.get(t, []):
            if "$" in s or not s.endswith(EXTS):
                continue
            ls = tree.layer(posixpath.normpath(s))
            if ls is not None and ls not in layers:
                target_viol.append("%s: source %s is %s" % (t, s, ls))
    for t, bad in sorted(tg["may_not_link"].items()):
        for lib in links.get(t, []):
            if lib in bad:
                target_viol.append("%s: links %s" % (t, lib))
    return tree, violations, counts, target_viol, unplaced, includes, sources


def strip_cmake(text):
    return "\n".join(re.sub(r"(^|\s)#.*$", "", line) for line in text.splitlines())


def parse_cmake(text):
    sources, links = {}, {}
    for m in re.finditer(r"\b(add_library|add_executable|target_sources|target_link_libraries)\s*\(([^)]*)\)", text):
        words = m.group(2).split()
        if not words:
            continue
        name, rest = words[0], [w for w in words[1:] if w not in ("PUBLIC", "PRIVATE", "INTERFACE", "STATIC", "SHARED", "OBJECT", "EXCLUDE_FROM_ALL")]
        if m.group(1) == "target_link_libraries":
            links.setdefault(name, []).extend(rest)
        else:
            sources.setdefault(name, []).extend(rest)
    # ${BARSIM_CORE_LIBM} and the like
    for m in re.finditer(r"\bset\s*\(\s*(\w+)\s+([^)]*)\)", text):
        var, vals = m.group(1), m.group(2).split()
        for t, srcs in sources.items():
            if "${%s}" % var in srcs:
                srcs.extend(vals)
    return sources, links


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rules", default=os.path.join(SIM, "tests/layer_rules.json"))
    ap.add_argument("--sim", default=SIM)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--tighten", action="store_true")
    ap.add_argument("--plant", choices=["include", "godot", "token", "link"])
    ap.add_argument("--seed-ratchet", action="store_true", help="write today's violations as the ratchet, new ones included (once, reviewed by hand)")
    args = ap.parse_args()
    rules = json.load(open(args.rules, encoding="utf-8"))
    tree, violations, counts, target_viol, unplaced, includes, _ = check(args.sim, rules, args.plant)
    rat = rules.get("ratchet", {})
    allowed_inc = set(rat.get("includes", []))
    allowed_tok = rat.get("tokens", {})
    allowed_tg = set(rat.get("targets", []))

    fails, notes = [], []
    for rel in unplaced:
        fails.append("UNPLACED %s: in no layer (add it to layer_rules.json)" % rel)
    keys = sorted({k for _, k, _ in violations})
    whys = {k: w for _, k, w in violations}
    for k in keys:
        if k not in allowed_inc:
            fails.append("NEW INCLUDE %s: %s" % (k, whys[k]))
        elif args.list:
            print("ratchet   %s" % k)
    for k in sorted(allowed_inc - set(keys)):
        notes.append("GONE include %s (ratchet may shrink: --tighten)" % k)
    for k, n in sorted(counts.items()):
        was = allowed_tok.get(k, 0)
        if n > was:
            fails.append("NEW TOKEN %s: %d, ratchet %d" % (k.replace("|", " in "), n, was))
        elif n < was:
            notes.append("FEWER token %s: %d, ratchet %d (--tighten)" % (k.replace("|", " in "), n, was))
        if args.list:
            print("token     %s %d" % (k.replace("|", " in "), n))
    for k in sorted(set(allowed_tok) - set(counts)):
        notes.append("GONE token %s (ratchet %d; --tighten)" % (k.replace("|", " in "), allowed_tok[k]))
    for t in target_viol:
        if t not in allowed_tg:
            fails.append("NEW TARGET %s" % t)
        elif args.list:
            print("ratchet   %s" % t)
    for t in sorted(allowed_tg - set(target_viol)):
        notes.append("GONE target %s (--tighten)" % t)

    if args.tighten or args.seed_ratchet:
        if fails and not args.seed_ratchet:
            for f in fails:
                print(f)
            print("LAYER_CHECK_FAIL --tighten refuses to write: the list above is new")
            return 1
        rules["ratchet"] = {"includes": keys, "tokens": dict(sorted(counts.items())), "targets": sorted(target_viol)}
        with open(args.rules, "w", encoding="utf-8") as f:
            json.dump(rules, f, indent=1)
            f.write("\n")
        print("LAYER_CHECK_TIGHTENED includes=%d tokens=%d targets=%d" % (len(keys), sum(counts.values()), len(target_viol)))
        return 0

    for n in notes:
        print(n)
    for f in fails:
        print(f)
    summary = "files=%d includes=%d ratcheted_includes=%d game_tokens_in_core=%d ratcheted_targets=%d" % (
        len(tree.files), includes, len(allowed_inc & set(keys)), sum(counts.values()), len(allowed_tg & set(target_viol)))
    if fails:
        print("LAYER_CHECK_FAIL %d new violation(s); %s" % (len(fails), summary))
        return 1
    print("LAYER_CHECK_PASS %s" % summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
