// SPDX-License-Identifier: MIT
// c++ -std=c++17 -O2 stencil_failure.cpp -o stencil_failure -lEGL -lGL
// --record-only is for the no-device shim. It never reports pixel success.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int W = 16, H = 16, API = 0x5a;
bool record;
unsigned rows, errors, gap;
[[noreturn]] void fail(const char *reason) {
    std::fprintf(stderr, "STENCIL_ERROR %s row=%u gl=%#x egl=%#x\n",
                 reason, rows, glGetError(), eglGetError());
    std::exit(2);
}
GLuint shader(GLenum type, const char *src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        fail(log);
    }
    return s;
}
GLuint program(const char *fs) {
    const char *vs =
        "#version 450 core\n"
        "uniform int cw; flat out int tri;"
        "const vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
        "void main(){vec2 q=p[gl_VertexID%3]; if(cw!=0)q.x=-q.x;"
        "tri=gl_VertexID/3; gl_Position=vec4(q,0.5,1);}";
    const GLuint p = glCreateProgram();
    for (GLuint s : {shader(GL_VERTEX_SHADER, vs), shader(GL_FRAGMENT_SHADER, fs)}) {
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        fail(log);
    }
    return p;
}
GLint location(GLuint p, const char *name) {
    GLint loc = glGetUniformLocation(p, name);
    if (loc < 0) fail(name);
    return loc;
}
bool compare(GLenum func, int r, int s) {
    switch (func) {
    case GL_NEVER: return false;
    case GL_LESS: return r < s;
    case GL_EQUAL: return r == s;
    case GL_LEQUAL: return r <= s;
    case GL_GREATER: return r > s;
    case GL_NOTEQUAL: return r != s;
    case GL_GEQUAL: return r >= s;
    case GL_ALWAYS: return true;
    default: fail("compare");
    }
}
int apply(GLenum op, int r, int s) {
    switch (op) {
    case GL_KEEP: return s;
    case GL_ZERO: return 0;
    case GL_REPLACE: return r;
    case GL_INCR: return s == 255 ? s : s + 1;
    case GL_DECR: return s == 0 ? s : s - 1;
    case GL_INVERT: return s ^ 255;
    case GL_INCR_WRAP: return (s + 1) & 255;
    case GL_DECR_WRAP: return (s + 255) & 255;
    default: fail("operation");
    }
}
void draw(int init, int ref, GLenum func, unsigned vm, unsigned wm,
          GLenum sf, GLenum zf, GLenum zp, bool depth_fail, bool back = false,
          int first = 0, bool reuse = false) {
    if (!reuse) glStencilMask(0xff);
    glClearStencil(init);
    glClearDepth(depth_fail ? 0.0 : 1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!reuse) {
        const bool two_sided = rows >= 480;
        if (two_sided) {
            glStencilFunc(GL_NEVER, 0x26, 255);
            glStencilOp(GL_ZERO, GL_ZERO, GL_ZERO);
        }
        const GLenum face = !two_sided ? GL_FRONT_AND_BACK : back ? GL_BACK : GL_FRONT;
        glStencilFuncSeparate(face, func, API, vm);
        glStencilMaskSeparate(face, wm);
        glStencilOpSeparate(face, sf, zf, zp);
    }
    if (record) std::fprintf(stderr, "STENCIL_DRAW %u\n", rows+1);
    glDrawArrays(GL_TRIANGLES, first, 3);
    if (record) std::fprintf(stderr, "STENCIL_END %u\n", rows+1);
    ++rows;
    const int r = static_cast<unsigned>(ref) & 255;
    const bool pass = compare(func, r & vm, init & vm);
    if (rows <= 480 && pass && depth_fail && zf == GL_REPLACE) ++gap;
    const int expected = (init & ~wm) |
        (apply(!pass ? sf : depth_fail ? zf : zp, r, init) & wm);
    const int green = pass && !depth_fail ? 255 : 0;
    if (glGetError() != GL_NO_ERROR) fail("draw");
    if (record) return;
    std::array<GLubyte, W * H> stencil{};
    std::array<GLubyte, W * H * 4> color{};
    glReadPixels(0, 0, W, H, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, stencil.data());
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
    if (glGetError() != GL_NO_ERROR) fail("read");
    for (unsigned i = 0; i < stencil.size(); ++i) {
        if (stencil[i] == expected && color[4*i + 1] == green) continue;
        if (errors++ < 4)
            std::fprintf(stderr, "MISMATCH row=%u xy=%u,%u ref=%d stored=%d got=%u/%u want=%d/%d\n",
                         rows, i % W, i / W, ref, init, unsigned(stencil[i]),
                         unsigned(color[4*i+1]), expected, green);
        break;
    }
}
}

