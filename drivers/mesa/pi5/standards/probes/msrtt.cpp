// SPDX-License-Identifier: MIT
// EXT_multisampled_render_to_texture check, surfaceless EGL + ES 3.2.
// Draws a half-covering triangle into a single-sampled RGBA8 texture through a 4x
// FramebufferTexture2DMultisampleEXT attachment (with a 4x renderbuffer depth), flushes,
// draws a second triangle in a new job, and reads back. Expects: edge pixels with partial
// coverage (resolve happened), interior pixels exact, and the first triangle preserved after
// the second job (the reload of the single-sampled texture into the 4x tile buffer works).
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){printf("CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const char*s){GLuint o=glCreateShader(t);glShaderSource(o,1,&s,0);glCompileShader(o);GLint k;glGetShaderiv(o,GL_COMPILE_STATUS,&k);CHECK(k);return o;}
int main(){
  EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(eglInitialize(d,0,0));
  eglBindAPI(EGL_OPENGL_ES_API);const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  EGLContext c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,0,0,c));
  const char*ext=(const char*)glGetString(GL_EXTENSIONS);
  if(!strstr(ext,"GL_EXT_multisampled_render_to_texture")){printf("RESULT msrtt unsupported\n");return 0;}
  auto ftms=(PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC)eglGetProcAddress("glFramebufferTexture2DMultisampleEXT");
  auto rbms=(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEEXTPROC)eglGetProcAddress("glRenderbufferStorageMultisampleEXT");
  CHECK(ftms&&rbms);
  GLint maxs=0;glGetIntegerv(GL_MAX_SAMPLES_EXT,&maxs);
  const int W=64,H=64;GLuint tex,rb,fb;glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,W,H);
  glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);ftms(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0,4);
  glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);rbms(GL_RENDERBUFFER,4,GL_DEPTH24_STENCIL8,W,H);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  GLint samples=0;glGetIntegerv(GL_SAMPLES,&samples);
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,"#version 300 es\nin vec2 a;void main(){gl_Position=vec4(a,0.5,1);}"));
  glAttachShader(p,sh(GL_FRAGMENT_SHADER,"#version 300 es\nprecision mediump float;uniform vec4 col;out vec4 o;void main(){o=col;}"));glLinkProgram(p);glUseProgram(p);
  glViewport(0,0,W,H);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glEnable(GL_DEPTH_TEST);
  float t1[]={-1,-1, 1,-1, -1,1}; float t2[]={1,1, -1,1, 1,-1};
  glEnableVertexAttribArray(0);glVertexAttribPointer(0,2,GL_FLOAT,0,0,t1);glUniform4f(glGetUniformLocation(p,"col"),1,0,0,1);glDrawArrays(GL_TRIANGLES,0,3);
  glFinish();
  glVertexAttribPointer(0,2,GL_FLOAT,0,0,t2);glUniform4f(glGetUniformLocation(p,"col"),0,0,1,1);glDrawArrays(GL_TRIANGLES,0,3);
  std::vector<unsigned char> px(W*H*4);glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px.data());
  int partial=0,bad=0;
  for(int y=0;y<H;y++)for(int x=0;x<W;x++){unsigned char*q=&px[(y*W+x)*4];
    bool diag = x+y==W-1;  // pixels crossed by the shared diagonal
    if(diag){ if(q[0]>8&&q[0]<247) partial++; }
    else if(x+y<W-1){ if(!(q[0]==255&&q[2]==0)) bad++; }   // first triangle only (kept across the job)
    else { if(!(q[2]==255&&q[0]==0)) bad++; } }
  unsigned char*m=&px[((H/2)*W+(W/2-1))*4];
  printf("RESULT msrtt max_samples=%d GL_SAMPLES=%d diag_partial=%d/%d bad=%d mid=%u,%u,%u gl=%x\n",maxs,samples,partial,W,bad,m[0],m[1],m[2],glGetError());
  return 0;}
