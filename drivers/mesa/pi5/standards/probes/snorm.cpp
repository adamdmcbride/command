// SPDX-License-Identifier: MIT
// ES 3.2 probe of GL_EXT_render_snorm on V3D: for R8/RG8/RGBA8/R16/RG16/RGBA16 _SNORM render
// targets, checks FBO completeness, a clear, a draw, an additive blend over a clear and a
// 4x MSAA resolve; reads back with glReadPixels(RGBA, BYTE|SHORT).
// Prints one line per format and case, and "RESULT snorm fail=N".
#include <GLES3/gl32.h>
#ifndef GL_R16_SNORM_EXT
#define GL_R16_SNORM_EXT 0x8F98
#define GL_RG16_SNORM_EXT 0x8F99
#define GL_RGBA16_SNORM_EXT 0x8F9B
#endif
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const char*src){GLuint s=glCreateShader(t);glShaderSource(s,1,&src,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
struct F{const char*name;GLenum ifmt,fmt,type;int ch,bits;};
static int fails=0;
static bool readcheck(const F&f,const char*cas,const float*want,int W,int H){
  int bpc=f.bits/8; std::vector<unsigned char> buf(W*H*4*bpc);
  glReadPixels(0,0,W,H,GL_RGBA,f.bits==8?GL_BYTE:GL_SHORT,buf.data());
  GLenum e=glGetError(); if(e){printf("SNORM %s %s readpixels gl=%x FAIL\n",f.name,cas,e);fails++;return false;}
  float scale=(1<<(f.bits-1))-1; int bad=0; float got[4]{};
  for(int p=0;p<W*H;p++)for(int c=0;c<4;c++){
    int v=f.bits==8?(int)((signed char*)buf.data())[p*4+c]:(int)((short*)buf.data())[p*4+c];
    float w=c<f.ch?want[c]:(c==3?1.f:0.f); float g=std::max(-1.f,v/scale);
    if(p==0)got[c]=g; if(std::fabs(g-w)>1.5f/scale)bad++;}
  printf("SNORM %s %s got=(%.4f %.4f %.4f %.4f) want=(%.4f %.4f %.4f %.4f) %s\n",f.name,cas,got[0],got[1],got[2],got[3],
    want[0],f.ch>1?want[1]:0,f.ch>2?want[2]:0,f.ch>3?want[3]:1,bad?"FAIL":"ok");
  if(bad)fails++; return !bad;}
int main(){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const char*ext=(const char*)glGetString(GL_EXTENSIONS);
  bool has=ext&&strstr(ext,"GL_EXT_render_snorm"); printf("EXT_render_snorm %s\n",has?"yes":"no"); if(!has){printf("RESULT snorm fail=1\n");return 1;}
  const F fs[]={{"R8",GL_R8_SNORM,GL_RED,GL_BYTE,1,8},{"RG8",GL_RG8_SNORM,GL_RG,GL_BYTE,2,8},{"RGBA8",GL_RGBA8_SNORM,GL_RGBA,GL_BYTE,4,8},
    {"R16",GL_R16_SNORM_EXT,GL_RED,GL_SHORT,1,16},{"RG16",GL_RG16_SNORM_EXT,GL_RG,GL_SHORT,2,16},{"RGBA16",GL_RGBA16_SNORM_EXT,GL_RGBA,GL_SHORT,4,16}};
  GLuint vs=sh(GL_VERTEX_SHADER,"#version 300 es\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0;gl_Position=vec4(p,0,1);}\n");
  GLuint fsh=sh(GL_FRAGMENT_SHADER,"#version 300 es\nprecision highp float;uniform vec4 col;out vec4 o;void main(){o=col;}\n");
  GLuint pr=glCreateProgram();glAttachShader(pr,vs);glAttachShader(pr,fsh);glLinkProgram(pr);glUseProgram(pr);GLint ucol=glGetUniformLocation(pr,"col");
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  const int W=16,H=8;
  for(const F&f:fs){
    GLuint t,fb;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexStorage2D(GL_TEXTURE_2D,1,f.ifmt,W,H);
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t,0);
    GLenum st=glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if(st!=GL_FRAMEBUFFER_COMPLETE){printf("SNORM %s incomplete 0x%x FAIL\n",f.name,st);fails++;continue;}
    glViewport(0,0,W,H);glDisable(GL_BLEND);
    const float cl[4]={-1.f,-0.5f,0.25f,1.f}; glClearBufferfv(GL_COLOR,0,cl); readcheck(f,"clear",cl,W,H);
    const float dr[4]={0.5f,-0.75f,-1.f,0.125f}; glUniform4fv(ucol,1,dr); glDrawArrays(GL_TRIANGLE_STRIP,0,4); readcheck(f,"draw",dr,W,H);
    const float c2[4]={-0.5f,0.25f,0.5f,-0.25f}; glClearBufferfv(GL_COLOR,0,c2);
    const float ad[4]={0.25f,0.5f,-0.75f,0.5f}; glEnable(GL_BLEND);glBlendFunc(GL_ONE,GL_ONE);glUniform4fv(ucol,1,ad);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4); glDisable(GL_BLEND);
    float sum[4]; for(int i=0;i<4;i++)sum[i]=std::max(-1.f,std::min(1.f,c2[i]+ad[i])); readcheck(f,"blend",sum,W,H);
    // 4x MSAA renderbuffer, half-covered pixels resolve to the average.
    GLint samples=0; glGetInternalformativ(GL_RENDERBUFFER,f.ifmt,GL_SAMPLES,1,&samples);
    if(samples>=4){
      GLuint rb,mfb;glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorageMultisample(GL_RENDERBUFFER,4,f.ifmt,W,H);
      glGenFramebuffers(1,&mfb);glBindFramebuffer(GL_FRAMEBUFFER,mfb);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
      st=glCheckFramebufferStatus(GL_FRAMEBUFFER);
      if(st!=GL_FRAMEBUFFER_COMPLETE){printf("SNORM %s msaa incomplete 0x%x FAIL\n",f.name,st);fails++;}
      else{const float m[4]={0.5f,-0.5f,1.f,-1.f}; glClearBufferfv(GL_COLOR,0,m);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,mfb);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);
        glBlitFramebuffer(0,0,W,H,0,0,W,H,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER,fb); readcheck(f,"msaa-resolve",m,W,H);}
      glDeleteFramebuffers(1,&mfb);glDeleteRenderbuffers(1,&rb);
    } else printf("SNORM %s msaa samples=%d (not multisample-renderable)\n",f.name,samples);
    glBindFramebuffer(GL_FRAMEBUFFER,0);glDeleteFramebuffers(1,&fb);glDeleteTextures(1,&t);
  }
  printf("RESULT snorm fail=%d\n",fails); return fails?1:0;}
