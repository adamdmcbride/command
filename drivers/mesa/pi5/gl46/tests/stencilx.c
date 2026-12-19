// stencilx: DEBUG 9006 hardware experiment. Does a TLB write with the stencil specifier set
// the stored stencil value (ARB_shader_stencil_export)? FS writes gl_FragStencilRefARB=0x37
// with stencil func ALWAYS ref 0x11 and op REPLACE; reads the stored stencil back two ways:
// gl_LastFragStencilARM (0066) and a stencil EQUAL test. Prints one line.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <string.h>
#define W 32
#define H 32
static GLuint sh(GLenum t, const char *s)
{
    GLuint o = glCreateShader(t); glShaderSource(o, 1, &s, NULL); glCompileShader(o);
    GLint ok; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[2048]; glGetShaderInfoLog(o, sizeof l, NULL, l); printf("COMPILE_FAIL %s\n", l); return 0; }
    return o;
}
static GLuint prog(const char *fs)
{
    static const char *vs = "#version 450\nconst vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
                            "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    GLuint p = glCreateProgram(), a = sh(GL_VERTEX_SHADER, vs), b = sh(GL_FRAGMENT_SHADER, fs);
    if (!a || !b) return 0;
    glAttachShader(p, a); glAttachShader(p, b); glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}
int main(void)
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL); eglBindAPI(EGL_OPENGL_API);
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("STENCILX no context\n"); return 2; }
    GLuint fb, col, rb;
    glGenTextures(1, &col); glBindTexture(GL_TEXTURE_2D, col); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, W, H);
    glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glViewport(0, 0, W, H);
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    GLuint wr = prog("#version 450\n#extension GL_ARB_shader_stencil_export : require\nout vec4 o;\n"
                     "void main() { gl_FragStencilRefARB = 0x37; o = vec4(0); }\n");
    GLuint rd = prog("#version 450\n#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require\nout vec4 o;\n"
                     "void main() { o = vec4(float(gl_LastFragStencilARM), 0, 0, 1); }\n");
    GLuint one = prog("#version 450\nout vec4 o;\nvoid main() { o = vec4(0, 1, 0, 1); }\n");
    if (!wr || !rd || !one) { printf("STENCILX programs wr=%u rd=%u one=%u\n", wr, rd, one); return 3; }
    glClearColor(0, 0, 0, 0); glClearStencil(0); glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 0x11, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glUseProgram(wr); glDrawArrays(GL_TRIANGLES, 0, 3);
    unsigned char sv0 = 0xee, sv1 = 0xee;
    glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &sv0);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glUseProgram(rd); glDrawArrays(GL_TRIANGLES, 0, 3);
    float px[4]; glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_FLOAT, px);
    glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &sv1);
    int eq[2];
    for (int k = 0; k < 2; k++) {
        glClear(GL_COLOR_BUFFER_BIT);
        glStencilFunc(GL_EQUAL, k ? 0x11 : 0x37, 0xff);
        glUseProgram(one); glDrawArrays(GL_TRIANGLES, 0, 3);
        static float all[W * H * 4]; glReadPixels(0, 0, W, H, GL_RGBA, GL_FLOAT, all);
        eq[k] = 0; for (int i = 0; i < W * H; i++) eq[k] += all[i * 4 + 1] > 0.5f;
    }
    printf("STENCILX fetched=%.0f readpixels=%u,%u (0x37=55 export works, 0x11=17 ignored) equal55=%d equal17=%d of %d err=0x%x\n",
           px[0], sv0, sv1, eq[0], eq[1], W * H, glGetError());
    return 0;
}
