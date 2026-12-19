// SPDX-License-Identifier: MIT
// Pi 5 hw lane: gl_PointSize written by a point_mode TES that is the last geometry stage
// (CTS tessellation_geometry_interaction.point_size.evaluation_set). Draws one patch whose TES puts a
// single point at the centre of a 16x16 FBO with gl_PointSize = 4 and counts the lit pixels (want 16).
//   psizprobe [size=4]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[4096]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
int main(int argc,char**argv){
  const float sz=argc>1?atof(argv[1]):4.0f;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const std::string V="#version 320 es\nprecision highp float;\n";
  std::string vs=V+"void main(){gl_Position=vec4(0.0625,0.0625,0,1);}\n";
  std::string tcs="#version 320 es\n#extension GL_EXT_tessellation_point_size : require\nprecision highp float;\n"+std::string("layout(vertices=3) out;\nvoid main(){gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;\n"
    " gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelInner[0]=1.0;}\n");
  char tb[512];snprintf(tb,sizeof tb,"layout(triangles,point_mode) in;\nvoid main(){if(gl_TessCoord.x<0.99)gl_Position=vec4(-2,0,0,1);else gl_Position=gl_in[0].gl_Position;gl_PointSize=%f;}\n",sz);
  std::string tes="#version 320 es\n#extension GL_EXT_tessellation_point_size : require\nprecision highp float;\n"+std::string(tb), fs=V+"out vec4 o;void main(){o=vec4(1);}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_TESS_CONTROL_SHADER,tcs));
  glAttachShader(p,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[4096]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);return 4;}
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,16,16);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);glViewport(0,0,16,16);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(p);glPatchParameteri(GL_PATCH_VERTICES,3);glDrawArrays(GL_PATCHES,0,3);
  std::vector<unsigned char> px(16*16*4);glReadPixels(0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,px.data());
  int lit=0;for(int i=0;i<256;i++)lit+=px[i*4]>0;
  const int want=(int)(sz*sz);
  printf("PSIZ size=%g lit=%d want=%d gl=%x %s\n",sz,lit,want,glGetError(),lit==want?"PASS":"FAIL");
  return 0;
}
