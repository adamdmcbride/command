#!/usr/bin/env python3
"""Pi 5 standards lane: write caps-<kit>.json and caps-<kit>.graph from a kit's run outputs (R-0681/R-0683).

Format: components/mesa/pi5/GRAPH_CAPS_FORMAT.md (pi5-driver-source). One machine line, api=vulkan, GLES tokens
prefixed gles_. Key device name exactly as the driver reports it ("V3D 7.1.10.2"). Fail lines only for a pass this
machine qualifies for that broke; none are generated here. Sample lines: one per timing run, at the key resolution.

Tokens are only emitted when the evidence in the inputs shows them passing on the GPU:
  gles_compute          ES version >= 3.1 in the extlist output
  gles_float16          GL_OES_texture_half_float + GL_EXT_color_buffer_half_float exposed
  gles_yuv_target_nv12  GL_EXT_YUV_target exposed and "RESULT yuvt fail=0" in a log
  gles_yuv_sample_nv12  "RESULT vaegl ... bad=0" from an NV12 run   (log line tagged NV12 by the caller: --nv12-log)
  gles_yuv_sample_p030  p030gl/p030gl2 PASS or vaegl bad=0 on P030 (--p030-log)
  gles_hdr_metadata     eglcs: SMPTE2086 and CTA861_3 metadata PASS on a window surface (--window-eglcs)
  gles_colorspace_*     eglcs PASS on a window surface on the real display (--window-eglcs); surfaceless-only
                        results go to the JSON, never to the machine line.

usage: make-caps.py --kit f26 --extlist extlist-plain.txt [--extlist-wl extlist-wl.txt] --logs chain21.txt ...
                    [--window-eglcs eglcs-wayland.txt] [--nv12-log f] [--p030-log f] [--base caps-f17.json] --out DIR
"""
import argparse, json, re, statistics, sys
from pathlib import Path

DEVICE = "V3D 7.1.10.2"
RES = "1920x1080"
CS_TOKENS = {"srgb": "gles_colorspace_srgb", "display_p3": "gles_colorspace_display_p3",
             "bt2020_pq": "gles_colorspace_bt2020_pq", "bt2020_hlg": "gles_colorspace_bt2020_hlg",
             "scrgb": "gles_colorspace_scrgb"}
IMPLS = {"yuv-target": "yuv_target", "two-pass-r8+rg8half": "two_pass"}  # rgba8 is a JSON reference figure only


def read(p):
    return Path(p).read_text(errors="replace") if p else ""


def extlist(text):
    out = {}
    for line in text.splitlines():
        tag, _, val = line.partition(" ")
        out.setdefault(tag, []).append(val.strip())
    return out


def es_version(ex):
    for v in ex.get("SURFACELESS-ES-VERSION", []):
        m = re.search(r"OpenGL ES (\d+)\.(\d+)", v)
        if m:
            return int(m.group(1)), int(m.group(2))
    return (0, 0)


