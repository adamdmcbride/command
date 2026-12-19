#include <cstdlib>
#include <X11/Xmd.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <GL/glxproto.h>
#include <atomic>
#include <cstdio>
#include <pthread.h>
static thread_local Display* peer;
static thread_local int opcode,base_code,accepted,expected;
static std::atomic<unsigned> failures{};
static pthread_barrier_t barrier;
static int receive(Display* d,XErrorEvent* e) {
    if(d!=peer || e->display!=peer || e->minor_code!=0 ||
       e->request_code!=opcode || e->error_code!=expected) ++failures;
    else ++accepted;
    return 0;
}
static void* exercise(void*) {
    peer=XOpenDisplay(nullptr);
    int event=0,n=0;
    if(!peer || !XQueryExtension(peer,"GLX",&opcode,&event,&base_code)) _Exit(60);
    int attr[]={GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_X_RENDERABLE,True,None};
    auto cfg=glXChooseFBConfig(peer,DefaultScreen(peer),attr,&n);
    auto make=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
    if(!cfg||!n||!make)_Exit(61);
    int req[]={GLX_CONTEXT_MAJOR_VERSION_ARB,4,GLX_CONTEXT_MINOR_VERSION_ARB,6,GLX_CONTEXT_PROFILE_MASK_ARB,GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
    int good[]={GLX_CONTEXT_MAJOR_VERSION_ARB,3,GLX_CONTEXT_MINOR_VERSION_ARB,1,None};
    for (int i=1;i<=16;++i) {
        req[1]=(i%2)?9:4; req[3]=(i%2)?9:6;
        expected=(i%2)?BadMatch:base_code+GLXBadFBConfig;
        pthread_barrier_wait(&barrier);
        if(make(peer,cfg[0],nullptr,True,req) || accepted!=i) ++failures;
        if(i%4==0){
            auto ok=make(peer,cfg[0],nullptr,True,good);
            if(!ok) ++failures;
            else glXDestroyContext(peer,ok);
        }
    }
    printf("guest thread synchronous rejections=%d\n",accepted);
    XFree(cfg);XCloseDisplay(peer);return nullptr;
}
int main(){
    if(!XInitThreads()||pthread_barrier_init(&barrier,nullptr,2))return 62;
    XSetErrorHandler(receive);
    pthread_t threads[2];
    for(auto& t:threads)if(pthread_create(&t,nullptr,exercise,nullptr))_Exit(63);
    for(auto& t:threads)if(pthread_join(t,nullptr))return 64;
    pthread_barrier_destroy(&barrier);
    printf("two displays, 32 rejections, 8 supported requests, errors=%u\n",failures.load());
    return failures?1:0;
}
