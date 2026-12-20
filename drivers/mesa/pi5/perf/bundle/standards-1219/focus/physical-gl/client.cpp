// SPDX-License-Identifier: MIT
// Private hardware-only subset of the --boolean stencil regression.
#if !defined(DEVICE) || defined(COMMAND_EGL_TRACE_ONLY) || defined(REFERENCE)
#error This test requires the protected V3D hardware build
#endif
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#include "device.hpp"
#include <cstdint>
#include <string>
static_assert(VOTE_STAMPS == 121);
extern bool stage_checkpoint(unsigned, unsigned);

namespace {
constexpr int W = 16, H = 16, API = 0x5a;
unsigned rows, checked;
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

struct Pair { GLint a, b; };
// Both orders across the sign boundary, two negatives, equality and a
// pair with identical low bytes despite different signs (300 and -212).
constexpr Pair ordered[] = {
    {INT32_MIN, INT32_MAX}, {INT32_MAX, INT32_MIN + 3}, {-1, 1024}, {512, -37},
    {-1234, -1235}, {42, 42}, {300, -212}, {-287, -94}
};

unsigned reference(int expression, Pair p) {
    const uint32_t a = uint32_t(p.a), b = uint32_t(p.b);
    if (expression == 15) return p.a < p.b ? 1u : 0u;
    if (expression == 16) return a < b ? 0u : 1u;
    if (expression == 17) return (a + (a == b ? 1u : 0u)) & 255u;
    fail("expression");
}

void checkpoint(unsigned phase) {
    if (!stage_checkpoint(rows, phase)) fail("reset guard");
}

void observe() {
    if (sleep(2) != 0) fail("observation interrupted");
}

enum class Route { StencilFail, DepthFail, Pass };
void draw(unsigned referenceByte, bool back, Route route, bool reuse = false) {
    ++rows;
    checkpoint(0);
    if (rows == 1) observe();
    if (!reuse) glStencilMask(255);
    glClearStencil(55);
    glClearDepth(route == Route::DepthFail ? 0.0 : 1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!reuse) {
        glStencilFunc(GL_NEVER, 38, 255);
        glStencilOp(GL_ZERO, GL_ZERO, GL_ZERO);
        const GLenum face = back ? GL_BACK : GL_FRONT;
        glStencilFuncSeparate(face, route == Route::StencilFail ? GL_NEVER : GL_ALWAYS,
                              API, 255);
        glStencilOpSeparate(face, route == Route::StencilFail ? GL_REPLACE : GL_KEEP,
                            GL_REPLACE, GL_REPLACE);
    }

    glDrawArrays(GL_TRIANGLES, 21, 3);
    glFinish();
    checkpoint(1);
    if (glGetError() != GL_NO_ERROR) fail("draw");
    std::array<GLubyte, W * H> stencil;
    std::array<GLubyte, W * H * 4> color;
    stencil.fill(GLubyte(referenceByte ^ 0xffu));
    color.fill(0x7e);
    glReadPixels(0, 0, W, H, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, stencil.data());
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
    checkpoint(2);
    if (glGetError() != GL_NO_ERROR) fail("read");
    const unsigned green = route == Route::Pass ? 255 : 0;
    for (unsigned i = 0; i < stencil.size(); ++i) {
        const GLubyte *rgba = &color[i * 4];
        if (stencil[i] == referenceByte && !rgba[0] && rgba[1] == green &&
            !rgba[2] && rgba[3] == green) continue;
        std::fprintf(stderr, "MISMATCH row=%u xy=%u,%u stencil=%u expected=%u "
                     "rgba=%u,%u,%u,%u green_alpha=%u\n",
                     rows, i % W, i / W, unsigned(stencil[i]), referenceByte,
                     unsigned(rgba[0]), unsigned(rgba[1]), unsigned(rgba[2]),
                     unsigned(rgba[3]), green);
        std::exit(3);
    }
    checked += W * H;
    if (std::printf("STENCIL_ROW %u face=%s route=%s ref=%u green=%u pixels=256\n",
                    rows, back ? "back" : "front",
                    route == Route::StencilFail ? "sfail" :
                    route == Route::DepthFail ? "zfail" : "pass",
                    unsigned(stencil[0]), unsigned(color[1])) < 0) fail("output");
}

void run(int expression, const char *operation) {
    const std::string fs = std::string(
        "#version 450 core\n#extension GL_ARB_shader_stencil_export : require\n"
        "uniform ivec2 operands; uniform int prim; uniform uvec3 bits;"
        "flat in int tri; out vec4 c;"
        "void main(){uint x=uint(prim==1?gl_PrimitiveID:prim==2?tri:operands.x);"
        "uint y=uint(operands.y); gl_FragStencilRefARB=int(")
        + operation + ");c=vec4(0,1,0,1);}";
    const GLuint p = program(fs.c_str());
    glUseProgram(p);
    const GLint operands = location(p, "operands"), prim = location(p, "prim");
    const GLint cw = location(p, "cw");
    for (int back : {0, 1}) {
        glUniform1i(cw, back);
        glUniform1i(prim, 0);
        for (const Pair &values : ordered) {
            glUniform2i(operands, values.a, values.b);
            const unsigned result = reference(expression, values);
            draw(result, back, Route::StencilFail);
            draw(result, back, Route::DepthFail);
        }
        // At first vertex 21 the flat input is 7. The primitive number
        // restarts at zero for each single-triangle draw.
        const GLint second = 13;
        glUniform2i(operands, 123, second);
        bool reuse = false;
        for (int selector : {0, 2, 1, 0}) {
            glUniform1i(prim, selector);
            const GLint x = selector == 0 ? 123 : selector == 1 ? 0 : 7;
            draw(reference(expression, {x, second}), back, Route::Pass, reuse);
            reuse = true;
        }
    }
    glDeleteProgram(p);
}
}

