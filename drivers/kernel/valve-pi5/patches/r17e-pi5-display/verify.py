#!/usr/bin/env python3
"""Offline VC4 regression. No device, kernel mount or debugfs access."""
from pathlib import Path
import re, subprocess as sp, sys, tempfile

base = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()
vc4 = Path("drivers/gpu/drm/vc4")
callback = (root / "drivers/gpu/drm/drm_debugfs.c").read_text()
assert "return single_open(file, node->show, entry);" in callback
assert "SCALER6_PTR0_UPPER_ADDR_MASK" in (root / vc4 / "vc4_regs.h").read_text()
mock = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t dma_addr_t;
typedef uint32_t u32;
enum { VC4_GEN_5, VC4_GEN_6_C, VC4_GEN_6_D };
struct drm_gem_dma_object {dma_addr_t dma_addr;};
struct drm_framebuffer {struct drm_gem_dma_object obj; u32 offsets[1];};
struct vc4_dev {int gen;};
struct vc4_plane_state {int crtc_x, crtc_y; u32 dlist[4], hw_dlist[4], ptr0_offset[1];};
struct drm_plane {struct vc4_dev *dev; struct vc4_plane_state *state;};
#define to_vc4_plane_state(x) (x)
#define drm_fb_dma_get_gem_obj(fb,n) (&(fb)->obj)
#define to_vc4_dev(x) (x)
#define drm_dev_enter(d,i) ((void)(d), *(i)=0, true)
#define drm_dev_exit(i) ((void)(i))
#define WARN_ON_ONCE(x) do { if (x) abort(); } while(0)
#define SCALER6_PTR0_UPPER_ADDR_MASK 0xffU
#define VC4_SET_FIELD(x,f) ((x)&f##_MASK)
#define upper_32_bits(x) ((u32)((x)>>32))
#define lower_32_bits(x) ((u32)(x))
#define writel(x,p) (*(p)=(x))
"""
tests = r"""
int main(void) {
    int errors[3] = {0};
    const dma_addr_t inputs[] = {0x3c100000ULL,0x3c900000ULL,0x3d100000ULL,0x3d900000ULL,0x3e100000ULL,0xa01234000ULL,0xffffff00ULL};
    for (int gen=0; gen<3; gen++) {
        struct vc4_dev device = {gen};
        struct vc4_plane_state s = {.ptr0_offset={1}};
        struct drm_plane plane = {&device,&s};
        for (int i=0;i<7;i++) for (int off=0;off<2;off++) {
            struct drm_framebuffer fb = {{inputs[i]}, {(u32)off*1024}};
            dma_addr_t target = inputs[i]+fb.offsets[0];
            u32 before[4] = {0x55,0x3c2345a5,0x3f000000,0x1e00};
            u32 expected[4];
            memcpy(s.hw_dlist,before,sizeof(before));
            memcpy(s.dlist,before,sizeof(before));
            memcpy(expected,before,sizeof(before));
            if(gen==VC4_GEN_5) expected[1]=(u32)target;
            else {
                expected[1]=(before[1]&0xffffff00U)|((target>>32)&255);
                expected[2]=(u32)target;
            }
            vc4_plane_async_set_fb(&plane,&fb);
            if(memcmp(s.hw_dlist,expected,sizeof(expected)) || memcmp(s.dlist,expected,sizeof(expected))) errors[gen]++;
        }
    }
    printf("%d %d %d\n",errors[0],errors[1],errors[2]);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as folder:
    work = Path(folder)
    (work/vc4).mkdir(parents=True)
    for name in ["vc4_hvs.c", "vc4_plane.c"]:
        (work/vc4/name).write_bytes((root/vc4/name).read_bytes())
    for phase in ("original", "fixed"):
        if phase == "fixed":
            for patch in sorted(base.glob("000*.patch")):
                sp.run(["patch", "-s", "-f", "-p1", "-F0"], cwd=work, input=patch.read_bytes(), check=True)
        hvs=(work/vc4/"vc4_hvs.c").read_text()
        fn=hvs.split("static int vc6_hvs_debugfs_dlist(",1)[1].split("\n}",1)[0]
        assert ("struct drm_debugfs_entry *entry = m->private;" in fn and
                "struct drm_device *dev = entry->dev;" in fn) == (phase == "fixed")
        plane=(work/vc4/"vc4_plane.c").read_text()
        fn=re.search(r"void vc4_plane_async_set_fb\([^\n]*\n\{.*?\n\}",plane,re.S)
        assert fn
        (work/"test.c").write_text(mock + fn.group() + tests)
        sp.run(["cc","-std=c11","-O2","-Wall","-Wextra","-Werror","test.c","-o","test"],cwd=work,check=True)
        result=sp.check_output([str(work/"test")],text=True).strip()
        print(root.name,phase,"mismatches on Gen5, 6C, 6D (14 each)",result)
        assert result == ("0 0 14" if phase=="original" else "0 0 0")
