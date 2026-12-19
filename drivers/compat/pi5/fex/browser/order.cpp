#define GL_GLEXT_PROTOTYPES 1
#include <X11/Xmd.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <GL/glxproto.h>
#include <cstdio>
#include <initializer_list>
#include <cstring>
#include "diagnose.hpp"
static Display *client;
static XErrorEvent seen;
static int count;
static int receive(Display* d,XErrorEvent* event) {
  if (d!=client || d!=event->display) return 0;
  seen=*event;
  ++count;
  return 0;
}
int main(int argc, char**){
  setvbuf(stdout,nullptr,_IOLBF,0);
  client=XOpenDisplay(nullptr);
  if(!client) return 60;
  int op{},even{},base{},n{};
  if(!XQueryExtension(client,"GLX",&op,&even,&base)) return 61;
  if(argc!=1)return 64;
#ifdef REFERENCE_ONLY
  constexpr bool pi=false;
#else
  constexpr bool pi=true;
#endif
  int attrs[]={GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_ALPHA_SIZE,8,
      GLX_DEPTH_SIZE,24,GLX_STENCIL_SIZE,8,GLX_RENDER_TYPE,GLX_RGBA_BIT,
      GLX_DOUBLEBUFFER,True,GLX_DRAWABLE_TYPE,GLX_WINDOW_BIT|GLX_PBUFFER_BIT|GLX_PIXMAP_BIT,
      GLX_X_RENDERABLE,True,GLX_CONFIG_CAVEAT,GLX_NONE,None};
  auto config=glXChooseFBConfig(client,DefaultScreen(client),attrs,&n);
  if(!config||!n)return 62;
  for(auto attr:{GLX_FBCONFIG_ID, GLX_RED_SIZE, GLX_ALPHA_SIZE, GLX_SAMPLE_BUFFERS, GLX_SAMPLES, GLX_DOUBLEBUFFER}){
     int value=-1;if(glXGetFBConfigAttrib(client,config[0],attr,&value))return 71;
     printf("fbconfig attr=%d value=%d\n",attr,value);
  }
  int visual=0,nv=0;
  if(glXGetFBConfigAttrib(client,config[0],GLX_VISUAL_ID,&visual)||!visual)return 74;
  XVisualInfo key{};key.visualid=visual;key.screen=DefaultScreen(client);
  auto vi=XGetVisualInfo(client,VisualScreenMask|VisualIDMask,&key,&nv);
  if(!vi||nv!=1)return 75;
  printf("visual=%d depth=%d masks=%lx/%lx/%lx class=%d\n",visual,vi->depth,vi->red_mask,vi->green_mask,vi->blue_mask,vi->c_class);
  XFree(vi);
  for(auto attr:{GLX_GREEN_SIZE,GLX_BLUE_SIZE,GLX_DEPTH_SIZE,GLX_STENCIL_SIZE,GLX_DRAWABLE_TYPE,GLX_X_VISUAL_TYPE,GLX_RENDER_TYPE}){
    int value=-1;if(glXGetFBConfigAttrib(client,config[0],attr,&value))return 76;
    printf("selection=%d value=%d\n",attr,value);
  }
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
  struct Trial {int major,minor,profile;};
  constexpr int core=GLX_CONTEXT_CORE_PROFILE_BIT_ARB,embedded=GLX_CONTEXT_ES2_PROFILE_BIT_EXT;
  // Exercise the two ANGLE lists as separate controls.
  const Trial trials[]={{4,5,core},{4,4,core},{4,3,core},{4,2,core},{4,1,core},{4,0,core},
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
      if(count-prior!=1||seen.error_code!=base+GLXBadFBConfig||seen.minor_code!=0||seen.request_code!=op)++failed;
      continue;
    }
    if(!glXIsDirect(client,ctx))return 69;
    if(isES)es=test.major*10+test.minor;
    else desktop=test.major*10+test.minor;
    auto pb=glXCreatePbuffer(client,config[0],sz);
    if(!pb)return 66;
    if(!glXMakeCurrent(client,pb,ctx))return 67;
    auto check=[&](const char *step){
      GLenum err=glGetError();
      printf("step=%s error=%u\n",step,err);
      if(err)++failed;
    };
    check("make-current");
    auto version=(const char*)glGetString(GL_VERSION);
    auto renderer=(const char*)glGetString(GL_RENDERER);
    check("identity");
    if(!version||!renderer||count!=prior||
       (isES!=(strncmp(version,"OpenGL ES ",10)==0)) ||
       strncmp(renderer,pi?"V3D ":"llvmpipe",pi?4:8))return 70;
    printf("version=%s renderer=%s\n",version,renderer);
    if(isES&&es<30)return 72;
    auto program=glCreateProgram();
    const char* pre=isES?"#version 300 es\nprecision highp float;\n":"#version 150\n";
    for(GLenum stage:{GL_VERTEX_SHADER,GL_FRAGMENT_SHADER}){
        const char* body=stage==GL_VERTEX_SHADER?
            "void main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}":
            "out vec4 c;void main(){c=vec4(1,0,1,1);}";
        auto shader=glCreateShader(stage);
        const char* parts[]={pre,body};
        glShaderSource(shader,2,parts,nullptr);glCompileShader(shader);
        GLint compiled=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&compiled);
        if(!compiled)return 79;
        glAttachShader(program,shader);glDeleteShader(shader);
    }
    glLinkProgram(program);
    GLint linked=0;glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked)return 80;
    GLuint vao=0;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(program);
    check("shader");
    auto read=[&](const char* label,GLenum attachment){
        printf("target=%s\n",label);
        auto status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        check("framebuffer-status");
        if(status!=GL_FRAMEBUFFER_COMPLETE){printf("incomplete=%u\n",status);++failed;return;}
        for(auto attr:{GL_SAMPLES,GL_SAMPLE_BUFFERS,GL_READ_BUFFER,GL_DRAW_BUFFER0,
                       GL_PIXEL_PACK_BUFFER_BINDING,GL_IMPLEMENTATION_COLOR_READ_FORMAT,
                       GL_IMPLEMENTATION_COLOR_READ_TYPE}){
          GLint value=-1;glGetIntegerv(attr,&value);
          printf("state=%d value=%d\n",attr,value);
          check("state");
        }
        glClearColor(0,1,0,1);check("color");
        glClear(GL_COLOR_BUFFER_BIT);check("clear");
        unsigned char rgba[]={19,23,29,31};
        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);check("read");
        printf("pixel=%u/%u/%u/%u\n",rgba[0],rgba[1],rgba[2],rgba[3]);
        if(rgba[0]||rgba[1]!=255||rgba[2]||rgba[3]!=255)++failed;
        // Preserve the original viewport and first error. A zero viewport
        // must not be masked by setting it explicitly before this draw.
        glDrawArrays(GL_TRIANGLES,0,3);check("draw");
        unsigned char drawn[]={19,23,29,31};
        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,drawn);check("draw-read");
        printf("draw_pixel=%u/%u/%u/%u\n",drawn[0],drawn[1],drawn[2],drawn[3]);
        if(drawn[0]!=255||drawn[1]||drawn[2]!=255||drawn[3]!=255)++failed;
        GLint kind=-1;
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,attachment,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&kind);
        printf("attachment=%u kind=%d\n",attachment,kind);check("object-type");
        if(kind==GL_NONE){++failed;return;}
        for(auto attr:{GL_FRAMEBUFFER_ATTACHMENT_RED_SIZE,GL_FRAMEBUFFER_ATTACHMENT_GREEN_SIZE,
                       GL_FRAMEBUFFER_ATTACHMENT_BLUE_SIZE,GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE,
                       GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE,GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING}){
          GLint val=-1;
          glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,attachment,attr,&val);
          printf("attachment-field=%d value=%d\n",attr,val);check("attachment-field");
        }
    };
    read("glx-pbuffer",isES?GL_BACK:GL_BACK_LEFT);
    unsigned width=0,height=0;
    glXQueryDrawable(client,pb,GLX_WIDTH,&width);
    glXQueryDrawable(client,pb,GLX_HEIGHT,&height);
    bool draw=glXGetCurrentDrawable()==pb,reading=glXGetCurrentReadDrawable()==pb;
    printf("drawable=%ux%u current_draw=%d current_read=%d\n",width,height,draw,reading);
    if(width!=1||height!=1||!draw||!reading)++failed;
    check("drawable");
    if(!inspect_surface(client,pb))++failed;
    GLuint f=0,r=0;
    glGenFramebuffers(1,&f);glGenRenderbuffers(1,&r);check("create");
    if(!f||!r)return 73;
    glBindFramebuffer(GL_FRAMEBUFFER,f);glBindRenderbuffer(GL_RENDERBUFFER,r);check("bind");
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,1,1);check("storage");
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,r);check("attach");
    glViewport(0,0,1,1);check("offscreen-viewport");
    read("rgba8-fbo",GL_COLOR_ATTACHMENT0);
    glUseProgram(0);glDeleteProgram(program);glDeleteVertexArrays(1,&vao);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glDeleteRenderbuffers(1,&r);glDeleteFramebuffers(1,&f);check("delete");
    if(!glXMakeCurrent(client,None,nullptr))return 78;
    glXDestroyPbuffer(client,pb);glXDestroyContext(client,ctx);
    XSync(client,False);
    if(count!=prior)++failed;
  }
  XFree(config); XCloseDisplay(client);
  printf("desktop=%d es=%d unexpected=%d\n",desktop,es,failed);
  return failed||es<31||(!pi&&!desktop)?68:0;
}
