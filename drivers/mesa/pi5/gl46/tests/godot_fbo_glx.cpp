// godot_fbo_glx: godot_fbo.cpp's render targets through GLX, as Godot 4.8's x11 GL manager
// (platform/linuxbsd/x11/gl_manager_x11.cpp) makes its context: an RGBA8/depth-24 double-buffered
// window FBConfig, glXCreateContextAttribsARB 3.3 core forward-compatible, a window drawable. The
// targets are made once on the main thread and once on a second thread after the main thread
// releases the context (--render-thread separate). Needs DISPLAY.   godot_fbo_glx
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <pthread.h>
#include <cstdio>
#include <cstring>
#define GODOT_FBO_NO_MAIN 1
#include "godot_fbo.cpp"

// The few Xlib/GLX declarations needed (the sysroot has the libraries, not the headers).
extern "C" {
typedef struct _XDisplay Display;
typedef unsigned long XID, Window, Colormap, VisualID;
typedef struct __GLXcontextRec *GLXContext;
typedef struct __GLXFBConfigRec *GLXFBConfig;
typedef XID GLXDrawable;
struct Visual;
struct XVisualInfo { Visual *visual; VisualID visualid; int screen, depth, c_class; unsigned long r, g, b; int cms, bits; };
struct XSetWindowAttributes {
    unsigned long background_pixmap, background_pixel, border_pixmap, border_pixel;
    int bit_gravity, win_gravity, backing_store; unsigned long backing_planes, backing_pixel;
    int save_under; long event_mask, do_not_propagate_mask; int override_redirect; Colormap colormap; unsigned long cursor;
};
Display *XOpenDisplay(const char *);
int XDefaultScreen(Display *);
Window XRootWindow(Display *, int);
Colormap XCreateColormap(Display *, Window, Visual *, int);
Window XCreateWindow(Display *, Window, int, int, unsigned, unsigned, unsigned, int, unsigned, Visual *, unsigned long, XSetWindowAttributes *);
int XMapWindow(Display *, Window);
int XSync(Display *, int);
int XInitThreads(void);
GLXFBConfig *glXChooseFBConfig(Display *, int, const int *, int *);
XVisualInfo *glXGetVisualFromFBConfig(Display *, GLXFBConfig);
int glXMakeCurrent(Display *, GLXDrawable, GLXContext);
void (*glXGetProcAddress(const GLubyte *))(void);
const char *glXGetClientString(Display *, int);
}
#define GLX_RGBA_BIT 1
#define GLX_WINDOW_BIT 1
#define GLX_RENDER_TYPE 0x8011
#define GLX_DRAWABLE_TYPE 0x8010
#define GLX_DOUBLEBUFFER 5
#define GLX_RED_SIZE 8
#define GLX_GREEN_SIZE 9
#define GLX_BLUE_SIZE 10
#define GLX_ALPHA_SIZE 11
#define GLX_DEPTH_SIZE 12
#define GLX_VENDOR 1
#define GLX_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define GLX_CONTEXT_MINOR_VERSION_ARB 0x2092
#define GLX_CONTEXT_FLAGS_ARB 0x2094
#define GLX_CONTEXT_PROFILE_MASK_ARB 0x9126
#define GLX_CONTEXT_CORE_PROFILE_BIT_ARB 1
#define GLX_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB 2
typedef GLXContext (*CreateCtx)(Display *, GLXFBConfig, GLXContext, int, const int *);

static Display *g_dpy;
static Window g_win;
static GLXContext g_ctx;

static void pass(const char *where)
{
    std::printf("== glx %s: %s / %s\n", where, (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER));
    g_bad = g_checks = 0;
    run_all();
    std::printf("GODOTFBO glx-%s checks=%d incomplete=%d\n", where, g_checks, g_bad);
}

static void *render_thread(void *)
{
    if (!glXMakeCurrent(g_dpy, g_win, g_ctx)) {
        std::puts("GODOTFBO glx-thread glXMakeCurrent failed");
        return nullptr;
    }
    pass("thread");
    glXMakeCurrent(g_dpy, 0, nullptr);
    return nullptr;
}

int main()
{
    XInitThreads();
    g_dpy = XOpenDisplay(nullptr);
    if (!g_dpy) { std::puts("GODOTFBO glx no X display"); return 2; }
    std::printf("glx client vendor: %s\n", glXGetClientString(g_dpy, GLX_VENDOR));
    const int attrs[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_DOUBLEBUFFER, 1,
                         GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_ALPHA_SIZE, 8, GLX_DEPTH_SIZE, 24, 0};
    int n = 0;
    GLXFBConfig *cfgs = glXChooseFBConfig(g_dpy, XDefaultScreen(g_dpy), attrs, &n);
    if (!cfgs || !n) { std::puts("GODOTFBO glx no fbconfig"); return 2; }
    XVisualInfo *vi = glXGetVisualFromFBConfig(g_dpy, cfgs[0]);
    Window root = XRootWindow(g_dpy, XDefaultScreen(g_dpy));
    XSetWindowAttributes swa;
    std::memset(&swa, 0, sizeof swa);
    swa.colormap = XCreateColormap(g_dpy, root, vi->visual, 0);
    g_win = XCreateWindow(g_dpy, root, 0, 0, 64, 48, 0, vi->depth, 1 /*InputOutput*/, vi->visual,
                          (1UL << 13) /*CWColormap*/ | (1UL << 3) /*CWBorderPixel*/, &swa);
    XSync(g_dpy, 0);
    const int ctx_attrs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, 3, GLX_CONTEXT_MINOR_VERSION_ARB, 3,
                             GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
                             GLX_CONTEXT_FLAGS_ARB, GLX_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB, 0};
    auto create = (CreateCtx)glXGetProcAddress((const GLubyte *)"glXCreateContextAttribsARB");
    g_ctx = create ? create(g_dpy, cfgs[0], nullptr, 1, ctx_attrs) : nullptr;
    if (!g_ctx || !glXMakeCurrent(g_dpy, g_win, g_ctx)) { std::puts("GODOTFBO glx no context"); return 2; }
    pass("main");
    glXMakeCurrent(g_dpy, 0, nullptr);
    pthread_t t;
    pthread_create(&t, nullptr, render_thread, nullptr);
    pthread_join(t, nullptr);
    return g_bad != 0;
}