def eglcs_pass(text):
    """eglcs lines: '<name> <details...> PASS|FAIL' or '<name> not exposed'; header 'platform=... SMPTE2086=1 CTA861_3=1'."""
    res = {}
    for line in text.splitlines():
        w = line.split()
        if not w:
            continue
        if w[0].startswith("platform="):
            for kv in w[1:]:
                k, _, v = kv.partition("=")
                res[k.lower()] = "PASS" if v == "1" else "NO"
        elif line.rstrip().endswith("not exposed"):
            res[w[0].lower()] = "NOTEXPOSED"
        elif w[-1] in ("PASS", "FAIL"):
            res[w[0].lower()] = w[-1]
    return res


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--kit", required=True)
    a.add_argument("--extlist", required=True)
    a.add_argument("--extlist-wl")
    a.add_argument("--logs", nargs="*", default=[])
    a.add_argument("--window-eglcs")
    a.add_argument("--nv12-log")
    a.add_argument("--p030-log")
    a.add_argument("--base")
    a.add_argument("--mesa", default="mesa 27.0-devel")
    a.add_argument("--out", required=True)
    o = a.parse_args()

    ex = extlist(read(o.extlist))
    logs = "\n".join(read(p) for p in o.logs)
    es_exts = set(ex.get("SURFACELESS-ES", []))
    ver = es_version(ex)
    has, why = [], {}

    def add(tok, ok, reason):
        if ok:
            has.append(tok)
            why[tok] = reason

    add("gles_compute", ver >= (3, 1), f"ES {ver[0]}.{ver[1]}")
    add("gles_float16", {"GL_OES_texture_half_float", "GL_EXT_color_buffer_half_float"} <= es_exts,
        "half-float texture + colour buffer exposed")
    add("gles_yuv_target_nv12", "GL_EXT_YUV_target" in es_exts and re.search(r"RESULT yuvt2? fail=0", logs) is not None,
        "yuvt fail=0")
    nv = read(o.nv12_log)
    add("gles_yuv_sample_nv12", re.search(r"RESULT vaegl .*bad=0 import_failed=0", nv) is not None, "vaegl NV12 bad=0")
    p3 = read(o.p030_log)
    add("gles_yuv_sample_p030", re.search(r"(RESULT p030gl2? .*PASS|PASS p030|RESULT vaegl .*bad=0 import_failed=0)", p3)
        is not None, "P030 sample PASS")
    win = eglcs_pass(read(o.window_eglcs))
    add("gles_hdr_metadata", win.get("smpte2086") == "PASS" and win.get("cta861_3") == "PASS"
        and win.get("bt2020_pq") == "PASS", "window surface: SMPTE2086 + CTA861.3 metadata, bt2020_pq PASS")
    for cs, tok in CS_TOKENS.items():
        add(tok, win.get(cs) == "PASS", "window surface PASS on the real display")

    samples = []
    for line in logs.splitlines():
        m = re.match(r"TIME (\S+) (\d+x\d+) ([\d.]+) ms/frame", line)
        if m and m.group(2) == RES and m.group(1) in IMPLS:
            samples.append((IMPLS[m.group(1)], float(m.group(3))))

    key = f"{DEVICE} | {o.mesa} kit-{o.kit} | {RES}"
    g = [f'machine key="{key}" api=vulkan has={",".join(has)}']
    g += [f"sample video_out {impl} gpu={ms:.3f}" for impl, ms in samples]
    outd = Path(o.out)
    outd.mkdir(parents=True, exist_ok=True)
    (outd / f"caps-{o.kit}.graph").write_text("\n".join(g) + "\n")

    base = json.loads(read(o.base)) if o.base else {}
    base.update({
        "kit": f"kit-{o.kit}",
        "gpu": DEVICE,
        "mesa": o.mesa,
        "egl_client_extensions": ex.get("EGL-CLIENT", []),
        "egl_display_extensions_surfaceless": ex.get("EGL-SURFACELESS", []),
        "gles_version": " ".join(ex.get("SURFACELESS-ES-VERSION", [])),
        "gles_extensions": sorted(es_exts),
        "graph_tokens": {t: why[t] for t in has},
        "video_out_samples_ms_1080p": {i: [ms for j, ms in samples if j == i] for i in IMPLS.values()},
    })
    if o.extlist_wl:
        wl = extlist(read(o.extlist_wl))
        base["egl_display_extensions_wayland_x11_gbm"] = {k: v for k, v in wl.items() if k.startswith("EGL-")}
    if win:
        base.setdefault("colour_spaces", {})["window_real_display"] = win
    for impl in IMPLS.values():
        v = base["video_out_samples_ms_1080p"][impl]
        if len(v) < 3:
            print(f"note: {impl} has {len(v)} timing runs (graph wants 3+)", file=sys.stderr)
        elif v:
            print(f"{impl}: median {statistics.median(v):.3f} ms over {len(v)} runs", file=sys.stderr)
    (outd / f"caps-{o.kit}.json").write_text(json.dumps(base, indent=1) + "\n")
    print("\n".join(g))


if __name__ == "__main__":
    main()
