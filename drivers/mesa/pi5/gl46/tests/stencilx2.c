// stencilx2: DEBUG 9006 hardware probe. With the shader's stencil TLB write, which reference does
// the stencil TEST use? Stored stencil 0x37; func EQUAL with API ref 0x11; the FS exports V.
// Prints, per V, how many of W*H pixels passed (test used 0x37 from V: all; API ref: none) and
// what REPLACE (func ALWAYS, API ref 0x11) stores.   stencilx2 V...
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#define W 32
#define H 32
static GLuint sh(GLenum t, const char *s)
{
    GLuint o = glCreateShader(t); glShaderSource(o, 1, &s, NULL); glCompileShader(o);
    GLint ok; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[2048]; glGetShaderInfoLog(o, sizeof l, NULL, l); printf("COMPILE_FAIL %s\n", l); return 0; }
    return o;
}
int main(int argc, char **argv)
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL); eglBindAPI(EGL_OPENGL_API);
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("STENCILX2 no context\n"); return 2; }
    GLuint fb, col, rb, vao;
    glGenTextures(1, &col); glBindTexture(GL_TEXTURE_2D, col); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glViewport(0, 0, W, H); glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    static const char *vs = "#version 450\nconst vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
                            "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs = "#version 450\n#extension GL_ARB_shader_stencil_export : require\nuniform int v; out vec4 o;\n"
                            "void main() { gl_FragStencilRefARB = v; o = vec4(0, 1, 0, 1); }\n";
    GLuint p = glCreateProgram(), a = sh(GL_VERTEX_SHADER, vs), b = sh(GL_FRAGMENT_SHADER, fs);
    if (!a || !b) return 3;
    glAttachShader(p, a); glAttachShader(p, b); glLinkProgram(p); glUseProgram(p);
    glEnable(GL_STENCIL_TEST);
    for (int i = 1; i < argc; i++) {
        int v = (int)strtol(argv[i], NULL, 0);
        glUniform1i(glGetUniformLocation(p, "v"), v);
        glClearColor(0, 0, 0, 0); glClearStencil(0x37); glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glStencilFunc(GL_EQUAL, 0x11, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        static unsigned char px[W * H * 4]; glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
        int pass = 0; for (int k = 0; k < W * H; k++) pass += px[k * 4 + 1] > 128;
        glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT);
        glStencilFunc(GL_ALWAYS, 0x11, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char s = 0xee; glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &s);
        printf("STENCILX2 v=0x%08x equal-test-pass=%d/%d replace-stored=0x%02x err=0x%x\n", v, pass, W * H, s, glGetError());
    }
    return 0;
}
