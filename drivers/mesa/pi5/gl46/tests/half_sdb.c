// half_sdb: compile two fragment shaders for V3D_DEBUG=shaderdb instruction counts: an explicit
// float16_t one (GL_AMD_gpu_shader_half_float, what 0039 can pair) and a mediump ES one (lowered to
// 16 bits only if the driver enables mediump lowering).
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
static const char *half_fs =
    "#version 450\n#extension GL_AMD_gpu_shader_half_float : require\n"
    "uniform vec4 a, b, c; in vec4 v; out vec4 o;\n"
    "void main() { f16vec4 x = f16vec4(v), y = f16vec4(a), z = f16vec4(b), w = f16vec4(c);\n"
    "  for (int i = 0; i < 4; i++) { x = x * y + z; y = max(y * x, w) - x; z = min(z + y, x) * w; }\n"
    "  o = vec4(x + y + z); }\n";
static const char *mp_fs =
    "#version 310 es\nprecision mediump float;\n"
    "uniform vec4 a, b, c; in vec4 v; out vec4 o;\n"
    "void main() { vec4 x = v, y = a, z = b, w = c;\n"
    "  for (int i = 0; i < 4; i++) { x = x * y + z; y = max(y * x, w) - x; z = min(z + y, x) * w; }\n"
    "  o = x + y + z; }\n";
static void GLAPIENTRY cb(GLenum src, GLenum type, GLuint id, GLenum sev, GLsizei len, const GLchar *msg, const void *u)
{
    (void)src; (void)type; (void)id; (void)sev; (void)len; (void)u;
    printf("DBG %s\n", msg);
}
static void build(const char *name, const char *fs, int es)
{
    const char *vs = es ? "#version 310 es\nin vec4 p; out vec4 v; void main() { v = p; gl_Position = p; }\n"
                        : "#version 450\nin vec4 p; out vec4 v; void main() { v = p; gl_Position = p; }\n";
    GLuint s[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)}, p = glCreateProgram();
    glShaderSource(s[0], 1, &vs, NULL); glShaderSource(s[1], 1, &fs, NULL);
    for (int i = 0; i < 2; i++) {
        glCompileShader(s[i]); GLint ok; glGetShaderiv(s[i], GL_COMPILE_STATUS, &ok);
        if (!ok) { char l[1024]; glGetShaderInfoLog(s[i], sizeof l, NULL, l); printf("HALFSDB %s compile fail %s\n", name, l); return; }
        glAttachShader(p, s[i]);
    }
    glLinkProgram(p); glUseProgram(p);
    GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 16, 16);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0); glViewport(0, 0, 16, 16);
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3); glFinish();
    fprintf(stderr, "HALFSDB-END %s\n", name); printf("HALFSDB %s drawn err=0x%x\n", name, glGetError());
}
int main(void)
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL);
    for (int es = 0; es < 2; es++) {
        eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API);
        EGLint gl[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE, EGL_NONE};
        EGLint gles[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE, EGL_NONE};
        EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, es ? gles : gl);
        eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS); glDebugMessageCallback(cb, NULL);
        build(es ? "mediump" : "float16", es ? mp_fs : half_fs, es);
    }
    return 0;
}
