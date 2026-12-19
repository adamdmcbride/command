// stencilx3: what V3D stores when the fragment shader writes gl_FragStencilRefARB through the TLB
// (0068) and the hardware stencil test is ALWAYS: every op, zpass and zfail, write masks 0xff and
// 0x0f. Stored 0x37, exported 0x5a, API ref 0x21. Prints the stored value and the GL answer.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#define N 16
static GLuint sh(GLenum t, const char *s) { GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, NULL); glCompileShader(h); return h; }
static int op(GLenum o, int s, int r) {
    switch (o) { case GL_ZERO: return 0; case GL_REPLACE: return r; case GL_INCR: return s < 255 ? s + 1 : 255;
    case GL_DECR: return s ? s - 1 : 0; case GL_INVERT: return ~s & 255; case GL_INCR_WRAP: return (s + 1) & 255;
    case GL_DECR_WRAP: return (s - 1) & 255; default: return s; } }
int main(void)
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL); eglBindAPI(EGL_OPENGL_API);
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { puts("SX3 no context"); return 2; }
    printf("SX3 %s\n", glGetString(GL_RENDERER));
    const char *vs = "#version 450\nconst vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));void main(){gl_Position=vec4(p[gl_VertexID],0.5,1);}\n";
    const char *fs[2] = {"#version 450\n#extension GL_ARB_shader_stencil_export : require\nout vec4 c;void main(){gl_FragStencilRefARB=0x5a;c=vec4(0,1,0,1);}\n",
                         "#version 450\nout vec4 c;void main(){c=vec4(0,1,0,1);}\n"};
    GLuint pr[2];
    for (int k = 0; k < 2; k++) { pr[k] = glCreateProgram(); glAttachShader(pr[k], sh(GL_VERTEX_SHADER, vs)); glAttachShader(pr[k], sh(GL_FRAGMENT_SHADER, fs[k])); glLinkProgram(pr[k]); }
    GLuint fb, rb[2], vao; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glGenRenderbuffers(2, rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[0]); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, N, N);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[0]);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[1]); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, N, N);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb[1]);
    glViewport(0, 0, N, N); glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glEnable(GL_STENCIL_TEST); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
    static const GLenum ops[8] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
    static const char *on[8] = {"KEEP", "ZERO", "REPLACE", "INCR", "DECR", "INVERT", "INCR_WRAP", "DECR_WRAP"};
    int bad[2] = {0, 0};
    for (int k = 0; k < 2; k++) for (int zf = 0; zf < 2; zf++) for (int m = 0; m < 2; m++) for (int o = 0; o < 8; o++) {
        int wm = m ? 0x0f : 0xff, ref = k ? 0x21 : 0x5a;
        glStencilMask(0xff); glClearStencil(0x37); glClearDepth(zf ? 0.0 : 1.0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glStencilFunc(GL_ALWAYS, 0x21, 0xff); glStencilMask(wm);
        glStencilOp(GL_KEEP, zf ? ops[o] : GL_KEEP, zf ? GL_KEEP : ops[o]);
        glUseProgram(pr[k]); glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char s = 0xee; glReadPixels(N / 2, N / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &s);
        int want = (0x37 & ~wm) | (op(ops[o], 0x37, ref) & wm);
        bad[k] += s != want;
        printf("SX3 %s %s %-9s wm 0x%02x: stored 0x%02x want 0x%02x %s\n", k ? "api   " : "export", zf ? "zfail" : "zpass", on[o], wm, s, want, s == want ? "ok" : "WRONG");
    }
    printf("SX3 END export wrong=%d/32 api wrong=%d/32 err=0x%x\n", bad[0], bad[1], glGetError());
    return 0;
}
