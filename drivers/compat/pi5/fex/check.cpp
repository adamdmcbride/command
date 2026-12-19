#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <GL/glx.h>
#include <GL/glxext.h>
#include "ContextError.h"
#include "GuestError.h"
static int host_errors{}, guest_errors{};
static Display* guest;
static XErrorEvent last;
static int Receive(Display* d, XErrorEvent* e) {
  if (d == guest) { ++guest_errors; last=*e; }
  else ++host_errors;
  return 0;
}
int main(int argc,char**argv) {
  if (!XInitThreads()) return 60;
  guest=XOpenDisplay(nullptr);
  auto* host=XOpenDisplay(nullptr);
  if (!host || !guest) return 61;
  int op=0, event=0, base=0;
  if (!XQueryExtension(guest,"GLX",&op,&event,&base)) return 62;
  int count=0;
  int attr[]={GLX_X_RENDERABLE,True,GLX_RENDER_TYPE,GLX_RGBA_BIT,None};
  auto cfg=glXChooseFBConfig(host,DefaultScreen(host),attr,&count);
  if (!cfg || !count) return 63;
  auto make=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
  if (!make) return 64;
  bool fatal=argc==2 && !strcmp(argv[1],"default");
  if (!fatal) XSetErrorHandler(Receive);
  auto create=[&](int major) {
    int attrs[]={GLX_CONTEXT_MAJOR_VERSION_ARB,major, GLX_CONTEXT_MINOR_VERSION_ARB,major==4?6:1,
                 GLX_CONTEXT_PROFILE_MASK_ARB,GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
    return make(host,cfg[0],nullptr,True,attrs);
  };
  void* lib=dlopen("libX11.so.6",RTLD_NOW);
  if (!lib) return 65;
  auto deliver=[](const xError& e) {
    GLXBridge::Dispatch(guest,e.errorCode,e.majorCode,e.minorCode,e.resourceID);
  };
  if (!fatal) {
    if (create(4)) return 66;
    XSync(host,False);
    printf("control host=%d guest=%d\n",host_errors,guest_errors);
    if (host_errors!=1 || guest_errors) return 67;
  }
  for (int i=1;i<=4;i++) {
    XSync(guest,False);
    auto serial=LastKnownRequestProcessed(guest);
    if (GLXBridge::Request(lib,host,[&]{return create(4);},deliver)) return 68;
    XSync(host,False);
    printf("rejection host=%d guest=%d code=%d opcode=%d minor=%d serial_match=%d\n",host_errors,guest_errors,last.error_code,last.request_code,last.minor_code,last.serial==serial);
    if (host_errors!=1 || guest_errors!=i || last.error_code!=base+GLXBadFBConfig ||
        last.request_code!=op || last.minor_code || last.serial!=serial || last.display!=guest) return 69;
  }
  auto valid=GLXBridge::Request(lib,host,[&]{return create(3);},deliver);
  if (!valid || guest_errors!=4 || host_errors!=1) return 70;
  glXDestroyContext(host,valid);
  if (create(4)) return 71;
  XSync(host,False);
  if (host_errors!=2 || guest_errors!=4) return 72;
  if (GLXBridge::Request(lib,host,[&]{return create(99);},deliver)) return 73;
  XSync(host,False);
  if (host_errors!=3 || guest_errors!=4) return 74;
  puts("PASS unrelated BadMatch still reaches host");
  XFree(cfg); XCloseDisplay(guest); XCloseDisplay(host); dlclose(lib);
  puts("PASS context accepted, host dispatch restored");
}
