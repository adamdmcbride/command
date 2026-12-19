// glcaps: print what a private Mesa build reports, for each desktop core
// version 4.6..4.0, compatibility 4.6..3.0, ES 3.2 and EGL, through EGL surfaceless. No window, no GPU
// work beyond context creation. Output is line-oriented and stable so that
// two builds can be compared with diff.
//   glcaps            all requests
//   glcaps 46         only GL 4.6 core (exit 1 if refused)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static EGLDisplay dpy;

/* es: 0 core, 1 ES, 2 compatibility */
static EGLContext make(int es, int major, int minor)
{
    if (!eglBindAPI(es == 1 ? EGL_OPENGL_ES_API : EGL_OPENGL_API))
        return EGL_NO_CONTEXT;
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor,
                     es == 1 ? EGL_NONE : EGL_CONTEXT_OPENGL_PROFILE_MASK,
                     es == 2 ? EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT :
                               EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    return eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
}

static void limits(const char *tag)
{
    static const struct { GLenum e; const char *n; int count; } L[] = {
        {GL_MAX_TEXTURE_SIZE, "MAX_TEXTURE_SIZE", 1},
        {GL_MAX_RENDERBUFFER_SIZE, "MAX_RENDERBUFFER_SIZE", 1},
        {GL_MAX_CUBE_MAP_TEXTURE_SIZE, "MAX_CUBE_MAP_TEXTURE_SIZE", 1},
        {GL_MAX_RECTANGLE_TEXTURE_SIZE, "MAX_RECTANGLE_TEXTURE_SIZE", 1},
        {GL_MAX_3D_TEXTURE_SIZE, "MAX_3D_TEXTURE_SIZE", 1},
        {GL_MAX_ARRAY_TEXTURE_LAYERS, "MAX_ARRAY_TEXTURE_LAYERS", 1},
        {GL_MAX_VIEWPORT_DIMS, "MAX_VIEWPORT_DIMS", 2},
        {GL_MAX_FRAMEBUFFER_WIDTH, "MAX_FRAMEBUFFER_WIDTH", 1},
        {GL_MAX_FRAMEBUFFER_HEIGHT, "MAX_FRAMEBUFFER_HEIGHT", 1},
        {GL_MAX_FRAMEBUFFER_LAYERS, "MAX_FRAMEBUFFER_LAYERS", 1},
        {GL_MAX_VIEWPORTS, "MAX_VIEWPORTS", 1},
        {GL_MAX_CLIP_DISTANCES, "MAX_CLIP_DISTANCES", 1},
        {0x82F9 /* GL_MAX_CULL_DISTANCES */, "MAX_CULL_DISTANCES", 1},
        {0x82FA /* GL_MAX_COMBINED_CLIP_AND_CULL_DISTANCES */, "MAX_COMBINED_CLIP_AND_CULL_DISTANCES", 1},
        {GL_MAX_VERTEX_UNIFORM_BLOCKS, "MAX_VERTEX_UNIFORM_BLOCKS", 1},
        {GL_MAX_VERTEX_ATTRIB_STRIDE, "MAX_VERTEX_ATTRIB_STRIDE", 1},
        {GL_MAX_SAMPLES, "MAX_SAMPLES", 1},
        {GL_MAX_TEXTURE_MAX_ANISOTROPY, "MAX_TEXTURE_MAX_ANISOTROPY", 1},
        {GL_MAX_TRANSFORM_FEEDBACK_BUFFERS, "MAX_TRANSFORM_FEEDBACK_BUFFERS", 1},
        {GL_MAX_VERTEX_STREAMS, "MAX_VERTEX_STREAMS", 1},
        {GL_NUM_PROGRAM_BINARY_FORMATS, "NUM_PROGRAM_BINARY_FORMATS", 1},
        {GL_NUM_SHADER_BINARY_FORMATS, "NUM_SHADER_BINARY_FORMATS", 1},
        {0x9554 /* GL_NUM_SPIR_V_EXTENSIONS */, "NUM_SPIR_V_EXTENSIONS", 1},
        {GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, "MAX_COMPUTE_SHARED_MEMORY_SIZE", 1},
        {GL_MAX_SUBROUTINES, "MAX_SUBROUTINES", 1},
    };
    for (unsigned i = 0; i < sizeof(L) / sizeof(L[0]); i++) {
        GLint v[2] = {-1, -1};
        while (glGetError()) ;
        glGetIntegerv(L[i].e, v);
        if (glGetError()) continue;
        if (L[i].count == 2)
            printf("LIMIT %s %s %d %d\n", tag, L[i].n, v[0], v[1]);
        else
            printf("LIMIT %s %s %d\n", tag, L[i].n, v[0]);
    }
}

static int probe(int es, int major, int minor, int full)
{
    char tag[16];
    snprintf(tag, sizeof tag, "%s%d%d", es == 1 ? "ES" : es == 2 ? "COMPAT" : "GL", major, minor);
    EGLContext c = make(es, major, minor);
    if (c == EGL_NO_CONTEXT) {
        printf("REQUEST %s rejected 0x%x\n", tag, eglGetError());
        return 0;
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
    printf("REQUEST %s accepted\n", tag);
    printf("VERSION %s %s\n", tag, (const char *)glGetString(GL_VERSION));
    printf("GLSL %s %s\n", tag, (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    if (full) {
        printf("RENDERER %s %s\n", tag, (const char *)glGetString(GL_RENDERER));
        limits(tag);
        PFNGLGETSTRINGIPROC gsi = (PFNGLGETSTRINGIPROC)eglGetProcAddress("glGetStringi");
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        printf("EXTCOUNT %s %d\n", tag, n);
        for (GLint i = 0; i < n; i++)
            printf("EXT %s %s\n", tag, (const char *)gsi(GL_EXTENSIONS, i));
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, c);
    return 1;
}

int main(int argc, char **argv)
{
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    dpy = gpd ? gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
    EGLint maj, min;
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &maj, &min)) {
        printf("EGL init failed 0x%x\n", eglGetError());
        return 2;
    }
    printf("EGL %d.%d\n", maj, min);
    if (argc > 1) {
        int v = atoi(argv[1]);
        return probe(0, v / 10, v % 10, 1) ? 0 : 1;
    }
    int full_done = 0;
    for (int v = 46; v >= 40; v--) {
        int ok = probe(0, v / 10, v % 10, 0);
        if (ok && !full_done)
            full_done = probe(0, v / 10, v % 10, 1);
    }
    full_done = 0;
    static const int compat[] = {46, 45, 44, 43, 42, 41, 40, 33, 32, 31, 30};
    for (unsigned i = 0; i < sizeof compat / sizeof compat[0]; i++) {
        int v = compat[i];
        int ok = probe(2, v / 10, v % 10, 0);
        if (ok && !full_done)
            full_done = probe(2, v / 10, v % 10, 1);
    }
    probe(1, 3, 2, 1);
    const char *e = eglQueryString(dpy, EGL_EXTENSIONS);
    for (const char *p = e; p && *p;) {
        const char *q = strchr(p, ' ');
        int n = q ? (int)(q - p) : (int)strlen(p);
        if (n)
            printf("EXT EGL %.*s\n", n, p);
        p += n + (q != NULL);
    }
    eglTerminate(dpy);
    return 0;
}
