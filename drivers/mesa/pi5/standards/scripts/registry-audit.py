#!/usr/bin/env python3
# Cross-checks the Khronos registries against a kit's extension list (registry audit, 2026-12-19).
#   registry-audit.py DIR   with DIR/dl/gl.xml, DIR/dl/egl.xml (KhronosGroup OpenGL-Registry xml/gl.xml and
#                           EGL-Registry api/egl.xml) and DIR/extlist-n1218.txt (bin/extlist output)
# Writes DIR/{es,egl}-registry.txt and DIR/{es,egl}-missing.txt. The `have |=` set adds extensions landed
# after the n1218 list was taken.
import sys, re, xml.etree.ElementTree as ET
D=sys.argv[1]
gl=ET.parse(D+"/dl/gl.xml").getroot(); egl=ET.parse(D+"/dl/egl.xml").getroot()
es=sorted(e.get("name") for e in gl.find("extensions") if "gles2" in (e.get("supported") or "").split("|"))
eg=sorted(e.get("name") for e in egl.find("extensions") if "egl" in (e.get("supported") or "").split("|"))
have=set()
for l in open(D+"/extlist-n1218.txt"):
    p=l.split()
    if len(p)>=2 and (p[1].startswith("GL_") or p[1].startswith("EGL_")): have.add(p[1])
# added since n1218 (clock, eglcs, yuvtarget kits)
have |= {"GL_EXT_shader_clock","GL_EXT_YUV_target","EGL_EXT_gl_colorspace_bt2020_linear","EGL_EXT_gl_colorspace_bt2020_pq",
 "EGL_EXT_gl_colorspace_bt2020_hlg","EGL_EXT_gl_colorspace_display_p3","EGL_EXT_gl_colorspace_display_p3_linear",
 "EGL_EXT_gl_colorspace_display_p3_passthrough","EGL_EXT_gl_colorspace_scrgb","EGL_EXT_gl_colorspace_scrgb_linear",
 "EGL_EXT_surface_SMPTE2086_metadata","EGL_EXT_surface_CTA861_3_metadata"}
open(D+"/es-registry.txt","w").write("\n".join(es)+"\n"); open(D+"/egl-registry.txt","w").write("\n".join(eg)+"\n")
miss_es=[x for x in es if x not in have]; miss_egl=[x for x in eg if x not in have]
print("ES registry", len(es), "have", len([x for x in es if x in have]), "missing", len(miss_es))
print("EGL registry", len(eg), "have", len([x for x in eg if x in have]), "missing", len(miss_egl))
def vendor(x): return x.split("_")[1]
from collections import Counter
print("ES missing by vendor", Counter(vendor(x) for x in miss_es).most_common())
print("EGL missing by vendor", Counter(vendor(x) for x in miss_egl).most_common())
open(D+"/es-missing.txt","w").write("\n".join(miss_es)+"\n"); open(D+"/egl-missing.txt","w").write("\n".join(miss_egl)+"\n")
