// SPDX-License-Identifier: MIT
// Pi 5 hw lane: primitive restart inside a GL_PATCHES index stream (CTS gl_InvocationID_PatchVerticesIn_PrimitiveID).
// Usage: restartprobe [restart=1] [instances=1]. Patches of 4; indices 0..7, 0xFF, 8..15, 0xFF, 16..23 (unsigned byte).
// With restart honoured: 6 patches (ids 0-3,4-7,8-11,...). Prints each patch the TCS saw. (derived from tessio.cpp)
// Patches of N input vertices, TCS with M output vertices. Each TCS invocation i writes
//   v[i] = (i, gl_PrimitiveID, in_x[i % N], in_x[N-1])      in_x = float(gl_VertexID) from the VS
// The TES (triangles, point_mode, levels 1: 3 vertices per patch) checks every v[k] and
// captures, by transform feedback: (first bad k or -1, the bad v[k] .xyzw, gl_PrimitiveID).
// Usage: tessio N M [patches=4] [extra=0: extra per-vertex vec4 outputs to grow the TCS segment]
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
  int R=argc>1?atoi(argv[1]):1, I=argc>2?atoi(argv[2]):1, N=4, P=8*I;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::string V="#version 320 es\nprecision highp float;\n";
  // Each VS invocation passes its gl_VertexID; the TCS records the ids it got, its primitive id and patch size.
  std::string vs=V+"flat out int vid;void main(){vid=gl_VertexID;gl_Position=vec4(0,0,0,1);}\n";
  std::string tcs=V+"layout(vertices=1) out;\nflat in int vid[];\npatch out vec4 ids;patch out float pr;\n"
    "void main(){ids=vec4(vid[0],vid[1],vid[2],vid[3]);pr=float(gl_PrimitiveID);gl_out[gl_InvocationID].gl_Position=vec4(0);"
    "gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelInner[0]=1.0;}\n";
  std::string tes=V+"layout(triangles,point_mode) in;\npatch in vec4 ids;patch in float pr;\nout float r_bad;out vec4 r_got;out float r_prim;\n"
    "void main(){r_bad=float(gl_PrimitiveID);r_got=ids;r_prim=pr;gl_Position=vec4(gl_TessCoord,1);}\n";
  std::string fs=V+"out vec4 o;void main(){o=vec4(1);}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_TESS_CONTROL_SHADER,tcs));
  glAttachShader(p,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  const char*vv[]={"r_bad","r_got","r_prim"};glTransformFeedbackVaryings(p,3,vv,GL_INTERLEAVED_ATTRIBS);glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[4096]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);return 4;}
  GLuint vao,buf,q;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  const int nv=P*3, per=6; std::vector<float> init(nv*per,-9.0f);
  glGenBuffers(1,&buf);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,init.size()*4,init.data(),GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf);glUseProgram(p);glPatchParameteri(GL_PATCH_VERTICES,N);
  {GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,4,4);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);}
  glEnable(GL_RASTERIZER_DISCARD);glGenQueries(1,&q);
  glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);glBeginTransformFeedback(GL_POINTS);
  {const unsigned char ix[]={0,1,2,3,4,5,6,7,255,8,9,10,11,12,13,14,15,255,16,17,18,19,20,21,22,23};GLuint eb;glGenBuffers(1,&eb);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,eb);glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof ix,ix,GL_STATIC_DRAW);
   if(R)glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);if(I>1)glDrawElementsInstanced(GL_PATCHES,sizeof ix,GL_UNSIGNED_BYTE,nullptr,I);else glDrawElements(GL_PATCHES,sizeof ix,GL_UNSIGNED_BYTE,nullptr);}glEndTransformFeedback();glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
  GLuint w=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&w);
  float *m=(float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,init.size()*4,GL_MAP_READ_BIT);CHECK(m);
  for(int i=0;i<nv;i+=3){float *r=&m[i*per];printf("  patch slot %d: tes_prim=%g tcs_prim=%g ids=(%g %g %g %g)\n",i/3,r[0],r[5],r[1],r[2],r[3],r[4]);}
  printf("RESTARTPROBE restart=%d inst=%d written=%u (want %d) gl=%x\n",R,I,w,6*3*I,glGetError());
  return 0;
}
