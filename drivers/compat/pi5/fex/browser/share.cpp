// Compare ANGLE's default GLX choice with an explicit X11 root visual.
// Only the lab build asks for a known-unavailable 4.6 context on llvmpipe.
#define EGL_EGLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <GL/glxtokens.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <initializer_list>
struct __GLXcontextRec;
using Context=__GLXcontextRec*;
static bool currentDirect(int visual) {
    void *lib=dlopen("libGL.so.1",RTLD_LAZY|RTLD_NOLOAD);
    if(!lib)return false;
    auto context=reinterpret_cast<Context(*)()>(dlsym(lib,"glXGetCurrentContext"));
    auto display=reinterpret_cast<Display*(*)()>(dlsym(lib,"glXGetCurrentDisplay"));
    auto direct=reinterpret_cast<Bool(*)(Display*,Context)>(dlsym(lib,"glXIsDirect"));
    bool ok=context&&display&&direct&&context()&&display()&&direct(display(),context());
    if(visual&&ok){
        auto config=reinterpret_cast<int(*)(Display*,XVisualInfo*,int,int*)>(dlsym(lib,"glXGetConfig"));
        XVisualInfo key{};key.visualid=visual;key.screen=DefaultScreen(display());
        int count=0,db=-1,stereo=-1,caveat=-1;
        auto info=XGetVisualInfo(display(),VisualIDMask|VisualScreenMask,&key,&count);
        ok=config&&info&&count==1&&!config(display(),info,GLX_DOUBLEBUFFER,&db)&&
            !config(display(),info,GLX_STEREO,&stereo)&&!config(display(),info,GLX_CONFIG_CAVEAT,&caveat)&&
            db==1&&stereo==0&&(caveat==0||caveat==GLX_NONE);
        printf("root_eligible=%d double=%d stereo=%d caveat=%d\n",ok,db,stereo,caveat);
        if(info)XFree(info);
    }
    dlclose(lib);
    return ok;
}
// Exercise cross-thread texture sharing after an ordinary ANGLE display selection.
#include <pthread.h>
struct Pair {
    EGLDisplay d;
    EGLConfig config;
    GLuint texture;
    EGLContext first;
    EGLint group;
    bool passed;
};
static bool ext(const char* list,const char *name){
    if(!list)return false;
    for(auto p=list;(p=strstr(p,name));++p){
        auto end=p[strlen(name)];
        if((p==list||p[-1]==' ')&&(!end||end==' '))return true;
    }
    return false;
}
static void require(bool ok,const char* name){
    if(!ok){fprintf(stderr,"FAIL step=%s egl=%x gl=%x\n",name,eglGetError(),glGetError());std::exit(45);}
}
static EGLContext newContext(EGLDisplay d,EGLConfig cfg,EGLContext share,EGLint group){
    const char* extensions=eglQueryString(d,EGL_EXTENSIONS);
    EGLint attr[36];int n=0;
    auto add=[&](EGLint key,EGLint val){attr[n++]=key;attr[n++]=val;};
    add(EGL_CONTEXT_CLIENT_VERSION,3);
    if(ext(extensions,"EGL_ANGLE_create_context_client_arrays"))add(EGL_CONTEXT_CLIENT_ARRAYS_ENABLED_ANGLE,EGL_FALSE);
    if(ext(extensions,"EGL_CHROMIUM_create_context_bind_generates_resource"))add(EGL_CONTEXT_BIND_GENERATES_RESOURCE_CHROMIUM,EGL_FALSE);
    if(ext(extensions,"EGL_ANGLE_robust_resource_initialization"))add(EGL_ROBUST_RESOURCE_INITIALIZATION_ANGLE,EGL_TRUE);
    if(ext(extensions,"EGL_EXT_create_context_robustness")){
        add(EGL_CONTEXT_OPENGL_ROBUST_ACCESS_EXT,EGL_TRUE);
        add(EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT,EGL_LOSE_CONTEXT_ON_RESET_EXT);
    }
    add(EGL_CONTEXT_VIRTUALIZATION_GROUP_ANGLE,group);attr[n]=EGL_NONE;
    printf("stage=create group=%d shared=%d attributes=%d\n",group,share!=EGL_NO_CONTEXT,n/2);
    auto c=eglCreateContext(d,cfg,share,attr);
    require(c!=EGL_NO_CONTEXT,"eglCreateContext");
    return c;
}
static GLuint attach(GLuint texture){
    GLuint f=0;glGenFramebuffers(1,&f);glBindFramebuffer(GL_FRAMEBUFFER,f);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&!glGetError(),"framebuffer");
    return f;
}
static void color(bool green){
    glClearColor(green?0.f:1.f,green?1.f:0.f,green?0.f:1.f,1.f);
    glClear(GL_COLOR_BUFFER_BIT);glFinish();require(!glGetError(),"color");
}
static void pixel(bool green){
    GLubyte buf[8*8*4]{};
    glReadPixels(0,0,8,8,GL_RGBA,GL_UNSIGNED_BYTE,buf);
    require(!glGetError(),"read");
    for(int i=0;i<64;++i){
        auto p=buf+i*4;
        require(p[0]==(green?0:255)&&p[1]==(green?255:0)&&p[2]==p[0]&&p[3]==255,"check color");
    }
}
static void* worker(void* arg){
    auto& s=*static_cast<Pair*>(arg);
    auto c=newContext(s.d,s.config,s.first,s.group);
    puts("stage=worker-current");
    require(eglMakeCurrent(s.d,EGL_NO_SURFACE,EGL_NO_SURFACE,c),"worker current");
    require(currentDirect(0),"worker direct");
    require(glIsTexture(s.texture),"shared texture");
    auto f=attach(s.texture);pixel(true);color(false);pixel(false);
    glDeleteFramebuffers(1,&f);
    require(eglMakeCurrent(s.d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT),"worker release");
    require(eglDestroyContext(s.d,c)&&eglReleaseThread(),"worker destroy");
    s.passed=true;return nullptr;
}
static void sharing(EGLDisplay d,EGLConfig cfg){
    const char* e=eglQueryString(d,EGL_EXTENSIONS);
    require(ext(e,"EGL_ANGLE_context_virtualization")&&ext(e,"EGL_KHR_surfaceless_context"),"capabilities");
    auto first=newContext(d,cfg,EGL_NO_CONTEXT,1);
    require(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,first),"first current");
    require(currentDirect(0),"first direct");
    printf("stage=first-current version=%s\n",glGetString(GL_VERSION));
    GLuint t=0;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,8,8,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    for(EGLint group:{2,3,2}){
        auto f=attach(t);color(true);pixel(true);glDeleteFramebuffers(1,&f);
        Pair s{d,cfg,t,first,group,false};pthread_t thread{};
        require(pthread_create(&thread,nullptr,worker,&s)==0,"worker start");
        require(pthread_join(thread,nullptr)==0&&s.passed,"worker join");
        require(eglGetCurrentContext()==first&&currentDirect(0),"first context preserved");
        f=attach(t);pixel(false);glDeleteFramebuffers(1,&f);
        printf("shared group=%d pixels=256 ok=1\n",group);
    }
    glDeleteTextures(1,&t);require(!glGetError(),"texture release");
    require(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT)&&eglDestroyContext(d,first),"first release");
    puts("SHARE_PASS contexts=4 threads=3 pixels=768");
}

