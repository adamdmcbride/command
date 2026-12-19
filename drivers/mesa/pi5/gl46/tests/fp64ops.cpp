// fp64ops: one fragment shader per double-precision operation, compiled and drawn once, so
// V3D_DEBUG=shaderdb reports the size of each soft-fp64 lowering (and the time of each compile).
//   V3D_DEBUG=shaderdb fp64ops 2>&1 | grep -E '^FP64OPS|SHADER-DB.*FRAGMENT'
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <chrono>
#include <cstdio>
#include <string>

static const char *vs = "#version 400 core\nvoid main(){vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
                        "gl_Position=vec4(p[gl_VertexID],0,1);}\n";
static const struct { const char *name, *expr; } ops[] = {
    {"add", "a + b"}, {"sub", "a - b"}, {"mul", "a * b"}, {"div", "a / b"}, {"rcp", "1.0LF / a"},
    {"fma", "fma(a, b, c)"}, {"sqrt", "sqrt(a)"}, {"rsq", "inversesqrt(a)"}, {"floor", "floor(a)"},
    {"fract", "fract(a)"}, {"trunc", "trunc(a)"}, {"round", "roundEven(a)"}, {"min", "min(a, b)"},
    {"abs", "abs(a)"}, {"lt", "a < b ? 1.0LF : 0.0LF"}, {"eq", "a == b ? 1.0LF : 0.0LF"},
    {"d2f", "double(float(a))"}, {"f2d", "double(f)"}, {"d2i", "double(int(a))"}, {"i2d", "double(i)"},
};

int main()
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    eglInitialize(d, nullptr, nullptr);
    eglBindAPI(EGL_OPENGL_API);
    const EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 0,
                         EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { std::puts("FP64OPS no context"); return 2; }
    GLuint rt, f, vao;
    glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 8, 8);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    glViewport(0, 0, 8, 8);
    glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    for (const auto &op : ops) {
        std::string fs = std::string("#version 400 core\nuniform double a, b, c; uniform float f; uniform int i;\n"
                                     "out vec4 o; void main(){ double r = ") + op.expr + "; o = vec4(float(r)); }\n";
        const char *src[2] = {vs, fs.c_str()};
        GLuint p = glCreateProgram();
        for (int s = 0; s < 2; s++) {
            GLuint sh = glCreateShader(s ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
            glShaderSource(sh, 1, &src[s], nullptr); glCompileShader(sh);
            GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
            if (!ok) { char l[1024]; glGetShaderInfoLog(sh, sizeof l, nullptr, l); std::printf("FP64OPS %s FAIL %s\n", op.name, l); }
            glAttachShader(p, sh);
        }
        glLinkProgram(p); glUseProgram(p);
        auto t0 = std::chrono::steady_clock::now();
        glDrawArrays(GL_TRIANGLES, 0, 3); glFinish();
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::fprintf(stderr, "FP64OPS %s first_draw_ms=%.1f err=0x%x\n", op.name, ms, glGetError());
    }
    return 0;
}
