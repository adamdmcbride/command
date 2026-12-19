#!/usr/bin/env python3
# Debug only: adds "ROUTETRACE file:line" to stderr before every failing return in the V3D
# patch route (tess/geometry emulation) so a run shows where a draw is refused.
#   trace-route.py MESA_TREE      (edits the tree in place; take `git diff` and restore)
import re, sys, pathlib
root = pathlib.Path(sys.argv[1]) / "src/gallium/drivers/v3d/patches"
pat = re.compile(r'(?<![\w>])return\s+(nullptr|false|\{\}|PATCH_BAD_STAGE|reject\(\)|fail\(\))\s*;')
n = 0
for f in sorted(list(root.rglob("*.hpp")) + list(root.rglob("*.cpp"))):
    src = f.read_text(); out = []
    for i, line in enumerate(src.split("\n"), 1):
        def rep(m):
            global n; n += 1
            return '{fprintf(stderr,"ROUTETRACE %s:%d\\n",__FILE__,__LINE__);return ' + m.group(1) + ';}'
        out.append(pat.sub(rep, line))
    new = "\n".join(out)
    if new != src:
        if "#include <cstdio>" not in new and "#include <stdio.h>" not in new:
            new = new.replace("#pragma once\n", "#pragma once\n#include <cstdio>\n", 1) if "#pragma once" in new else "#include <cstdio>\n" + new
        f.write_text(new)
print("traced returns:", n)
