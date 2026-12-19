#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <unistd.h>

int main(void) {
    Display *x = XOpenDisplay(NULL);
    if (!x) return 1;
    EGLDisplay d = eglGetDisplay((EGLNativeDisplayType)x);
    EGLint ma, mi;
    if (!eglInitialize(d, &ma, &mi) || !eglBindAPI(EGL_OPENGL_ES_API)) return 2;
    EGLConfig config;
    EGLint count, visual;
    const EGLint required[] = {EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                               EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    if (!eglChooseConfig(d,required,&config,1,&count) || count!=1 ||
        !eglGetConfigAttrib(d,config,EGL_NATIVE_VISUAL_ID,&visual)) return 3;
    XVisualInfo spec = {.visualid=(VisualID)visual};
    XVisualInfo *vi = XGetVisualInfo(x,VisualIDMask,&spec,&count);
    if (!vi) return 4;
    Window root = RootWindow(x,vi->screen);
    XSetWindowAttributes attr = {.colormap=XCreateColormap(x,root,vi->visual,AllocNone),.border_pixel=0};
    Window win = XCreateWindow(x,root,0,0,320,240,0,vi->depth,InputOutput,vi->visual,CWColormap|CWBorderPixel,&attr);
    XStoreName(x,win,"Command OS native client probe");
    XMapWindow(x,win); XSync(x,False);
    const EGLint api[] = {EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx = eglCreateContext(d,config,EGL_NO_CONTEXT,api);
    EGLSurface surf = eglCreateWindowSurface(d,config,(EGLNativeWindowType)win,NULL);
    if (!eglMakeCurrent(d,surf,surf,ctx)) return 5;
    glDisable(GL_DITHER);
    glClearColor(0.0f,1.0f,0.0f,1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    unsigned char pixel[4]={0};
    glReadPixels(30,40,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    if (glGetError()!=GL_NO_ERROR || pixel[0] || pixel[1]!=255 || pixel[2] || pixel[3]!=255) return 6;
    if (!eglSwapBuffers(d,surf)) return 7;
    printf("CLIENT_EGL %d.%d vendor=%s renderer=%s rgba=%u,%u,%u,%u\n",ma,mi,
           glGetString(GL_VENDOR),glGetString(GL_RENDERER),pixel[0],pixel[1],pixel[2],pixel[3]);
    fflush(stdout); usleep(250000);
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(d,ctx); eglDestroySurface(d,surf); eglTerminate(d);
    XDestroyWindow(x,win); XFreeColormap(x,attr.colormap); XFree(vi); XCloseDisplay(x);
    return 0;
}
