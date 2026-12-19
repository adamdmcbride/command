#!/usr/bin/env python3
"""gl-jobs.py MUSTPASS_DIR — the official GL/GLES/EGL conformance configurations as jobs (one per line:
name<TAB>caselist<TAB>args). Uses the 'main' mustpass of each package (khronos gl/gles, single, noctx, aosp
gles/gl, egl), configurations with os="any". GL: only the 4.6 case lists (the version this driver reports).
The glcts here is the surfaceless-EGL build: a configuration without a surface type runs on a pbuffer of the
configured size (recorded as substitution=pbuffer); fbo configurations run as written."""
import os, re, sys, xml.etree.ElementTree as ET
M = sys.argv[1]; seen = set()
for pkg in ["gl/khronos_mustpass", "gl/khronos_mustpass_single", "gl/khronos_mustpass_noctx", "gl/aosp_mustpass",
            "gles/khronos_mustpass", "gles/khronos_mustpass_single", "gles/khronos_mustpass_noctx", "gles/aosp_mustpass",
            "egl/aosp_mustpass"]:
    x = os.path.join(M, pkg, "main", "mustpass.xml")
    if not os.path.isfile(x): continue
    i = 0
    for cfg in ET.parse(x).getroot().iter("Configuration"):
        if cfg.get("os", "any") != "any": continue
        lst = cfg.get("caseListFile"); args = cfg.get("commandLine", "")
        if pkg.startswith("gl/") and not re.match(r"gl46", lst): continue
        path = os.path.join(M, pkg, "main", lst)
        if not os.path.isfile(path): continue
        sub = ""
        if "--deqp-surface-type" not in args: args += " --deqp-surface-type=pbuffer"; sub = " substitution=pbuffer"
        args = args.replace("--deqp-screen-rotation=unspecified", "").replace("--deqp-watchdog=disable", "").split()
        # -1 = default size; unsized configs get 256x256 (GL lane: smaller default surfaces give ~170 NotSupported)
        args = [a.replace("=-1", "=256") if a.startswith("--deqp-surface-") else a for a in args]
        for k in ("width", "height"):
            if not any(a.startswith(f"--deqp-surface-{k}=") for a in args): args.append(f"--deqp-surface-{k}=256")
        key = (path, tuple(args))
        if key in seen: continue
        seen.add(key); i += 1
        name = f"{pkg.replace('/', '-')}-{os.path.splitext(lst)[0]}-c{i:02d}"
        print(f"{name}\t{path}\t{' '.join(args)}\t#{sub}")
