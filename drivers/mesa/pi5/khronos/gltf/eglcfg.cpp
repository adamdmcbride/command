// Pi: reproduces Filament PlatformEGL::findSwapChainConfig on the default EGL display (EGL_PLATFORM from env):
// lists how many configs exist / support PBUFFER / OPENGL_BIT, then tries Filament's exact attribute sets.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <vector>
static void tryCfg(EGLDisplay d, const char* name, std::vector<EGLint> a) {
    a.push_back(EGL_NONE); EGLConfig c; EGLint n = 0;
    EGLBoolean ok = eglChooseConfig(d, a.data(), &c, 1, &n);
    std::printf("%-40s ok=%d n=%d err=0x%x\n", name, ok, n, eglGetError());
}
int main() {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLint ma, mi;
    if (!eglInitialize(d, &ma, &mi)) { std::printf("eglInitialize failed 0x%x\n", eglGetError()); return 1; }
    std::printf("EGL %d.%d vendor=%s apis=%s\n", ma, mi, eglQueryString(d, EGL_VENDOR), eglQueryString(d, EGL_CLIENT_APIS));
    EGLint total = 0; eglGetConfigs(d, nullptr, 0, &total); std::vector<EGLConfig> cs(total); eglGetConfigs(d, cs.data(), total, &total);
    int pb = 0, gl = 0, both = 0;
    for (auto c : cs) { EGLint s, r, dep, st, al; eglGetConfigAttrib(d, c, EGL_SURFACE_TYPE, &s); eglGetConfigAttrib(d, c, EGL_RENDERABLE_TYPE, &r);
        eglGetConfigAttrib(d, c, EGL_DEPTH_SIZE, &dep); eglGetConfigAttrib(d, c, EGL_STENCIL_SIZE, &st); eglGetConfigAttrib(d, c, EGL_ALPHA_SIZE, &al);
        pb += !!(s & EGL_PBUFFER_BIT); gl += !!(r & EGL_OPENGL_BIT); both += (s & EGL_PBUFFER_BIT) && (r & EGL_OPENGL_BIT);
        if ((s & EGL_PBUFFER_BIT) && (r & EGL_OPENGL_BIT) && both <= 6) std::printf("  cfg a=%d d=%d s=%d surf=0x%x rend=0x%x\n", al, dep, st, s, r); }
    std::printf("configs=%d pbuffer=%d opengl=%d pbuffer+opengl=%d\n", total, pb, gl, both);
    std::vector<EGLint> base = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_DEPTH_SIZE, 24};
    auto with = [&](std::vector<EGLint> x) { auto v = base; v.insert(v.end(), x.begin(), x.end()); return v; };
    tryCfg(d, "filament GL pbuffer stencil0", with({EGL_STENCIL_SIZE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT}));
    tryCfg(d, "filament GL pbuffer stencil8", with({EGL_STENCIL_SIZE, 8, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT}));
    tryCfg(d, "filament GL no surface bits", with({EGL_STENCIL_SIZE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT}));
    tryCfg(d, "filament ES3 pbuffer", with({EGL_STENCIL_SIZE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT}));
    tryCfg(d, "GL pbuffer depth 0", {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT});
    eglTerminate(d);
}
