"""Render a four-quadrant RGBA8 FBO on Pi's render node and verify every byte."""
import ctypes as C
import hashlib
import json
import os
from pathlib import Path

egl, gbm, gl = (C.CDLL(name) for name in ("libEGL.so.1", "libgbm.so.1", "libGLESv2.so.2"))
p, i, u, f = C.c_void_p, C.c_int, C.c_uint, C.c_float


def fn(lib, name, out, *args):
    func = getattr(lib, name)
    func.argtypes, func.restype = args, out
    return func


def ints(*args):
    return (i * len(args))(*args)


fd = os.open("/dev/dri/renderD128", os.O_RDWR | os.O_CLOEXEC)
device = fn(gbm, "gbm_create_device", p, i)(fd)
assert device
display = fn(egl, "eglGetPlatformDisplay", p, u, p, p)(0x31D7, device, None)
assert display and fn(egl, "eglInitialize", u, p, p, p)(display, None, None)
assert fn(egl, "eglBindAPI", u, u)(0x30A0)
config, count = p(), i()
assert fn(egl, "eglChooseConfig", u, p, p, p, i, p)(display, ints(0x3040, 4, 0x3033, 0, 0x3038), C.byref(config), 1, C.byref(count))
assert count.value == 1
ctx = fn(egl, "eglCreateContext", p, p, p, p, p)(display, config, None, ints(0x3098, 2, 0x3038))
assert ctx and fn(egl, "eglMakeCurrent", u, p, p, p, p)(display, None, None, ctx)
getstr = fn(gl, "glGetString", C.c_char_p, u)
renderer, version = (getstr(key).decode() for key in (0x1F01, 0x1F02))
expected_version = os.environ.get("COMMAND_MESA_VERIFY_VERSION", "26.3.2")
expected_prefix = os.environ.get("COMMAND_MESA_VERIFY_PREFIX", "/command-os/mesa/")
assert "V3D" in renderer and expected_version in version, (renderer, version)
size = 32
tex, framebuffer = u(), u()
fn(gl, "glGenTextures", None, i, p)(1, C.byref(tex))
fn(gl, "glBindTexture", None, u, u)(0x0DE1, tex)
fn(gl, "glTexImage2D", None, u, i, i, i, i, i, u, u, p)(0x0DE1, 0, 0x1908, size, size, 0, 0x1908, 0x1401, None)
fn(gl, "glGenFramebuffers", None, i, p)(1, C.byref(framebuffer))
fn(gl, "glBindFramebuffer", None, u, u)(0x8D40, framebuffer)
fn(gl, "glFramebufferTexture2D", None, u, u, u, u, i)(0x8D40, 0x8CE0, 0x0DE1, tex, 0)
assert fn(gl, "glCheckFramebufferStatus", u, u)(0x8D40) == 0x8CD5
fn(gl, "glEnable", None, u)(0x0C11)
scissor = fn(gl, "glScissor", None, i, i, i, i)
clearcolor = fn(gl, "glClearColor", None, f, f, f, f)
clear = fn(gl, "glClear", None, u)
half = size // 2
colors = [(255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 255, 255)]
for quad, color in enumerate(colors):
    scissor(quad % 2 * half, quad // 2 * half, half, half)
    clearcolor(*(channel / 255 for channel in color))
    clear(0x4000)
pixels = (C.c_ubyte * (size * size * 4))()
fn(gl, "glReadPixels", None, i, i, i, i, u, u, p)(0, 0, size, size, 0x1908, 0x1401, pixels)
assert fn(gl, "glGetError", u)() == 0
expect = bytes(channel for y in range(size) for x in range(size) for channel in colors[2 * (y >= half) + (x >= half)])
assert bytes(pixels) == expect
mapped = sorted({line.split()[-1] for line in Path("/proc/self/maps").read_text().splitlines()
                 if expected_prefix in line and ("libgallium" in line or "libEGL_mesa" in line or "libgbm" in line)})
assert mapped and any("libgallium" in name for name in mapped)
print(json.dumps({"renderer": renderer, "version": version, "pixels": size * size,
                  "rgba_sha256": hashlib.sha256(expect).hexdigest(), "loaded": mapped}, indent=2))
fn(egl, "eglMakeCurrent", u, p, p, p, p)(display, None, None, None)
fn(egl, "eglDestroyContext", u, p, p)(display, ctx)
fn(egl, "eglTerminate", u, p)(display)
fn(gbm, "gbm_device_destroy", None, p)(device)
os.close(fd)