static int draw(EGLDisplay d, int api, int visual){
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    EGLConfig cfg{};EGLint n=0;
    if(!eglChooseConfig(d,attrs,&cfg,1,&n)||!n)return 16;
    EGLint id=0,a=0,z=0,s=0;
    if(!eglGetConfigAttrib(d,cfg,EGL_NATIVE_VISUAL_ID,&id)||
       !eglGetConfigAttrib(d,cfg,EGL_ALPHA_SIZE,&a)||
       !eglGetConfigAttrib(d,cfg,EGL_DEPTH_SIZE,&z)||
       !eglGetConfigAttrib(d,cfg,EGL_STENCIL_SIZE,&s))return 17;
    printf("config visual=%d alpha=%d depth=%d stencil=%d\n",id,a,z,s);
    if(visual&&id!=visual)return 18;
    const EGLint ctxAttrs[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    auto ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctxAttrs);
    if(!ctx)return 19;
    puts("context=ok");
    const EGLint size[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
    auto pb=eglCreatePbufferSurface(d,cfg,size);
    if(!pb||!eglMakeCurrent(d,pb,pb,ctx))return 20;
    puts("current=ok");
    auto renderer=(const char*)glGetString(GL_RENDERER);
    auto version=(const char*)glGetString(GL_VERSION);
    if(!renderer||!version||!strstr(renderer,"ANGLE")||strncmp(version,"OpenGL ES ",10))return 21;
    printf("renderer=%s version=%s\n",renderer,version);
#ifdef REFERENCE_ONLY
    if(!strstr(renderer,"llvmpipe"))return 70;
#else
    if(!strstr(renderer,"V3D 7.1")||strstr(renderer,"llvmpipe")||strstr(renderer,"SwiftShader"))return 70;
#endif
    if((api==EGL_PLATFORM_ANGLE_TYPE_OPENGLES_ANGLE)!=bool(strstr(renderer,"OpenGL ES ")))return 22;
    if(!currentDirect(visual))return 23;
    puts("direct=ok");
    glClearColor(0,1,0,1);glClear(GL_COLOR_BUFFER_BIT);
    GLubyte rgba[4]={19,23,29,31};
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    GLenum e=glGetError();
    printf("read=%u,%u,%u,%u error=%u\n",rgba[0],rgba[1],rgba[2],rgba[3],e);
    if(e||rgba[0]||rgba[1]!=255||rgba[2]||rgba[3]!=255)return 25;
    GLuint p=glCreateProgram();
    for(auto stage:{GL_VERTEX_SHADER,GL_FRAGMENT_SHADER}){
        auto sh=glCreateShader(stage);
        const char *src=stage==GL_VERTEX_SHADER?
            "attribute vec2 pos; void main(){gl_Position=vec4(pos,0.,1.);}":
            "precision mediump float; void main(){gl_FragColor=vec4(1.,0.,1.,1.);}";
        glShaderSource(sh,1,&src,nullptr);glCompileShader(sh);
        GLint compiled=0;glGetShaderiv(sh,GL_COMPILE_STATUS,&compiled);
        if(!compiled)return 29;
        glAttachShader(p,sh);glDeleteShader(sh);
    }
    glBindAttribLocation(p,0,"pos");glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 30;
    glUseProgram(p);
    const GLfloat coords[]={-1,-1,3,-1,-1,3};
    GLuint buf=0;glGenBuffers(1,&buf);glBindBuffer(GL_ARRAY_BUFFER,buf);
    glBufferData(GL_ARRAY_BUFFER,sizeof coords,coords,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,nullptr);glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLES,0,3);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    glDisableVertexAttribArray(0);glDeleteBuffers(1,&buf);glUseProgram(0);glDeleteProgram(p);
    e=glGetError();
    printf("shader=%u,%u,%u,%u error=%u\n",rgba[0],rgba[1],rgba[2],rgba[3],e);
    if(e||rgba[0]!=255||rgba[1]||rgba[2]!=255||rgba[3]!=255)return 31;
    if(!eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT)||
       !eglDestroySurface(d,pb)||!eglDestroyContext(d,ctx))return 24;
    sharing(d,cfg);
    if(!eglTerminate(d))return 24;
    return 0;
}
int main(int argc,char**){
    setvbuf(stdout,nullptr,_IOLBF,0);
    if(argc!=1)return 64;
    for(auto key:{"LD_PRELOAD","MESA_GL_VERSION_OVERRIDE","MESA_GLES_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LIBGL_ALWAYS_SOFTWARE","MESA_LOADER_DRIVER_OVERRIDE","GALLIUM_DRIVER"})
        if(getenv(key))return 64;
    if(!XInitThreads())return 10;
    auto x=XOpenDisplay(nullptr);if(!x)return 11;
    int screen=DefaultScreen(x);
    char cm[64];snprintf(cm,sizeof cm,"_NET_WM_CM_S%d",screen);
    Atom atom=XInternAtom(x,cm,True);
    bool owned=atom!=None&&XGetSelectionOwner(x,atom)!=None;
    int root=int(XVisualIDFromVisual(DefaultVisual(x,screen)));
    printf("root=%d depth=%d cm=%d\n",root,DefaultDepth(x,screen),owned);
    if(owned||!root||DefaultDepth(x,screen)!=24)return 12;
#ifdef DEFAULT_CONFIG
    int visual=0;
#else
    int visual=root;
#endif
    int rc=13;
    for(int api:{EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE,EGL_PLATFORM_ANGLE_TYPE_OPENGLES_ANGLE}){
        EGLAttrib args[16]{};int n=0;
        auto add=[&](EGLAttrib k,EGLAttrib v){args[n++]=k;args[n++]=v;};
        add(EGL_PLATFORM_ANGLE_TYPE_ANGLE,api);
        if(visual)add(EGL_X11_VISUAL_ID_ANGLE,visual);
        add(EGL_PLATFORM_ANGLE_NATIVE_PLATFORM_TYPE_ANGLE,EGL_PLATFORM_X11_EXT);
#if defined(REFERENCE_ONLY) && defined(REJECT_DESKTOP)
        if(api==EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE){
            add(EGL_PLATFORM_ANGLE_MAX_VERSION_MAJOR_ANGLE,4);
            add(EGL_PLATFORM_ANGLE_MAX_VERSION_MINOR_ANGLE,6);
        }
#endif
        args[n]=EGL_NONE;
        printf("api=%x requested_visual=%d\n",api,visual);
        auto d=eglGetPlatformDisplay(EGL_PLATFORM_ANGLE_ANGLE,x,args);
        if(!d)return 14;
        puts("display=ok");
        bool ok=eglInitialize(d,nullptr,nullptr);
        auto err=eglGetError();
        printf("initialized=%d err=%d\n",ok,err);
        if(!ok){
            if(api==EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE&&err==EGL_NOT_INITIALIZED)continue;
            return 15;
        }
        if(err!=EGL_SUCCESS)return 26;
        rc=draw(d,api,visual);
        break;
    }
    printf("draw_result=%d\n",rc);
    if(rc)return rc;
    if(!eglReleaseThread())return 27;
    XCloseDisplay(x);puts("result=0");return 0;
}
