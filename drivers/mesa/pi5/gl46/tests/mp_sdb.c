// mp_sdb: GLSL ES mediump fragment shaders for the V3D_MEDIUMP16 experiment. Prints shader-db
// counts (KHR_debug) and writes each shader's 64x64 RGBA8 output to OUTDIR/NAME.rgba, to compare
// a 16-bit run against a 32-bit one.   mp_sdb OUTDIR
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <stdio.h>
#define N 64
static const char *vs = "#version 310 es\nout mediump vec2 uv;\nvoid main(){vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
                        "uv=p[gl_VertexID]*0.5+0.5;gl_Position=vec4(p[gl_VertexID],0,1);}\n";
#define HDR "#version 310 es\nprecision mediump float;\nin vec2 uv; out vec4 o;\nuniform sampler2D t;\n"
static const struct { const char *name, *fs; } S[] = {
    {"light", HDR "void main(){vec3 n=normalize(vec3(uv*2.0-1.0,0.6)); vec3 l=normalize(vec3(0.3,0.5,0.8));"
              "vec3 v=vec3(0,0,1); vec3 h=normalize(l+v); float d=max(dot(n,l),0.0); float s=pow(max(dot(n,h),0.0),32.0);"
              "vec3 c=vec3(0.8,0.6,0.4)*d+vec3(s); o=vec4(c,1.0);}\n"},
    {"blur", HDR "void main(){vec4 a=vec4(0); float w[5]=float[](0.06,0.24,0.4,0.24,0.06);"
             "for(int i=0;i<5;i++) for(int j=0;j<5;j++) a+=w[i]*w[j]*texture(t,uv+vec2(i-2,j-2)/64.0); o=a;}\n"},
    {"grade", HDR "void main(){vec3 c=texture(t,uv).rgb; c=c*1.2-0.05; c=mix(vec3(dot(c,vec3(0.299,0.587,0.114))),c,1.3);"
              "c=clamp(c,0.0,1.0); c=c*c*(3.0-2.0*c); c=pow(c,vec3(1.0/2.2)); o=vec4(c,1.0);}\n"},
    {"loop", HDR "void main(){vec2 z=uv*2.0-1.0; vec3 c=vec3(0); for(int i=0;i<8;i++){z=vec2(z.x*z.x-z.y*z.y,2.0*z.x*z.y)*0.9+uv*0.3;"
             "c+=vec3(abs(z),length(z))*0.1;} o=vec4(fract(c),1.0);}\n"},
    {"pack", HDR "void main(){vec4 a=texture(t,uv), b=texture(t,uv.yx); vec4 m=a*b+a*0.5-b*0.25; m=max(m,vec4(0.1))*min(a+b,vec4(0.9));"
             "o=vec4(m.rgb/(m.a+0.5),1.0);}\n"},
};
static void GL_APIENTRY cb(GLenum s, GLenum ty, GLuint id, GLenum sv, GLsizei l, const GLchar *m, const void *u)
{ (void)s; (void)ty; (void)id; (void)sv; (void)l; printf("  %s: %s\n", (const char *)u, m); }
int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL); eglBindAPI(EGL_OPENGL_ES_API);
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { puts("MPSDB no context"); return 2; }
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    static unsigned char tex[N * N * 4];
    for (int i = 0; i < N * N; i++) { tex[i*4] = (i * 7) & 255; tex[i*4+1] = (i * 13 + 40) & 255; tex[i*4+2] = (i / N * 4) & 255; tex[i*4+3] = 200; }
    GLuint t, rt, f, vao; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glGenTextures(1, &rt); glBindTexture(GL_TEXTURE_2D, rt); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, N, N);
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0); glViewport(0, 0, N, N);
    glGenVertexArrays(1, &vao); glBindVertexArray(vao); glBindTexture(GL_TEXTURE_2D, t);
    for (unsigned k = 0; k < sizeof S / sizeof S[0]; k++) {
        glDebugMessageCallback(cb, S[k].name);
        GLuint sh[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)}, p = glCreateProgram();
        glShaderSource(sh[0], 1, &vs, NULL); glShaderSource(sh[1], 1, &S[k].fs, NULL);
        int ok = 1;
        for (int i = 0; i < 2; i++) { glCompileShader(sh[i]); GLint st; glGetShaderiv(sh[i], GL_COMPILE_STATUS, &st);
            if (!st) { char l[1024]; glGetShaderInfoLog(sh[i], sizeof l, NULL, l); printf("MPSDB %s compile FAIL %s\n", S[k].name, l); ok = 0; }
            glAttachShader(p, sh[i]); }
        if (!ok) continue;
        glLinkProgram(p); glUseProgram(p); glDrawArrays(GL_TRIANGLES, 0, 3);
        static unsigned char px[N * N * 4]; glReadPixels(0, 0, N, N, GL_RGBA, GL_UNSIGNED_BYTE, px);
        char fn[512]; snprintf(fn, sizeof fn, "%s/%s.rgba", out, S[k].name);
        FILE *fp = fopen(fn, "wb"); if (fp) { fwrite(px, 1, sizeof px, fp); fclose(fp); }
        printf("MPSDB %s drawn err=0x%x\n", S[k].name, glGetError());
    }
    return 0;
}