int main(int argc, char **argv) {
    record = argc == 2 && !std::strcmp(argv[1], "--record-only");
    if (argc != 1 && !record) return 2;
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
                                         EGL_DEFAULT_DISPLAY, nullptr);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr) ||
        !eglBindAPI(EGL_OPENGL_API)) fail("initialize");
    const EGLint attr[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLContext ctx = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        fail("context");
    std::printf("STENCIL renderer=%s version=%s\n", glGetString(GL_RENDERER),
                glGetString(GL_VERSION));
    GLuint fb, rb[2], vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glGenRenderbuffers(2, rb);
    for (int i = 0; i != 2; ++i) {
        glBindRenderbuffer(GL_RENDERBUFFER, rb[i]);
        glRenderbufferStorage(GL_RENDERBUFFER, i ? GL_DEPTH24_STENCIL8 : GL_RGBA8, W, H);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, i ? GL_DEPTH_STENCIL_ATTACHMENT :
                                   GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[i]);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        fail("framebuffer");
    glViewport(0, 0, W, H);
    glEnable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    const GLuint p = program(
        "#version 450 core\n#extension GL_ARB_shader_stencil_export : require\n"
        "uniform int v; uniform int prim; flat in int tri; out vec4 c;"
        "void main(){gl_FragStencilRefARB=prim==1?gl_PrimitiveID:prim==2?tri:v;"
        "c=vec4(0,1,0,1);}");
    glUseProgram(p);
    const GLint v = location(p, "v"), prim = location(p, "prim"), cw = location(p, "cw");
    const GLenum funcs[] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER,
                            GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
    const GLenum ops[] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT,
                          GL_INCR_WRAP, GL_DECR_WRAP};
    const int stored[] = {16, 55, 128}, refs[] = {16, 55, 128, 300, -5};
    for (int z = 0; z < 2; ++z)
    for (int f = 0; f < 8; ++f)
    for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 5; ++j)
    for (int m = 0; m < 2; ++m) {
        const GLenum op = ops[(f+i+j+m)%8];
        glUniform1i(v, refs[j]);
        draw(stored[i], refs[j], funcs[f], m ? 15 : 255, (i+j)&1 ? 15 : 255,
             GL_KEEP, z ? op : GL_KEEP, z ? GL_KEEP : op, z);
    }
    if (gap != 19 || rows != 480) fail("matrix");
    for (int back : {0, 1}) {
        glUniform1i(cw, back);
        for (int r : refs) {
            glUniform1i(v, r);
            draw(55, r, GL_NEVER, 255, 0x5f, GL_REPLACE, GL_KEEP, GL_KEEP, false, back);
            draw(55, r, GL_EQUAL, 255, 0x5f, GL_INVERT, GL_KEEP, GL_INCR, false, back);
        }
        // Changing only the selector must restore the varying route. gl_VertexID/3
        // is 7 for the triangle starting at vertex 21, and gl_PrimitiveID is 0.
        bool reuse = false;
        for (int mode : {0, 2, 1, 0}) {
            glUniform1i(prim, mode);
            glUniform1i(v, 123);
            draw(55, mode == 0 ? 123 : mode == 1 ? 0 : 7, GL_ALWAYS, 255, 255,
                 GL_KEEP, GL_REPLACE, GL_REPLACE, false, back, 21, reuse);
            reuse = true;
        }
        for (int r : refs) {
            glUniform1i(v, r);
            draw(55, r, GL_ALWAYS, 255, 255, GL_KEEP, GL_REPLACE, GL_REPLACE,
                 true, back, 21, true);
        }
    }
    glUseProgram(program("#version 450 core\nout vec4 c;void main(){c=vec4(0,1,0,1);}"));
    draw(55, API, GL_ALWAYS, 255, 255, GL_KEEP, GL_REPLACE, GL_KEEP, true);
    glFinish();
    if (glGetError() != GL_NO_ERROR || rows != 519) fail("finish");
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) ||
        !eglDestroyContext(d, ctx) || !eglTerminate(d)) return 2;
    std::printf("STENCIL mode=%s rows=%u zfail_replace=%u checked_pixels=%u bad_rows=%u\n",
                record ? "record-only" : "pixels", rows, gap, record ? 0u : rows*W*H, errors);
    return errors ? 1 : 0;
}
