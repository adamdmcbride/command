#include <X11/Xmd.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <GL/glxproto.h>
#include <cstdio>
#include <cstring>
static Display *client;
static XErrorEvent seen;
static int count;
static int receive(Display* d,XErrorEvent* event) {
  if (d!=client || d!=event->display) return 0;
  seen=*event;
  ++count;
  return 0;
}
int main(int argc, char** argv){
  setvbuf(stdout,nullptr,_IOLBF,0);
  client=XOpenDisplay(nullptr);
  if(!client) return 60;
  int op{},even{},base{},n{};
  if(!XQueryExtension(client,"GLX",&op,&even,&base)) return 61;
  int attrs[]={GLX_X_RENDERABLE,True,GLX_RENDER_TYPE,GLX_RGBA_BIT,None};
  auto config=glXChooseFBConfig(client,DefaultScreen(client),attrs,&n);
  if(!config||!n)return 62;
  auto make=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
  if(!make)return 63;
  if(argc==1 || strcmp(argv[1],"default")) XSetErrorHandler(receive);
  const int fail[]={GLX_CONTEXT_MAJOR_VERSION_ARB,4,GLX_CONTEXT_MINOR_VERSION_ARB,6,GLX_CONTEXT_PROFILE_MASK_ARB,GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
  const int good[]={GLX_CONTEXT_MAJOR_VERSION_ARB,3,GLX_CONTEXT_MINOR_VERSION_ARB,1,None};
  for(int i=1;i<=3;i++){
    auto bad=make(client,config[0],nullptr,True,fail);
    XSync(client,False);
    printf("guest request=4.6 context=%d errors=%d code=%d major=%d minor=%d\n",!!bad,count,seen.error_code,seen.request_code,seen.minor_code);
    if(bad||count!=i||seen.error_code!=base+GLXBadFBConfig||seen.request_code!=op||seen.minor_code!=0)return 64;
  }
  auto accepted=make(client,config[0],nullptr,True,good);
  if(!accepted || count!=3 || !glXMakeContextCurrent(client,None,None,accepted))return 65;
  printf("guest request=3.1 renderer=%s version=%s\n",glGetString(GL_RENDERER),glGetString(GL_VERSION));
  glXMakeContextCurrent(client,None,None,nullptr);
  glXDestroyContext(client,accepted);
  XFree(config); XCloseDisplay(client);
  if(count!=3)return 66;
  puts("PASS guest Xlib received all real rejections and accepted supported context");
}
