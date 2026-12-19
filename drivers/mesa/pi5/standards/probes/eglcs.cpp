// SPDX-License-Identifier: MIT
// EGL_EXT_gl_colorspace_* and EGL_EXT_surface_SMPTE2086/CTA861_3_metadata probe (eglcs.patch).
//   eglcs wayland   : window surfaces on the running compositor (WAYLAND_DISPLAY). Run it with
//                     WAYLAND_DEBUG=client and grep the log for set_image_description / ready / failed,
//                     which shows what reached the compositor.
//   eglcs surfaceless: pbuffers, no compositor.
// Per colorspace: surface creation, GL framebuffer encoding (sRGB only for sRGB and Display-P3),
// a cleared frame read back, the metadata queried back, eglSurfaceAttrib metadata change + second swap.
// Prints one line per colorspace and "RESULT eglcs fail=N".
#include <EGL/egl.h>
#include <EGL/eglext.h>
#ifndef EGL_GL_COLORSPACE_BT2020_HLG_EXT
#define EGL_GL_COLORSPACE_BT2020_HLG_EXT 0x3540  // newer eglext.h than the Pi's
#endif
#include <GLES3/gl3.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

struct Cs { EGLint value; const char *ext; const char *name; bool srgb; bool fp16; bool hdr; };
static const Cs spaces[] = {
  {EGL_GL_COLORSPACE_SRGB_KHR, "EGL_KHR_gl_colorspace", "srgb", true, false, false},
  {EGL_GL_COLORSPACE_LINEAR_KHR, "EGL_KHR_gl_colorspace", "linear", false, false, false},
  {EGL_GL_COLORSPACE_BT2020_LINEAR_EXT, "EGL_EXT_gl_colorspace_bt2020_linear", "bt2020_linear", false, false, true},
  {EGL_GL_COLORSPACE_BT2020_PQ_EXT, "EGL_EXT_gl_colorspace_bt2020_pq", "bt2020_pq", false, false, true},
  {EGL_GL_COLORSPACE_BT2020_HLG_EXT, "EGL_EXT_gl_colorspace_bt2020_hlg", "bt2020_hlg", false, false, true},
  {EGL_GL_COLORSPACE_DISPLAY_P3_EXT, "EGL_EXT_gl_colorspace_display_p3", "display_p3", true, false, false},
  {EGL_GL_COLORSPACE_DISPLAY_P3_LINEAR_EXT, "EGL_EXT_gl_colorspace_display_p3_linear", "display_p3_linear", false, false, false},
  {EGL_GL_COLORSPACE_DISPLAY_P3_PASSTHROUGH_EXT, "EGL_EXT_gl_colorspace_display_p3_passthrough", "display_p3_passthrough", false, false, false},
  {EGL_GL_COLORSPACE_SCRGB_EXT, "EGL_EXT_gl_colorspace_scrgb", "scrgb", false, true, true},
  {EGL_GL_COLORSPACE_SCRGB_LINEAR_EXT, "EGL_EXT_gl_colorspace_scrgb_linear", "scrgb_linear", false, true, true},
};

static wl_compositor *comp;
static void reg_global(void *, wl_registry *r, uint32_t name, const char *iface, uint32_t v){
  if(!strcmp(iface,"wl_compositor"))comp=(wl_compositor*)wl_registry_bind(r,name,&wl_compositor_interface,v<4?v:4);}
static void reg_remove(void *, wl_registry *, uint32_t){}
static const wl_registry_listener reg_l={reg_global,reg_remove};

static bool has(const char *list,const char *e){
  size_t n=strlen(e);for(const char *p=list;(p=strstr(p,e));p+=n)if(p[n]==' '||p[n]==0)return true;return false;}

