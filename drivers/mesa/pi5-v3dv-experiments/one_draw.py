#!/usr/bin/env python3
"""Proves a driver with one small picture, off screen: it loads, it is the version asked for, it draws, and (with
--fetch) a shader reads the depth and colour inside the tile. Ends ONE_DRAW_PASS or ONE_DRAW_FAIL why.

    one_draw.py [--fetch] [--version 27.0] [--no-pixels]      (--no-pixels: a fake chip, nothing to look at)
"""
import ctypes as C, faulthandler, sys
faulthandler.enable()
import v3dbench as v
from v3dbench import gl, shader, program, target, FULL

def fail(why):
    sys.exit('ONE_DRAW_FAIL ' + why)

def pixel():
    p = (C.c_ubyte * 4)()
    gl.glFinish()
    gl.glReadPixels(32, 32, 1, 1, 0x1908, 0x1401, p)
    return list(p)

def look(name, want):
    got = pixel()
    if gl.glGetError():
        fail('%s: OpenGL error' % name)
    if '--no-pixels' not in sys.argv and any(abs(a - b) > 2 for a, b in zip(got, want)):
        fail('%s: pixel %s, not %s' % (name, got, want))
    print('ONE_DRAW %s %s' % (name, got), flush=True)

v.setup()
version = gl.glGetString(0x1F02).decode()
want = sys.argv[sys.argv.index('--version') + 1] if '--version' in sys.argv else ''
if 'V3D' not in gl.glGetString(0x1F01).decode() or want not in version:
    fail('this is ' + version)
ext = gl.glGetString(0x1F03).decode()
gl.glClearColor.argtypes = [C.c_float] * 4
fb, _ = target(64, 64, 0x8058)
gl.glBindFramebuffer(0x8D40, fb)
gl.glViewport(0, 0, 64, 64)
gl.glEnable(0x0B71)       # depth test, always, written
gl.glDepthFunc(0x0207)
gl.glClearColor(0.0, 0.0, 0.0, 1.0)
gl.glClear(0x4100)
HEAD = '#version 310 es\nprecision highp float;\n'
AT = FULL.replace('0.0,1.0)', '0.5,1.0)')          # depth 0.75
program(HEAD + 'out vec4 c;void main(){c=vec4(0.2,0.4,0.6,1.0);}', AT)
gl.glDrawArrays(4, 0, 3)
look('plain', [51, 102, 153, 255])
if '--fetch' in sys.argv:
    for e in ('GL_ARM_shader_framebuffer_fetch_depth_stencil', 'GL_EXT_shader_framebuffer_fetch'):
        if e not in ext:
            fail('no ' + e)
    Z = '#version 310 es\n#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require\n'
    K = '#extension GL_EXT_shader_framebuffer_fetch : require\n'
    P = 'precision highp float;\n'
    for name, test in (('depth from the tile, test off', False), ('depth from the tile, test on', True)):
        (gl.glEnable if test else gl.glDisable)(0x0B71)
        gl.glDepthMask(0)
        program(Z + P + 'out vec4 c;void main(){c=vec4(gl_LastFragDepthARM,0.0,0.0,1.0);}')
        gl.glDrawArrays(4, 0, 3)
        look(name, [191, 0, 0, 255])
    program('#version 310 es\n' + K + P + 'layout(location=0) inout vec4 c;void main(){c=vec4(c.r,1.0-c.r,0.0,1.0);}')
    gl.glDrawArrays(4, 0, 3)
    look('colour from the tile', [191, 64, 0, 255])
    program(Z + K + P + 'layout(location=0) inout vec4 c;void main(){if(gl_FragCoord.x<8.0)discard;'
            'c=vec4(c.g,0.0,gl_LastFragDepthARM,1.0);}')
    gl.glDrawArrays(4, 0, 3)
    look('both, with discard', [64, 0, 191, 255])

def scene(prepass, throw, colour_first, shown):
    """A frame as an engine draws it, all in one job: depth cleared to far (0) and drawn, then see-through layers that
    read it, one behind the solid and (if shown) one in front, and the depth thrown away at the end."""
    n = 512
    t = v.texture(n, n, 0x8058)
    f, r = (v.U * 1)(), (v.U * 1)()
    gl.glGenFramebuffers(1, f)
    gl.glBindFramebuffer(0x8D40, f[0])
    gl.glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, t, 0)
    gl.glGenRenderbuffers(1, r)
    gl.glBindRenderbuffer(0x8D41, r[0])
    gl.glRenderbufferStorage(0x8D41, 0x88F0, n, n)          # depth 24, stencil 8
    gl.glFramebufferRenderbuffer(0x8D40, 0x821A, 0x8D41, r[0])
    gl.glViewport(0, 0, n, n)
    gl.glEnable(0x0B71)
    gl.glDepthFunc(0x0206)                                  # greater or equal: near is 1
    gl.glDepthMask(1)
    gl.glDisable(0x0BE2)
    gl.glClear(0x4500)
    flat = HEAD + 'out vec4 c;void main(){c=vec4(0.2,0.4,0.6,1.0);}'
    program(flat, AT)
    if prepass:
        gl.glColorMask(0, 0, 0, 0)
        gl.glDrawArrays(4, 0, 3)
        gl.glColorMask(1, 1, 1, 1)
    gl.glDrawArrays(4, 0, 3)
    gl.glDepthMask(0)
    if colour_first:
        program(K and '#version 310 es\n' + K + P + 'layout(location=0) inout vec4 c;void main(){c=vec4(c.bgr,1.0);}',
                FULL.replace('0.0,1.0)', '0.8,1.0)'))
        gl.glDrawArrays(4, 0, 3)
    gl.glEnable(0x0BE2)
    gl.glBlendFunc(0x0302, 0x0303)
    for z in ['0.0'] + (['0.8'] if shown else []):
        program(Z + P + 'out vec4 c;void main(){c=vec4(gl_LastFragDepthARM,0.0,0.0,1.0);}',
                FULL.replace('0.0,1.0)', z + ',1.0)'))
        gl.glDrawArrays(4, 0, 3)
    gl.glDisable(0x0BE2)
    if throw:
        gl.glInvalidateFramebuffer(0x8D40, 1, (v.U * 1)(0x821A))
    gl.glFinish()
    out = []
    for at in (32, 400):
        p = (C.c_ubyte * 4)()
        gl.glReadPixels(at, at, 1, 1, 0x1908, 0x1401, p)
        out.append(list(p))
    return out

if '--fetch' in sys.argv:
    bad = []
    gl.glClearDepthf.argtypes = [C.c_float]
    gl.glClearDepthf(0.0)
    for prepass in (0, 1):
        for throw in (0, 1):
            for colour_first in (0, 1):
                for shown in (0, 1):
                    got = scene(prepass, throw, colour_first, shown)
                    need = [191, 0, 0, 255] if shown else [153, 102, 51, 255] if colour_first else [51, 102, 153, 255]
                    ok = all(abs(a - b) <= 2 for q in got for a, b in zip(q, need))
                    name = 'prepass=%d depth_thrown=%d colour_first=%d in_front=%d' % (prepass, throw, colour_first, shown)
                    print('ONE_DRAW frame', name, got, 'ok' if ok else 'WRONG, not %s' % need, flush=True)
                    if not ok:
                        bad.append(name)
    if gl.glGetError():
        bad.append('OpenGL error')
    if bad and '--no-pixels' not in sys.argv:
        fail('%d of 16 frames wrong' % len(bad))
print('ONE_DRAW_PASS', version)
