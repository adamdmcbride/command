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
#include <cstdint>
#include <string>

namespace {
constexpr int W = 16, H = 16, API = 0x5a;
bool record;
unsigned rows, errors;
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
constexpr Pair args[] = {
    {255, 1}, {0, 1}, {-1, 88}, {-7, -15}, {INT32_MAX, 2},
    {INT32_MIN, 35}, {1, INT32_MIN}, {0x12345678, -0x23456789}
};
// Legal GLSL counts including both boundaries. The last two distinguish
// logical right shifts from arithmetic shifts in the stencil byte.
constexpr Pair shifts[] = {
    {-1, 0}, {-7, 1}, {0x12345679, 7}, {-0x23456789, 8},
    {0x12345678, 16}, {INT32_MIN, 24}, {-1, 25}, {INT32_MIN + 1, 31}
};
// Both orders across the sign boundary, two negatives, equality and a
// pair with identical low bytes despite different signs (300 and -212).
constexpr Pair ordered[] = {
    {INT32_MIN, INT32_MAX}, {INT32_MAX, INT32_MIN + 3}, {-1, 1024}, {512, -37},
    {-1234, -1235}, {42, 42}, {300, -212}, {-287, -94}
};
// Exercise both sides of each unsigned clamp bound and exact equality.
constexpr Pair bounds[] = {
    {0, 37}, {4, 37}, {5, 37}, {6, 37},
    {INT32_MIN + 378, 37}, {INT32_MIN + 379, 37}, {INT32_MIN + 380, 37}, {-1, 37}
};
// Both x and x^y avoid INT_MIN. Keep the counts valid when y is a shift.
constexpr Pair magnitudes[] = {
    {0, 0}, {-1, 1}, {-0x12345679, 7}, {0x12345679, 8},
    {-0x23456789, 16}, {INT32_MIN + 1, 24}, {INT32_MAX, 25}, {-31, 31}
};

unsigned reference(int expression, Pair p) {
    const uint32_t a = uint32_t(p.a), b = uint32_t(p.b);
    if (expression == 0) return (a + b) & 255u;
    if (expression == 1) return (a - b) & 255u;
    if (expression == 2) return (((a + b) & 0xedu) ^ 0x5au) | 0x10u;
    if (expression == 6 || expression == 9) {
        const bool less = expression == 6 ? p.a < p.b : a < b;
        return (less ? a ^ 0x53u : b ^ 0xb6u) & 255u;
    }
    if (expression == 7 || expression == 10) {
        const bool less = expression == 7 ? p.a < p.b : a < b;
        const uint32_t lo = less ? a : b;
        const uint32_t hi = less ? b : a;
        return (lo ^ (hi >> 9)) & 255u;
    }
    if (expression == 11) {
        const uint32_t bounded = a < 5u ? 5u : a > 0x8000017bu ? 0x8000017bu : a;
        return (bounded ^ b) & 255u;
    }
    if (expression == 12) return 255u - (a & 255u);
    if (expression == 13) return (255u - (a & 255u)) & (255u - (b & 255u));
    if (expression >= 15 && expression <= 17) {
        const uint32_t word = expression == 16 ? a ^ b : a;
        if (word == 0x80000000u || (expression == 17 && b >= 32))
            fail("absolute operand");
        const int64_t signedWord = word > INT32_MAX ? int64_t(word) - (int64_t(1) << 32)
                                                    : int64_t(word);
        const int64_t divisor = expression == 17 ? int64_t(1) << b : 1;
        return unsigned((std::abs(signedWord) / divisor) % 256);
    }
    if (expression >= 4 && b >= 32) fail("shift count");
    if (expression == 14) {
        // Keep every bit until the division has selected the requested byte.
        return unsigned(((UINT32_MAX - uint64_t(a)) / (uint64_t(1) << b)) & 255u);
    }
    if (expression == 5) return (a >> b) & 255u;
    if (expression == 8) {
        // Independent floor division oracle for an arithmetic right shift.
        const int64_t divisor = int64_t(1) << b;
        const int64_t quotient = p.a / divisor - (p.a % divisor < 0);
        return uint32_t(quotient) & 255u;
    }
    // Use a wide intermediate and sample exactly bytes zero and three.
    const uint64_t wide = expression == 3 ? uint64_t(a) * b : uint64_t(a) << b;
    return unsigned((wide ^ (wide >> 24)) & 255u);
}

enum class Route { StencilFail, DepthFail, Pass };
void draw(unsigned referenceByte, bool back, Route route, bool reuse = false) {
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

    if (record) std::fprintf(stderr, "STENCIL_DRAW %u\n", rows + 1);
    glDrawArrays(GL_TRIANGLES, 21, 3);
    if (record) std::fprintf(stderr, "STENCIL_END %u\n", rows + 1);
    ++rows;
    if (glGetError() != GL_NO_ERROR) fail("draw");
    if (record) return;

    std::array<GLubyte, W * H> stencil{};
    std::array<GLubyte, W * H * 4> color{};
    glReadPixels(0, 0, W, H, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, stencil.data());
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
    if (glGetError() != GL_NO_ERROR) fail("read");
    const unsigned green = route == Route::Pass ? 255 : 0;
    for (unsigned i = 0; i < stencil.size(); ++i) {
        const GLubyte *rgba = &color[i * 4];
        if (stencil[i] == referenceByte && !rgba[0] && rgba[1] == green &&
            !rgba[2] && rgba[3] == green) continue;
        if (errors++ < 4)
            std::fprintf(stderr, "MISMATCH row=%u xy=%u,%u stencil=%u expected=%u "
                         "rgba=%u,%u,%u,%u green_alpha=%u\n",
                         rows, i % W, i / W, unsigned(stencil[i]), referenceByte,
                         unsigned(rgba[0]), unsigned(rgba[1]), unsigned(rgba[2]),
                         unsigned(rgba[3]), green);
        break;
    }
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
    if (expression == 2) glUniform3ui(location(p, "bits"), 0xedu, 0x5au, 0x10u);
    if (expression == 11) glUniform3ui(location(p, "bits"), 5u, 0x8000017bu, 0u);
    for (int back : {0, 1}) {
        glUniform1i(cw, back);
        glUniform1i(prim, 0);
        const bool shift = expression == 4 || expression == 5 ||
                           expression == 8 || expression == 14 || expression == 17;
        const auto &cases = expression >= 15 ? magnitudes :
                            expression == 11 ? bounds : shift ? shifts :
                            expression >= 6 ? ordered : args;
        for (const Pair &values : cases) {
            glUniform2i(operands, values.a, values.b);
            const unsigned result = reference(expression, values);
            draw(result, back, Route::StencilFail);
            draw(result, back, Route::DepthFail);
        }
        // At first vertex 21 the flat input is 7. The primitive number
        // restarts at zero for each single-triangle draw.
        const GLint second = shift ? 2 : 13;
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

int main(int argc, char **argv) {
    const bool absolute = argc > 1 && !std::strcmp(argv[1], "--absolute");
    const bool complement = absolute || (argc > 1 && !std::strcmp(argv[1], "--complement"));
    const bool uorder = complement || (argc > 1 && !std::strcmp(argv[1], "--unsigned"));
    const bool selection = uorder || (argc > 1 && !std::strcmp(argv[1], "--select"));
    const bool math = selection || (argc > 1 && !std::strcmp(argv[1], "--math"));
    if (math) { --argc; ++argv; }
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
    run(0, "x+y");
    run(1, "x-y");
    run(2, "(((x+y)&bits.x)^bits.y)|bits.z");
    if (math) {
        run(3, "(x*y)^((x*y)>>24u)");
        run(4, "(x<<y)^((x<<y)>>24u)");
        run(5, "x>>y");
    }
    if (selection) {
        run(6, "int(x)<int(y)?(x^0x53u):(y^0xb6u)");
        run(7, "uint(min(int(x),int(y)))^(uint(max(int(x),int(y)))>>9u)");
        run(8, "int(x)>>y");
    }
    if (uorder) {
        run(9, "x<y?(x^0x53u):(y^0xb6u)");
        run(10, "min(x,y)^(max(x,y)>>9u)");
        run(11, "clamp(x,bits.x,bits.y)^y");
    }
    if (complement) {
        run(12, "~x");
        run(13, "~(x|y)");
        run(14, "(~x)>>y");
    }
    if (absolute) {
        run(15, "abs(int(x))");
        run(16, "abs(int(x^y))");
        run(17, "uint(abs(int(x)))>>y");
    }
    const GLuint plain = program("#version 450 core\nout vec4 c;void main(){c=vec4(0,1,0,1);}");
    glUseProgram(plain);
    draw(API, false, Route::DepthFail);
    glUseProgram(0);
    glDeleteProgram(plain);
    glFinish();
    const unsigned expected = absolute ? 721u : complement ? 601u : uorder ? 481u :
                              selection ? 361u : math ? 241u : 121u;
    if (glGetError() != GL_NO_ERROR || rows != expected)
        fail("finish");
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) ||
        !eglDestroyContext(d, ctx) || !eglTerminate(d)) return 2;
    std::printf("OFFSETS mode=%s rows=%u checked_pixels=%u bad_rows=%u\n",
                record ? "record-only" : "pixels", rows, record ? 0u : rows*W*H, errors);
    return errors ? 1 : 0;
}
