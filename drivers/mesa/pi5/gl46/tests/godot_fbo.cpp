// godot_fbo: the render targets Godot 4.8's GLES3 driver makes (drivers/gles3/storage/
// texture_storage.cpp _update_render_target, render_scene_buffers_gles3.cpp, light_storage.cpp,
// rasterizer_scene_gles3.cpp), made the same way, in a desktop core context and in ES 3.1.
// Prints glCheckFramebufferStatus for each, then one verdict line per context.
//   godot_fbo [core40|core33|core33fc|es31]...   (default: all four; core33fc is Godot's GLX context:
//   3.3 core, forward compatible)
#define GL_GLEXT_PROTOTYPES 1
#ifndef GODOT_FBO_NO_MAIN
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
#include <GL/gl.h>
#include <GL/glext.h>
#include <cstdio>
#include <cstring>

namespace {

constexpr int kW = 64, kH = 48;

struct Color {
    const char *name;
    GLenum internal, format, type;
};
// rt->hdr, rt->is_transparent, default (texture_storage.cpp), and the other colour targets Godot
// renders to (sky, SDF, copy effects, backbuffer).
const Color kColors[] = {
    {"RGBA16F/RGBA/FLOAT", GL_RGBA16F, GL_RGBA, GL_FLOAT},
    {"RGBA8/RGBA/UNSIGNED_BYTE", GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE},
    {"RGB10_A2/RGBA/UINT_2_10_10_10_REV", GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV},
    {"RGBA32F/RGBA/FLOAT", GL_RGBA32F, GL_RGBA, GL_FLOAT},
    {"RGBA/RGBA/UNSIGNED_BYTE", GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE},
    {"RG16I/RG_INTEGER/SHORT", GL_RG16I, GL_RG_INTEGER, GL_SHORT},
    {"R8/RED/UNSIGNED_BYTE", GL_R8, GL_RED, GL_UNSIGNED_BYTE},
};

const char *status_name(GLenum s)
{
    switch (s) {
    case GL_FRAMEBUFFER_COMPLETE: return "COMPLETE";
    case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT: return "INCOMPLETE_ATTACHMENT";
    case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "MISSING_ATTACHMENT";
    case GL_FRAMEBUFFER_UNSUPPORTED: return "UNSUPPORTED";
    case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE: return "INCOMPLETE_MULTISAMPLE";
    case GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS: return "INCOMPLETE_LAYER_TARGETS";
    default: return "OTHER";
    }
}

int g_bad = 0, g_checks = 0;

void report(const char *what, GLenum status)
{
    const GLenum err = glGetError();
    g_checks++;
    if (status != GL_FRAMEBUFFER_COMPLETE || err)
        g_bad++;
    std::printf("  %-62s %s (0x%04x) err=0x%x\n", what, status_name(status), status, err);
}

GLuint color_tex(GLenum target, const Color &c, int levels = 1, int layers = 1)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(target, t);
    for (int l = 0; l < levels; l++) {
        const int w = kW >> l ? kW >> l : 1, h = kH >> l ? kH >> l : 1;
        if (target == GL_TEXTURE_2D_ARRAY)
            glTexImage3D(target, l, c.internal, w, h, layers, 0, c.format, c.type, nullptr);
        else if (target == GL_TEXTURE_CUBE_MAP)
            for (int f = 0; f < 6; f++)
                glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, l, c.internal, kW, kW, 0, c.format, c.type, nullptr);
        else
            glTexImage2D(target, l, c.internal, w, h, 0, c.format, c.type, nullptr);
    }
    if (GLenum e = glGetError())
        std::printf("  glTexImage %s level 0..%d: error 0x%x\n", c.name, levels - 1, e);
    // texture->gl_set_filter(NEAREST), gl_set_repeat(DISABLED)
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (levels > 1) {
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
    }
    return t;
}

GLuint depth_tex(GLenum target, GLenum internal, GLenum format, GLenum type, int layers = 1)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(target, t);
    if (target == GL_TEXTURE_2D_ARRAY)
        glTexImage3D(target, 0, internal, kW, kH, layers, 0, format, type, nullptr);
    else
        glTexImage2D(target, 0, internal, kW, kH, 0, format, type, nullptr);
    if (GLenum e = glGetError())
        std::printf("  glTexImage depth 0x%x: error 0x%x\n", internal, e);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

GLuint begin_fbo()
{
    GLuint f;
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    return f;
}

void end_fbo(GLuint f, GLuint a, GLuint b)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &f);
    if (a) glDeleteTextures(1, &a);
    if (b) glDeleteTextures(1, &b);
}

