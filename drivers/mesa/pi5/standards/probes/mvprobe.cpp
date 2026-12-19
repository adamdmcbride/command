// SPDX-License-Identifier: MIT
// GL_OVR_multiview / GL_OVR_multiview2 check, surfaceless EGL + ES 3.2.
// Case v2:   2 views into layers 0-1 of a 2-layer RGBA8 2D array.
// Case v4b1: 4 views, baseViewIndex 1, into layers 1-4 of a 5-layer array (layer 0 must stay
//            untouched), with a multiview DEPTH_COMPONENT24 array attached and depth test on.
// Per case: glClear (blue) on all views, one draw whose VS uses gl_ViewID_OVR to put the quad
// in the left half (even views) or right half (odd views) and passes a view-dependent varying,
// a FS writing R=(view+1)*0.2 from gl_ViewID_OVR (multiview2) and G=view*0.25 from the varying,
// then a scissored glClear (white) of the top-right 8x8 corner. Every layer is read back.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){printf("RESULT mvprobe CHECK-FAIL line=%d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
typedef void (*FTMV)(GLenum,GLenum,GLuint,GLint,GLint,GLsizei);
static GLuint sh(GLenum t,const std::string&s){GLuint o=glCreateShader(t);const char*p=s.c_str();glShaderSource(o,1,&p,0);glCompileShader(o);GLint k;glGetShaderiv(o,GL_COMPILE_STATUS,&k);
  if(!k){char log[2048];glGetShaderInfoLog(o,sizeof log,0,log);printf("shader log: %s\n",log);}CHECK(k);return o;}
static const int W=32,H=32;
static bool near(const unsigned char*q,int r,int g,int b,int a){return abs(q[0]-r)<=3&&abs(q[1]-g)<=3&&abs(q[2]-b)<=3&&abs(q[3]-a)<=3;}
static std::string run_case(FTMV ftmv,const char*name,int views,int base,int layers,bool depth,bool&all){
  GLuint tex,dtex=0,fb,rfb;glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D_ARRAY,tex);glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,GL_RGBA8,W,H,layers);
  std::vector<unsigned char> init(W*H*4*layers);for(size_t i=0;i<init.size();i+=4){init[i]=0x11;init[i+1]=0x22;init[i+2]=0x33;init[i+3]=0xff;}
  glTexSubImage3D(GL_TEXTURE_2D_ARRAY,0,0,0,0,W,H,layers,GL_RGBA,GL_UNSIGNED_BYTE,init.data());
  glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);ftmv(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,tex,0,base,views);
  if(depth){glGenTextures(1,&dtex);glBindTexture(GL_TEXTURE_2D_ARRAY,dtex);glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,GL_DEPTH_COMPONENT24,W,H,layers);
    ftmv(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,dtex,0,base,views);}
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  char hdr[160];snprintf(hdr,sizeof hdr,"#version 300 es\n#extension GL_OVR_multiview2 : require\n");
  std::string vs=std::string(hdr)+"layout(num_views="+std::to_string(views)+") in;\nin vec2 a;out float vg;\n"
    "void main(){float side=(gl_ViewID_OVR%2u==0u)?-0.5:0.5;vg=float(gl_ViewID_OVR)*0.25;gl_Position=vec4(a.x*0.5+side,a.y,0.5,1.0);}";
  std::string fs=std::string(hdr)+"precision mediump float;in float vg;out vec4 o;\n"
    "void main(){o=vec4(float(gl_ViewID_OVR+1u)*0.2,vg,0.0,1.0);}";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));glLinkProgram(p);
  GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);CHECK(ok);glUseProgram(p);
  glViewport(0,0,W,H);glDisable(GL_SCISSOR_TEST);glClearColor(0,0,1,1);glClearDepthf(1.0f);
  glClear(GL_COLOR_BUFFER_BIT|(depth?GL_DEPTH_BUFFER_BIT:0));
  if(depth){glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);}else glDisable(GL_DEPTH_TEST);
  float quad[]={-1,-1, 1,-1, -1,1, 1,1};
  glEnableVertexAttribArray(0);glVertexAttribPointer(0,2,GL_FLOAT,0,0,quad);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
  glEnable(GL_SCISSOR_TEST);glScissor(W-8,H-8,8,8);glClearColor(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);
  if(depth)glDisable(GL_DEPTH_TEST);
  GLenum drawerr=glGetError();
  glGenFramebuffers(1,&rfb);glBindFramebuffer(GL_READ_FRAMEBUFFER,rfb);
  std::string out=std::string(" ")+name+(drawerr?":glerr="+std::to_string(drawerr):"")+":";
  std::vector<unsigned char> px(W*H*4);
  for(int l=0;l<layers;l++){
    glFramebufferTextureLayer(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,tex,0,l);
    CHECK(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px.data());
    int bad=0;const int v=l-base;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){const unsigned char*q=&px[(y*W+x)*4];bool good;
      if(v<0||v>=views) good=near(q,0x11,0x22,0x33,0xff);           // outside the view range: untouched
      else if(x>=W-8&&y>=H-8) good=near(q,255,255,255,255);          // scissored clear, every view
      else if((x<W/2)==(v%2==0)) good=near(q,(v+1)*51,v*64>255?255:v*64,0,255); // covered half
      else good=near(q,0,0,255,255);                                  // glClear, every view
      if(!good)bad++;}
    const unsigned char*c=&px[((H/4)*W+((v%2==0)?W/4:3*W/4))*4];
    bool pass=!bad&&!drawerr;all=all&&pass;
    char b[96];snprintf(b,sizeof b," L%d%s=%s(bad=%d,px=%u,%u,%u)",l,(v<0||v>=views)?"(untouched)":"",pass?"PASS":"FAIL",bad,c[0],c[1],c[2]);out+=b;}
  glBindFramebuffer(GL_FRAMEBUFFER,0);glDeleteFramebuffers(1,&fb);glDeleteFramebuffers(1,&rfb);glDeleteTextures(1,&tex);if(dtex)glDeleteTextures(1,&dtex);glDeleteProgram(p);
  return out;}
int main(){
  EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(eglInitialize(d,0,0));
  eglBindAPI(EGL_OPENGL_ES_API);const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  EGLContext c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,0,0,c));
  const char*ext=(const char*)glGetString(GL_EXTENSIONS);
  std::string e=std::string(" ")+ext+" ";bool mv=e.find(" GL_OVR_multiview ")!=std::string::npos,mv2=strstr(ext,"GL_OVR_multiview2"),mvms=strstr(ext,"GL_OVR_multiview_multisampled_render_to_texture");
  if(!mv2){printf("RESULT mvprobe unsupported OVR_multiview=%d OVR_multiview2=%d\n",mv,mv2);return 0;}
  auto ftmv=(FTMV)eglGetProcAddress("glFramebufferTextureMultiviewOVR");CHECK(ftmv);
  GLint maxv=0;glGetIntegerv(0x9631 /*GL_MAX_VIEWS_OVR*/,&maxv);
  bool all=true;std::string r=run_case(ftmv,"v2",2,0,2,false,all);r+=run_case(ftmv,"v4b1",4,1,5,true,all);
  printf("RESULT mvprobe %s max_views=%d mv_msrtt=%d gl=%x%s\n",all?"ALL=PASS":"ALL=FAIL",maxv,mvms?1:0,glGetError(),r.c_str());
  return all?0:1;}
