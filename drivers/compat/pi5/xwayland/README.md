# GLX pbuffer allocation on Xwayland

Apply [the single change](0001-glx-share-pbuffer.patch) to a disposable
copy of [upstream 24.1.9](https://xorg.freedesktop.org/archive/individual/xserver/xwayland-24.1.9.tar.xz)
with archive SHA-256
`f297af27a84508db9b80d1cbbcc69c3801da38eb64c72f3b5b50f582459afdd0`.
Keep the installed Xwayland untouched. Build both arms with the same Meson
options, GLX, glamor, DRI3 and GBM. Vendor 24.1.9-1.6 parity remains open.

The GLX pbuffer path passed a zero usage hint to CreatePixmap. The GBM
condition accepts that hint in rootless mode only. Request shared storage
for this allocation so a rootful server can export the buffer. The
[allocation test](allocation.cpp) compares extracted calls in a.inc and b.inc
against the upstream condition in branch.inc and definitions in hints.inc.
These excerpts come from glx/glxcmds.c, hw/xwayland/xwayland-glamor-gbm.c
and include/scrnintstr.h under the [X.Org licenses](COPYING).

```sh
c++ -std=c++20 -O2 -Wall -Wextra -Werror allocation.cpp -o "$OUT/allocation"
"$OUT/allocation"
```

Of 72 cases, 12 changed eligibility. On the Pi on December 15, an independent
[native GLX probe](../fex/browser/inspect.cpp) used original Gallium b41f692d
and the same private rootful display settings. Upstream control de5b195b
returned BadPixmap, GL error 1282 and a zero-sized viewport. The patched
server ba57ee09 exported one 1×1 plane, initialized viewport and scissor,
and read green from both the pbuffer and an RGBA8 framebuffer. The browser
GPU helper still exited abnormally in the later [application trials](../fex/browser/README.md).