void run_all()
{
    char what[160];
    for (const Color &c : kColors) {
        // Colour alone.
        GLuint f = begin_fbo(), ct = color_tex(GL_TEXTURE_2D, c);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, 0);
        std::snprintf(what, sizeof what, "2D %s", c.name);
        report(what, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        // The render target: colour + DEPTH24_STENCIL8 texture on DEPTH_STENCIL_ATTACHMENT.
        GLuint dt = depth_tex(GL_TEXTURE_2D, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, dt, 0);
        std::snprintf(what, sizeof what, "2D %s + D24S8 tex", c.name);
        report(what, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        end_fbo(f, ct, dt);
    }
    // Depth-only targets (shadow atlases, velocity depth).
    struct D { const char *name; GLenum i, f, t, att; } depths[] = {
        {"DEPTH_COMPONENT24/UNSIGNED_INT", GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_DEPTH_ATTACHMENT},
        {"DEPTH_COMPONENT16/UNSIGNED_SHORT", GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, GL_DEPTH_ATTACHMENT},
        {"DEPTH24_STENCIL8/DEPTH_STENCIL", GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, GL_DEPTH_STENCIL_ATTACHMENT},
    };
    for (const D &d : depths) {
        GLuint f = begin_fbo(), dt = depth_tex(GL_TEXTURE_2D, d.i, d.f, d.t);
        glFramebufferTexture2D(GL_FRAMEBUFFER, d.att, GL_TEXTURE_2D, dt, 0);
        glDrawBuffers(0, nullptr);
        glReadBuffer(GL_NONE);
        std::snprintf(what, sizeof what, "depth only %s", d.name);
        report(what, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        GLenum back = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &back);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        end_fbo(f, dt, 0);
    }
    // Array targets (view_count > 1 without multiview): layer 0 attached.
    {
        const Color &c = kColors[2];
        GLuint f = begin_fbo(), ct = color_tex(GL_TEXTURE_2D_ARRAY, c, 1, 2);
        GLuint dt = depth_tex(GL_TEXTURE_2D_ARRAY, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 2);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, ct, 0, 0);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, dt, 0, 0);
        report("2D array layer 0 RGB10_A2 + D24S8", glCheckFramebufferStatus(GL_FRAMEBUFFER));
        end_fbo(f, ct, dt);
    }
    // Backbuffer with mipmaps: levels 0 and 1 (texture_storage.cpp _create_render_target_backbuffer).
    for (int level = 0; level < 2; level++) {
        GLuint f = begin_fbo(), ct = color_tex(GL_TEXTURE_2D, kColors[2], 4);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ct, level);
        std::snprintf(what, sizeof what, "backbuffer RGB10_A2 4 levels, level %d", level);
        report(what, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        end_fbo(f, ct, 0);
    }
    // Radiance / reflection cube faces (RGB10_A2).
    {
        GLuint f = begin_fbo(), ct = color_tex(GL_TEXTURE_CUBE_MAP, kColors[2]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + 3, ct, 0);
        report("cube face +Y RGB10_A2", glCheckFramebufferStatus(GL_FRAMEBUFFER));
        end_fbo(f, ct, 0);
    }
    {
        GLuint t, f = begin_fbo();
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_CUBE_MAP, t);
        glTexStorage2D(GL_TEXTURE_CUBE_MAP, 3, GL_RGB10_A2, kW, kW);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_Z, t, 1);
        report("cube storage 3 levels RGB10_A2 face +Z level 1", glCheckFramebufferStatus(GL_FRAMEBUFFER));
        end_fbo(f, t, 0);
    }
    // MSAA 3D buffers: renderbuffers.
    for (const Color &c : kColors) {
        if (c.internal == GL_RG16I || c.internal == GL_RGBA)
            continue;
        GLuint f = begin_fbo(), rb[2];
        glGenRenderbuffers(2, rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb[0]);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, c.internal, kW, kH);
        glBindRenderbuffer(GL_RENDERBUFFER, rb[1]);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, kW, kH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[0]);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb[1]);
        std::snprintf(what, sizeof what, "MSAA 4x rb %s + D24S8 rb", c.name);
        report(what, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &f);
        glDeleteRenderbuffers(2, rb);
    }
}

}  // namespace

#ifndef GODOT_FBO_NO_MAIN
int main(int argc, char **argv)
{
    auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (!eglInitialize(dpy, nullptr, nullptr)) {
        std::puts("GODOTFBO no display");
        return 2;
    }
    const char *all[] = {"core40", "core33", "core33fc", "es31"};
    const char **which = argc > 1 ? (const char **)argv + 1 : all;
    const int n = argc > 1 ? argc - 1 : 4;
    int total_bad = 0;
    for (int i = 0; i < n; i++) {
        const bool es = !std::strcmp(which[i], "es31");
        const bool fc = !std::strcmp(which[i], "core33fc");
        const bool v33 = fc || !std::strcmp(which[i], "core33");
        const int major = es ? 3 : (v33 ? 3 : 4);
        const int minor = es ? 1 : (v33 ? 3 : 0);
        eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API);
        EGLint core[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor,
                         EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                         EGL_CONTEXT_OPENGL_FORWARD_COMPATIBLE, fc ? EGL_TRUE : EGL_FALSE, EGL_NONE};
        EGLint esattr[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor, EGL_NONE};
        EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, es ? esattr : core);
        if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
            std::printf("GODOTFBO %s no context\n", which[i]);
            total_bad++;
            continue;
        }
        std::printf("== %s: %s\n", which[i], (const char *)glGetString(GL_VERSION));
        g_bad = g_checks = 0;
        run_all();
        std::printf("GODOTFBO %s checks=%d incomplete=%d\n", which[i], g_checks, g_bad);
        total_bad += g_bad;
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(dpy, ctx);
    }
    return total_bad != 0;
}
#endif
