// Pi: sample every texel of the astcve_gen cases on the TMU (texelFetch into RGBA32F) and
// compare with astcenc's decode (u8 cases: decode-mode RGBA8 views, exact).   astcve CASES.bin   One line per failing case, then a total.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static GLenum fmt(unsigned bw, unsigned bh, unsigned srgb) {
    static const unsigned sz[14][2] = {{4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12}};
    for (int i = 0; i < 14; i++) if (sz[i][0] == bw && sz[i][1] == bh) return (srgb ? 0x93D0 : 0x93B0) + i;
    return 0;
}
int main(int argc, char **argv) {
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(dpy, NULL, NULL); eglBindAPI(EGL_OPENGL_API);
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { puts("no context"); return 2; }
    GLuint color, fbo, vao; glGenTextures(1, &color); glBindTexture(GL_TEXTURE_2D, color);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, 64, 64);
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    glViewport(0, 0, 64, 64); glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    const char *vs = "#version 450\nconst vec2 q[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));\nvoid main(){gl_Position=vec4(q[gl_VertexID],0,1);}\n";
    const char *fs = "#version 450\nuniform sampler2D t; out vec4 c;\nvoid main(){c=texelFetch(t,ivec2(gl_FragCoord.xy),0);}\n";
    GLuint p = glCreateProgram(), s[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
    glShaderSource(s[0], 1, &vs, NULL); glShaderSource(s[1], 1, &fs, NULL);
    for (int i = 0; i < 2; i++) { glCompileShader(s[i]); glAttachShader(p, s[i]); }
    glLinkProgram(p); glUseProgram(p);
    FILE *f = fopen(argv[1], "rb"); unsigned n; if (!f || fread(&n, 4, 1, f) != 1) return 2;
    static float pix[64 * 64 * 4];
    unsigned failed = 0;
    for (unsigned k = 0; k < n; k++) {
        char name[32]; unsigned hd[5];
        fread(name, 32, 1, f); fread(hd, 4, 5, f);
        unsigned bw = hd[0], bh = hd[1], srgb = hd[2] == 1, hdr = hd[2] == 2, u8 = hd[2] == 3, nb = hd[3] * hd[4], w = hd[3] * bw, h = hd[4] * bh;
        unsigned char *blocks = malloc(nb * 16); float *want = malloc(w * h * 16);
        fread(blocks, 16, nb, f); fread(want, 16, w * h, f);
        GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        if (u8) glTexParameteri(GL_TEXTURE_2D, 0x8F69 /* GL_TEXTURE_ASTC_DECODE_PRECISION_EXT */, GL_RGBA8);
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, fmt(bw, bh, srgb), w, h, 0, nb * 16, blocks);
        GLenum err = glGetError();
        glDrawArrays(GL_TRIANGLES, 0, 3); glFinish();
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_FLOAT, pix);
        const float tol = u8 ? 0.45f / 255 /* the same unorm8 value (the TMU returns it as FP16) */ : srgb ? 2.0f / 255 : 1.0f / 255 + 1e-4f;
        float gmax = 0;
        float maxerr = 0; int first = -1, nbad = 0, badblock[4] = {0};
        for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) for (int c = 0; c < 4; c++) {
            float g = pix[(y * 64 + x) * 4 + c], wv = want[(y * w + x) * 4 + c];
            if (g > gmax) gmax = g;
            float e = fabsf(g - wv); if (hdr) e = e / fmaxf(1.0f, fabsf(wv)) * (1.0f / 255) / 0.002f; /* 0.2% relative */
            if (e > maxerr) maxerr = e;
            if (e > tol) { nbad++; badblock[(y / bh) * hd[3] + x / bw] = 1; if (first < 0) first = (y * 64 + x) * 4; }
        }
        if (nbad || err) {
            failed++;
            unsigned x = (first / 4) % 64, y = (first / 4) / 64;
            printf("FAIL %s gmax=%.4f err=0x%x bad=%d blocks(ve,n,n,ve)=%d%d%d%d maxerr=%.4f first(%u,%u) got=%.4f,%.4f,%.4f,%.4f want=%.4f,%.4f,%.4f,%.4f\n",
                   name, gmax, err, nbad, badblock[0], badblock[1], badblock[2], badblock[3], maxerr, x, y,
                   pix[first], pix[first + 1], pix[first + 2], pix[first + 3],
                   want[(y * w + x) * 4], want[(y * w + x) * 4 + 1], want[(y * w + x) * 4 + 2], want[(y * w + x) * 4 + 3]);
        }
        glDeleteTextures(1, &tex); free(blocks); free(want);
    }
    printf("ASTCVE cases=%u failed=%u\n", n, failed);
    return failed != 0;
}
