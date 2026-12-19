#!/usr/bin/env python3
"""What the graphics chip can really do, off screen: the cost of each basic thing in ms at 960x540, 1280x720, 1920x1080.

    v3dbench.py [--reps 12]          plain ctypes on EGL and OpenGL ES 3.1; nothing to install, nothing on the screen

The cost of one full-screen layer is the difference between 5 layers and 1 of it, so clears and stores are not in it.
"""
import argparse, ctypes as C, random, statistics, sys, time

egl, gl = C.CDLL('libEGL.so.1'), C.CDLL('libGLESv2.so.2')
P, I, U, F = C.c_void_p, C.c_int, C.c_uint, C.c_float

def setup():
    egl.eglGetProcAddress.restype = P
    egl.eglGetProcAddress.argtypes = [C.c_char_p]
    get = C.CFUNCTYPE(P, U, P, P)(egl.eglGetProcAddress(b'eglGetPlatformDisplayEXT'))
    d = P(get(0x31DD, None, None))  # surfaceless
    egl.eglInitialize.argtypes = [P, P, P]
    if not d or not egl.eglInitialize(d, None, None):
        sys.exit('V3DBENCH_FAIL no EGL display')
    egl.eglBindAPI(0x30A0)
    egl.eglChooseConfig.argtypes = [P, P, P, I, P]
    cfg, n = P(), I()
    egl.eglChooseConfig(d, (I * 5)(0x3033, 0, 0x3040, 0x40, 0x3038), C.byref(cfg), 1, C.byref(n))
    egl.eglCreateContext.restype = P
    egl.eglCreateContext.argtypes = [P, P, P, P]
    ctx = P(egl.eglCreateContext(d, cfg, None, (I * 5)(0x3098, 3, 0x30FB, 1, 0x3038)))
    egl.eglMakeCurrent.argtypes = [P, P, P, P]
    if not ctx or not egl.eglMakeCurrent(d, None, None, ctx):
        sys.exit('V3DBENCH_FAIL no context')
    gl.glGetString.restype = C.c_char_p
    print('GL', gl.glGetString(0x1F01).decode(), '|', gl.glGetString(0x1F02).decode())

def shader(kind, src):
    s = gl.glCreateShader(kind)
    b = C.c_char_p(src.encode())
    gl.glShaderSource(s, 1, C.byref(b), None)
    gl.glCompileShader(s)
    ok = I()
    gl.glGetShaderiv(s, 0x8B81, C.byref(ok))
    if not ok.value:
        log = C.create_string_buffer(2000)
        gl.glGetShaderInfoLog(s, 2000, None, log)
        sys.exit('V3DBENCH_FAIL shader ' + log.value.decode())
    return s

HEAD = '#version 310 es\nprecision highp float;precision highp int;precision highp sampler2D;\n'
FULL = HEAD + ('out vec2 uv;void main(){uv=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*2.0;'
               'gl_Position=vec4(uv*2.0-1.0,0.0,1.0);}')

def program(fs, vs=FULL):
    p = gl.glCreateProgram()
    gl.glAttachShader(p, shader(0x8B31, vs))
    gl.glAttachShader(p, shader(0x8B30, fs))
    gl.glLinkProgram(p)
    gl.glUseProgram(p)
    for i in range(8):
        place = gl.glGetUniformLocation(p, b't%d' % i)
        if place >= 0:
            gl.glUniform1i(place, i)
    return p

def texture(w, h, fmt, mips=False):
    a = (U * 1)()
    gl.glGenTextures(1, a)
    gl.glBindTexture(0x0DE1, a[0])
    gl.glTexStorage2D(0x0DE1, max(w, h).bit_length() if mips else 1, fmt, w, h)
    if mips:
        gl.glTexSubImage2D(0x0DE1, 0, 0, 0, w, h, 0x1908, 0x1401, random.randbytes(w * h * 4))
        gl.glGenerateMipmap(0x0DE1)
    gl.glTexParameteri(0x0DE1, 0x2801, 0x2703 if mips else 0x2601)
    gl.glTexParameteri(0x0DE1, 0x2800, 0x2601)
    return a[0]