int main(int argc, char **) {
    if (argc != 1 || std::setvbuf(stdout, nullptr, _IOLBF, 0)) return 2;
    for (const char *name : {"MESA_NO_ERROR", "MESA_SHADER_READ_PATH",
                             "MESA_SHADER_CAPTURE_PATH", "MESA_SHADER_DUMP_PATH",
                             "MESA_GLSL", "MESA_GLTHREAD", "LIBGL_ALWAYS_INDIRECT"})
        headless_v3d::require(!std::getenv(name), name);
    EGLDisplay d = headless_v3d::initialize();
    if (!eglBindAPI(EGL_OPENGL_API)) fail("bind");
    const EGLint attr[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLContext ctx = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        fail("context");
    auto string = [](GLenum key) {
        auto p = reinterpret_cast<const char *>(glGetString(key));
        if (!p) fail("identity");
        return p;
    };
    auto renderer = string(GL_RENDERER), version = string(GL_VERSION);
    auto glsl = string(GL_SHADING_LANGUAGE_VERSION);
    if (std::strcmp(renderer, "V3D 7.1.10.2") || std::strcmp(glsl, "4.60") ||
        std::strcmp(version, "4.6 (Core Profile) Mesa 27.0.0-devel (git-5040b58efe)"))
        fail("wrong driver");
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    bool stencil = false;
    for (GLint i = 0; i < n; ++i) {
        const auto name = reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i));
        if (!name) fail("extensions");
        if (!std::strcmp(name, "GL_ARB_shader_stencil_export")) stencil = true;
    }
    if (!stencil || glGetError() != GL_NO_ERROR) fail("stencil export");
    if (std::printf("STENCIL_CONTEXT %s | %s | GLSL %s\n", renderer, version, glsl) < 0)
        fail("output");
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
    run(15, "int(int(x)<int(y))");
    run(16, "uint(x>=y)");
    run(17, "x+uint(x==y)");
    const GLuint plain = program("#version 450 core\nout vec4 c;void main(){c=vec4(0,1,0,1);}");
    glUseProgram(plain);
    draw(API, false, Route::DepthFail);
    glUseProgram(0);
    glDeleteProgram(plain);
    glDeleteVertexArrays(1, &vao);
    glDeleteFramebuffers(1, &fb);
    glDeleteRenderbuffers(2, rb);
    glFinish();
    checkpoint(3);
    if (glGetError() != GL_NO_ERROR || rows != VOTE_STAMPS || checked != 30976)
        fail("finish");
    observe();
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) ||
        !eglDestroyContext(d, ctx) || !eglTerminate(d)) return 2;
    if (std::printf("STENCIL_PASS rows=%u pixels=%u checkpoints=%u\n",
                    rows, checked, rows * 3 + 1) < 0 || std::fflush(stdout)) return 2;
    return 0;
}
