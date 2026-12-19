// SPDX-License-Identifier: MIT
// ES 3.2: tessellation program captured with transform feedback, then glMapBufferRange.
// Mirrors KHR-GLES3x.core.tessellation_shader.tessellation_control_to_tessellation_evaluation.
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const char*src){GLuint s=glCreateShader(t);glShaderSource(s,1,&src,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
int main(int argc,char**argv){
  bool point=argc>1&&!strcmp(argv[1],"point");
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const char*vs="#version 320 es\nvoid main(){gl_Position=vec4(float(gl_VertexID),0.0,0.0,1.0);}\n";
  const char*tcs="#version 320 es\nlayout(vertices=1) out;\nout vec4 tc[];\nvoid main(){tc[gl_InvocationID]=vec4(1.0,2.0,3.0,4.0)+gl_in[gl_InvocationID].gl_Position;\n"
   "gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelOuter[3]=1.0;gl_TessLevelInner[0]=1.0;gl_TessLevelInner[1]=1.0;\n"
   "gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;}\n";
  char tes[512]; snprintf(tes,sizeof tes,"#version 320 es\nlayout(isolines%s) in;\nin vec4 tc[];\nout vec4 r;\nvoid main(){r=tc[0]+vec4(gl_TessCoord,0.0);gl_Position=gl_in[0].gl_Position;}\n",point?",point_mode":"");
  const char*fs="#version 320 es\nprecision highp float;\nout vec4 o;\nvoid main(){o=vec4(1.0);}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_TESS_CONTROL_SHADER,tcs));
  glAttachShader(p,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  const char*v[]={"r"};glTransformFeedbackVaryings(p,1,v,GL_INTERLEAVED_ATTRIBS);glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);return 4;}
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,4,4);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  GLuint vao,buf,q;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenBuffers(1,&buf);
  glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,1024,nullptr,GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf);glUseProgram(p);glPatchParameteri(GL_PATCH_VERTICES,1);
  glGenQueries(1,&q);glEnable(GL_RASTERIZER_DISCARD);
  printf("before gl=%x\n",glGetError());
  glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);
  glBeginTransformFeedback(point?GL_POINTS:GL_LINES);printf("begin gl=%x\n",glGetError());
  glDrawArrays(GL_PATCHES,0,2);printf("draw gl=%x\n",glGetError());
  glEndTransformFeedback();printf("end gl=%x\n",glGetError());
  glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
  GLuint n=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&n);printf("primitives=%u gl=%x\n",n,glGetError());
  GLint mapped=0;glGetBufferParameteriv(GL_TRANSFORM_FEEDBACK_BUFFER,GL_BUFFER_MAPPED,&mapped);printf("mapped_before=%d\n",mapped);
  void*m=glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,64,GL_MAP_READ_BIT);printf("map=%s gl=%x\n",m?"ok":"null",glGetError());
  if(m){float*f=(float*)m;printf("data %g %g %g %g\n",f[0],f[1],f[2],f[3]);glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);}
  printf("END\n");return 0;
}