int main(int argc,char**argv){
  setvbuf(stdout,nullptr,_IOLBF,0);  // keep the lines if a timeout kills the probe
  bool wl=argc>1&&!strcmp(argv[1],"wayland");
  wl_display *wdpy=nullptr;EGLDisplay d;
  if(wl){
    wdpy=wl_display_connect(nullptr);if(!wdpy){printf("RESULT eglcs fail=1 (no wayland display)\n");return 1;}
    auto r=wl_display_get_registry(wdpy);wl_registry_add_listener(r,&reg_l,nullptr);wl_display_roundtrip(wdpy);
    d=eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR,wdpy,nullptr);
  }else d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
  if(!d||!eglInitialize(d,nullptr,nullptr)){printf("RESULT eglcs fail=1 (no EGL display)\n");return 1;}
  eglBindAPI(EGL_OPENGL_ES_API);
  const char *ext=eglQueryString(d,EGL_EXTENSIONS);
  printf("platform=%s SMPTE2086=%d CTA861_3=%d pixel_format_float=%d\n",wl?"wayland":"surfaceless",
         has(ext,"EGL_EXT_surface_SMPTE2086_metadata"),has(ext,"EGL_EXT_surface_CTA861_3_metadata"),has(ext,"EGL_EXT_pixel_format_float"));
  int fails=0,tested=0;
  for(const Cs &c:spaces){
    if(!has(ext,c.ext)){printf("%-24s not exposed\n",c.name);continue;}
    EGLint bits=c.fp16?16:8;
    EGLint ca[]={EGL_SURFACE_TYPE,wl?EGL_WINDOW_BIT:EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
                 EGL_RED_SIZE,bits,EGL_GREEN_SIZE,bits,EGL_BLUE_SIZE,bits,EGL_ALPHA_SIZE,bits,
                 EGL_COLOR_COMPONENT_TYPE_EXT,c.fp16?EGL_COLOR_COMPONENT_TYPE_FLOAT_EXT:EGL_COLOR_COMPONENT_TYPE_FIXED_EXT,EGL_NONE};
    EGLConfig cfg;EGLint n=0;
    if(!eglChooseConfig(d,ca,&cfg,1,&n)||n<1){printf("%-24s no %d-bit config\n",c.name,bits);continue;}
    // Metadata in EGL units (1/50000): BT.2020 mastering primaries, D65, 1000 / 0.005 nits, CLL 800, FALL 400.
    EGLint sa[40];int k=0;sa[k++]=EGL_GL_COLORSPACE_KHR;sa[k++]=c.value;
    if(c.hdr&&has(ext,"EGL_EXT_surface_SMPTE2086_metadata")){
      const EGLint m[][2]={{EGL_SMPTE2086_DISPLAY_PRIMARY_RX_EXT,35400},{EGL_SMPTE2086_DISPLAY_PRIMARY_RY_EXT,14600},
        {EGL_SMPTE2086_DISPLAY_PRIMARY_GX_EXT,8500},{EGL_SMPTE2086_DISPLAY_PRIMARY_GY_EXT,39850},
        {EGL_SMPTE2086_DISPLAY_PRIMARY_BX_EXT,6550},{EGL_SMPTE2086_DISPLAY_PRIMARY_BY_EXT,2300},
        {EGL_SMPTE2086_WHITE_POINT_X_EXT,15635},{EGL_SMPTE2086_WHITE_POINT_Y_EXT,16450},
        {EGL_SMPTE2086_MAX_LUMINANCE_EXT,1000*50000},{EGL_SMPTE2086_MIN_LUMINANCE_EXT,250}};
      for(auto &p:m){sa[k++]=p[0];sa[k++]=p[1];}
    }
    if(c.hdr&&has(ext,"EGL_EXT_surface_CTA861_3_metadata")){
      sa[k++]=EGL_CTA861_3_MAX_CONTENT_LIGHT_LEVEL_EXT;sa[k++]=800*50000;
      sa[k++]=EGL_CTA861_3_MAX_FRAME_AVERAGE_LEVEL_EXT;sa[k++]=400*50000;}
    wl_surface *ws=nullptr;wl_egl_window *win=nullptr;EGLSurface s;
    if(wl){ws=wl_compositor_create_surface(comp);win=wl_egl_window_create(ws,64,64);sa[k++]=EGL_NONE;
      s=eglCreateWindowSurface(d,cfg,(EGLNativeWindowType)win,sa);
    }else{sa[k++]=EGL_WIDTH;sa[k++]=64;sa[k++]=EGL_HEIGHT;sa[k++]=64;sa[k++]=EGL_NONE;s=eglCreatePbufferSurface(d,cfg,sa);}
    tested++;
    if(s==EGL_NO_SURFACE){printf("%-24s FAIL create err=0x%x\n",c.name,eglGetError());fails++;goto next;}
    {
      const EGLint ctxa[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_NONE};
      EGLContext x=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctxa);
      eglMakeCurrent(d,s,s,x);
      eglSwapInterval(d,0);  // the surface has no role, so the compositor sends no frame callbacks
      GLint enc=0;glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,GL_BACK,GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING,&enc);
      bool want_srgb=c.srgb&&bits==8;
      glClearColor(0.5f,0.25f,0.125f,1);glClear(GL_COLOR_BUFFER_BIT);
      float px[4]={0};unsigned char pb[4]={0};
      if(c.fp16)glReadPixels(0,0,1,1,GL_RGBA,GL_FLOAT,px);else{glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pb);for(int i=0;i<4;i++)px[i]=pb[i]/255.f;}
      // sRGB encode of 0.5 is 0.735; linear storage keeps 0.5.
      bool pix_ok=want_srgb?(px[0]>0.72f&&px[0]<0.75f):(px[0]>0.49f&&px[0]<0.51f);
      EGLint q=0,qcll=0;eglQuerySurface(d,s,EGL_GL_COLORSPACE_KHR,&q);
      if(c.hdr&&has(ext,"EGL_EXT_surface_CTA861_3_metadata"))eglQuerySurface(d,s,EGL_CTA861_3_MAX_CONTENT_LIGHT_LEVEL_EXT,&qcll);
      bool swap1=eglSwapBuffers(d,s);
      bool attr=true,swap2=true;
      if(c.hdr&&has(ext,"EGL_EXT_surface_CTA861_3_metadata")){
        attr=eglSurfaceAttrib(d,s,EGL_CTA861_3_MAX_CONTENT_LIGHT_LEVEL_EXT,600*50000);
        glClear(GL_COLOR_BUFFER_BIT);swap2=eglSwapBuffers(d,s);}
      bool ok=(enc==(want_srgb?GL_SRGB:GL_LINEAR))&&pix_ok&&q==c.value&&swap1&&attr&&swap2&&
              (!c.hdr||!has(ext,"EGL_EXT_surface_CTA861_3_metadata")||qcll==800*50000);
      printf("%-24s encoding=%s pixel=%.3f colorspace_query=%s cll_query=%d swap=%d/%d attrib=%d %s\n",c.name,
             enc==GL_SRGB?"srgb":enc==GL_LINEAR?"linear":"?",px[0],q==c.value?"ok":"WRONG",qcll/50000,swap1,swap2,attr,ok?"PASS":"FAIL");
      if(!ok)fails++;
      eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(d,x);eglDestroySurface(d,s);
    }
  next:
    if(win)wl_egl_window_destroy(win);if(ws)wl_surface_destroy(ws);
    if(wdpy)wl_display_roundtrip(wdpy);
  }
  printf("RESULT eglcs fail=%d tested=%d\n",fails,tested);
  eglTerminate(d);if(wdpy)wl_display_disconnect(wdpy);
  return fails!=0;
}
