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
  if(argc!=2||(strcmp(argv[1],"reference")&&strcmp(argv[1],"v3d")))return 64;
  const bool pi=!strcmp(argv[1],"v3d");
  int attrs[]={GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_ALPHA_SIZE,8,
      GLX_DEPTH_SIZE,24,GLX_STENCIL_SIZE,8,GLX_RENDER_TYPE,GLX_RGBA_BIT,
      GLX_DOUBLEBUFFER,True,GLX_DRAWABLE_TYPE,GLX_WINDOW_BIT|GLX_PBUFFER_BIT|GLX_PIXMAP_BIT,
      GLX_X_RENDERABLE,True,GLX_CONFIG_CAVEAT,GLX_NONE,None};
  auto config=glXChooseFBConfig(client,DefaultScreen(client),attrs,&n);
  if(!config||!n)return 62;
  auto make=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
  const char* ext=glXQueryExtensionsString(client,DefaultScreen(client));
  if(!make||!ext)return 63;
  bool robust=strstr(ext,"GLX_ARB_create_context_robustness");
  bool profiles=strstr(ext,"GLX_ARB_create_context_profile");
  bool purge=strstr(ext,"GLX_NV_robustness_video_memory_purge");
  printf("configs=%d robust=%d profiles=%d purge=%d\n",n,robust,profiles,purge);
  if(!profiles)return 65;
  int failed=0,desktop=0,es=0;
  int sz[]={GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
  auto pb=glXCreatePbuffer(client,config[0],sz);
  if(!pb)return 66;
  struct Trial {int major,minor,profile;};
  constexpr int core=GLX_CONTEXT_CORE_PROFILE_BIT_ARB,embedded=GLX_CONTEXT_ES2_PROFILE_BIT_EXT;
  // First rejection is an independent synchronization check. Subsequent
  // requests cover the two ANGLE lists as separate controls.
  const Trial trials[]={{9,9,core},{4,5,core},{4,4,core},{4,3,core},{4,2,core},{4,1,core},{4,0,core},
      {3,3,core},{3,2,core},{3,3,0},{3,2,embedded},{3,1,embedded},{3,0,embedded},{2,0,embedded}};
  for(auto test:trials) {
    bool isES=test.profile==embedded;
    if(isES?es:desktop)continue;
    int args[15]{},len=0;
    auto add=[&](int key,int val){args[len++]=key;args[len++]=val;};
    if(robust){
        add(GLX_CONTEXT_FLAGS_ARB,GLX_CONTEXT_ROBUST_ACCESS_BIT_ARB);
        add(GLX_CONTEXT_RESET_NOTIFICATION_STRATEGY_ARB,GLX_LOSE_CONTEXT_ON_RESET_ARB);
        if(purge)add(GLX_GENERATE_RESET_ON_VIDEO_MEMORY_PURGE_NV,True);
    }
    add(GLX_CONTEXT_MAJOR_VERSION_ARB,test.major);add(GLX_CONTEXT_MINOR_VERSION_ARB,test.minor);
    if(test.profile)add(GLX_CONTEXT_PROFILE_MASK_ARB,test.profile);
    XSync(client,False);
    int prior=count;
    auto old=XSetErrorHandler(receive);
    auto ctx=make(client,config[0],nullptr,True,args);
    XSetErrorHandler(old);
    XSync(client,False);
    printf("requested=%d.%d profile=%d created=%d errors=%d code=%d\n",
       test.major,test.minor,test.profile,!!ctx,count-prior,count==prior?0:seen.error_code);
    if(!ctx){
      if(count-prior!=1||(test.major==9?seen.error_code!=BadMatch:seen.error_code!=base+GLXBadFBConfig)||seen.request_code!=op)++failed;
      continue;
    }
    if(test.major==9||!glXIsDirect(client,ctx))return 69;
    if(isES)es=test.major*10+test.minor;
    else desktop=test.major*10+test.minor;
    if(!glXMakeContextCurrent(client,pb,pb,ctx))return 67;
    unsigned char rgb[4]{};
    glClearColor(0,1,0,1);glClear(GL_COLOR_BUFFER_BIT);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
    auto version=(const char*)glGetString(GL_VERSION);
    auto renderer=(const char*)glGetString(GL_RENDERER);
    auto error=glGetError();
    printf("version=%s renderer=%s RGB=%u/%u/%u gl_error=%u\n",version,renderer,rgb[0],rgb[1],rgb[2],error);
    if(!version||!renderer||error||rgb[0]||rgb[1]!=255||rgb[2]||count!=prior||
       (isES!=(strncmp(version,"OpenGL ES ",10)==0)) ||
       strncmp(renderer,pi?"V3D ":"llvmpipe",pi?4:8))++failed;
    glXMakeContextCurrent(client,None,None,nullptr);glXDestroyContext(client,ctx);
  }
  glXDestroyPbuffer(client,pb); XSync(client,False);
  XFree(config); XCloseDisplay(client);
  printf("desktop=%d es=%d unexpected=%d\n",desktop,es,failed);
  return failed||es<31||(!pi&&!desktop)?68:0;
}
