#!/usr/bin/env python3
"""Generate a diagnostic patch for src/mesa/main/version.c.

The patch makes compute_version() print every term of the GL 4.0..4.6 checks
when MESA_GL46_EXPLAIN is set, one line per term:

    GL46 4.1 MISSING consts->MaxTextureSize >= 16384 value=4096

It is generated from the version.c of the tree being built, so the list always
matches Mesa's own version selector. It is only applied in the diagnostic step
of build.sh, never to the libraries that are kept.

usage: explain-gen.py MESA_TREE > explain.patch
"""
import difflib
import re
import sys

tree = sys.argv[1]
path = "src/mesa/main/version.c"
src = open(f"{tree}/{path}").read()
lines = src.splitlines(keepends=True)

out = []
for minor in range(0, 7):
    m = re.search(r"const bool ver_4_%d = \((.*?)\);" % minor, src, re.S)
    if not m:
        sys.exit(f"ver_4_{minor} not found")
    terms = [t.strip() for t in m.group(1).split("&&")]
    for t in terms:
        t = " ".join(t.split())
        if re.fullmatch(r"ver_\d_\d", t):
            continue
        cmp = re.fullmatch(r"(.+?)\s*(>=|>|==)\s*(\d+)", t)
        value = cmp.group(1) if cmp else t
        cstr = t.replace("\\", "\\\\").replace('"', '\\"')
        out.append(
            '      fprintf(stderr, "GL46 4.%d %%s %s value=%%lld\\n", (%s) ? "ok" : "MISSING", (long long)(%s));\n'
            % (minor, cstr, t, value)
        )

anchor = None
for i, l in enumerate(lines):
    if l.startswith("   if (ver_4_6) {"):
        anchor = i
        break
if anchor is None:
    sys.exit("anchor not found")
block = (
    ['   if (api == API_OPENGL_CORE && getenv("MESA_GL46_EXPLAIN")) {\n']
    + out
    + ["   }\n"]
)
new = lines[:anchor] + block + lines[anchor:]
if "#include <stdlib.h>" not in src:
    for i, l in enumerate(new):
        if l.startswith("#include <stdio.h>"):
            new.insert(i + 1, "#include <stdlib.h>\n")
            break
sys.stdout.writelines(
    difflib.unified_diff(lines, new, f"a/{path}", f"b/{path}")
)