def target(w, h, fmt, depth=True):
    t = texture(w, h, fmt)
    f = (U * 1)()
    gl.glGenFramebuffers(1, f)
    gl.glBindFramebuffer(0x8D40, f[0])
    gl.glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, t, 0)
    if depth:
        r = (U * 1)()
        gl.glGenRenderbuffers(1, r)
        gl.glBindRenderbuffer(0x8D41, r[0])
        gl.glRenderbufferStorage(0x8D41, 0x81A6, w, h)
        gl.glFramebufferRenderbuffer(0x8D40, 0x8D00, 0x8D41, r[0])
    return (f[0], t) if gl.glCheckFramebufferStatus(0x8D40) == 0x8CD5 else (None, None)

def main():
    a = argparse.ArgumentParser()
    a.add_argument('--reps', type=int, default=12)
    reps = a.parse_args().reps
    random.seed(1)
    setup()
    vao = (U * 1)()
    gl.glGenVertexArrays(1, vao)
    gl.glBindVertexArray(vao[0])
    gl.glClearColor(F(0.1), F(0.2), F(0.3), F(1.0))
    depth_only = (U * 1)(0x8D00)

    def timed(fn):
        t = []
        for _ in range(reps + 2):
            gl.glFinish()
            s = time.perf_counter()
            fn()
            gl.glFinish()
            t.append((time.perf_counter() - s) * 1000)
        return statistics.median(t[2:])

    flat = 'out vec4 o;in vec2 uv;void main(){o=vec4(uv,0.5,0.5);}'

    def tex(n):
        return (''.join('uniform sampler2D t%d;' % i for i in range(n)) + 'out vec4 o;in vec2 uv;void main(){o='
                + '+'.join('texture(t%d,uv*%.1f)' % (i, 7.0 + i) for i in range(n)) + ';}')

    def alu(n):  # n scalar multiplies and n adds
        return ('out vec4 o;in vec2 uv;void main(){vec4 a=vec4(uv,uv.yx),b=a.wzyx;'
                + 'a=a*b+b.yzwx;b=b*a.yzwx+a;' * (n // 8) + 'o=a+b;}')

    shaders = {'flat colour': flat, 'texture x1': tex(1), 'texture x4': tex(4), 'texture x8': tex(8),
               'maths 64+64': alu(64), 'maths 256+256': alu(256),
               'discard, none dropped': 'out vec4 o;in vec2 uv;void main(){if(uv.x>5.0)discard;o=vec4(uv,0.5,1.0);}'}
    progs = {k: program(HEAD + v) for k, v in shaders.items()}
    for i in range(8):
        gl.glActiveTexture(0x84C0 + i)
        texture(512, 512, 0x8058, mips=True)
    gl.glActiveTexture(0x84C0 + 15)
    grid_vs = HEAD + ('out vec2 uv;void main(){int q=gl_VertexID/6,c=gl_VertexID%6;ivec2 g=ivec2(q%224,q/224);'
                      'ivec2 k=ivec2(c==1||c==2||c==4?1:0,c==2||c==4||c==5?1:0);uv=vec2(g+k)/224.0;'
                      'gl_Position=vec4(uv*2.0-1.0,0.0,1.0);}')
    grid = program(HEAD + flat, grid_vs)
    grid_far = program(HEAD + flat, grid_vs.replace('uv*2.0-1.0', 'uv*0.2-0.1'))
    enlarge = program(HEAD + 'uniform sampler2D t0;out vec4 o;in vec2 uv;void main(){o=texture(t0,uv);}')

    for w, h in ((960, 540), (1280, 720), (1920, 1080)):
        fbo, pic = target(w, h, 0x8058)
        gl.glViewport(0, 0, w, h)
        gl.glDisable(0x0B71)

        def row(name, ms, note=''):
            print('BENCH %4dp %-36s %7.2f ms %s' % (h, name, ms, note), flush=True)

        def layers(n, prog):
            gl.glUseProgram(prog)
            gl.glClear(0x4000)
            for _ in range(n):
                gl.glDrawArrays(4, 0, 3)

        def more(prog):
            return (timed(lambda: layers(5, prog)) - timed(lambda: layers(1, prog))) / 4

        def clear():
            gl.glClear(0x4000)

        def keep():  # loads the old picture: only the red channel is written
            gl.glUseProgram(progs['flat colour'])
            gl.glColorMask(1, 0, 0, 0)
            gl.glDrawArrays(4, 0, 3)
            gl.glColorMask(1, 1, 1, 1)

        row('clear and store', timed(clear))
        row('load, one layer, store', timed(keep))
        for name, p in progs.items():
            row('layer: ' + name, more(p))
        gl.glEnable(0x0BE2)
        gl.glBlendFunc(0x0302, 0x0303)
        for name in ('flat colour', 'texture x1'):
            row('layer blended: ' + name, more(progs[name]))
        gl.glDisable(0x0BE2)

        gl.glEnable(0x0B71)
        gl.glDepthFunc(0x0201)

        def hidden(n):  # what early-Z saves: the later layers fail the depth test
            gl.glUseProgram(progs['maths 256+256'])
            gl.glClear(0x4100)
            for _ in range(n):
                gl.glDrawArrays(4, 0, 3)
            gl.glInvalidateFramebuffer(0x8D40, 1, depth_only)

        def depth(store):
            gl.glUseProgram(progs['flat colour'])
            gl.glClear(0x4100)
            gl.glDrawArrays(4, 0, 3)
            if not store:
                gl.glInvalidateFramebuffer(0x8D40, 1, depth_only)

        row('layer hidden behind another', (timed(lambda: hidden(5)) - timed(lambda: hidden(1))) / 4, '(of maths 256+256)')
        row('depth kept, over depth dropped', timed(lambda: depth(True)) - timed(lambda: depth(False)))
        gl.glDisable(0x0B71)

        for name, p in (('100,352 triangles, whole screen', grid), ('100,352 triangles, a hundredth of it', grid_far)):
            def triangles():
                gl.glUseProgram(p)
                gl.glClear(0x4000)
                gl.glDrawArrays(4, 0, 224 * 224 * 6)
            row(name, timed(triangles) - timed(clear))

        for name, fmt in (('RGB565', 0x8D62), ('R11G11B10F', 0x8C3A), ('RGBA16F', 0x881A)):
            f2, _ = target(w, h, fmt)
            if f2 is None:
                row('format ' + name, 0, 'cannot be drawn to')
                gl.glBindFramebuffer(0x8D40, fbo)
                continue
            one, five = timed(lambda: layers(1, progs['flat colour'])), timed(lambda: layers(5, progs['flat colour']))
            row('format ' + name + ': clear, layer, store', one, '(a layer more %.2f)' % ((five - one) / 4))
        if h != 1080:
            target(1920, 1080, 0x8058, False)
            gl.glViewport(0, 0, 1920, 1080)
            gl.glActiveTexture(0x84C0)
            old = I()
            gl.glGetIntegerv(0x8069, C.byref(old))
            gl.glBindTexture(0x0DE1, pic)
            row('enlarged to 1080p by a draw', timed(lambda: layers(1, enlarge)))
            gl.glBindTexture(0x0DE1, old.value)
            gl.glActiveTexture(0x84C0 + 15)
    e = gl.glGetError()
    print('V3DBENCH_PASS' if e == 0 else 'V3DBENCH_FAIL gl error %#x' % e)

if __name__ == '__main__':
    main()
