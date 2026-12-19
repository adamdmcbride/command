// SPDX-License-Identifier: MIT
// Pi 5 hw lane: vertex-stream probe. A GS emits 4 points per input point;
// transform feedback captures one float per vertex. With the driver's
// V3D_PROBE_TF_STREAM (TF spec "Stream number") and V3D_PROBE_GS_HDR_OR
// (raw GS vertex-header bits) the capture count shows whether the hardware
// filters captured vertices by stream, and which header bits carry it.
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
int main(){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::string V="#version 320 es\n";
  std::string vs=V+"void main(){gl_Position=vec4(0,0,0,1);}\n";
  std::string gs=V+"layout(points) in; layout(points, max_vertices=4) out; out float v;\n"
                   "void main(){for(int i=0;i<4;i++){v=float(i+1);gl_Position=vec4(0,0,0,1);EmitVertex();EndPrimitive();}}\n";
  std::string fs=V+"precision mediump float; out vec4 o; void main(){o=vec4(1);}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_GEOMETRY_SHADER,gs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  const char*vv[]={"v"};glTransformFeedbackVaryings(p,1,vv,GL_INTERLEAVED_ATTRIBS);glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);CHECK(ok);
  GLuint vao,buf,q,q2;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  glGenBuffers(1,&buf);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);
  float init[16];for(float &x:init)x=-7;glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof init,init,GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf);
  glGenQueries(1,&q);glGenQueries(1,&q2);glUseProgram(p);glEnable(GL_RASTERIZER_DISCARD);
  glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);glBeginQuery(GL_PRIMITIVES_GENERATED,q2);
  glBeginTransformFeedback(GL_POINTS);glDrawArrays(GL_POINTS,0,1);glEndTransformFeedback();
  glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);glEndQuery(GL_PRIMITIVES_GENERATED);
  GLuint w=0,g=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&w);glGetQueryObjectuiv(q2,GL_QUERY_RESULT,&g);
  float *m=(float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof init,GL_MAP_READ_BIT);CHECK(m);
  printf("GSPROBE stream=%s hdr_or=%s written=%u generated=%u buf=",getenv("V3D_PROBE_TF_STREAM")?:"-",getenv("V3D_PROBE_GS_HDR_OR")?:"-",w,g);
  for(int i=0;i<8;i++){printf("%g ",m[i]);}
  printf("gl=%x\n",glGetError());
  return 0;
}
