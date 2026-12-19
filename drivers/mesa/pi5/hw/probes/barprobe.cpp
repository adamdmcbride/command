// SPDX-License-Identifier: MIT
// Pi 5 hw lane: TCS barrier probe (CTS shader_input_output.barrier, reduced). M output vertices;
// a[id]=id; barrier; one invocation sets the patch output; barrier; t = pa + a[id+1]; barrier; a[id]=t.
// The TES checks a[k] == 0.5 + (k+1)%M (pass when M>5). Usage: barprobe M [patches=4]
// (derived from tessio.cpp)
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
  int M=argc>1?atoi(argv[1]):32, P=argc>2?atoi(argv[2]):4, N=3, X=0;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::string V="#version 320 es\nprecision highp float;\n";
  std::string vs=V+"void main(){gl_Position=vec4(0,0,0,1);}\n";
  const std::string Ms=std::to_string(M);
  std::string tcs=V+"layout(vertices="+Ms+") out;\nout float a[];\npatch out float pa;\n"
    "void main(){\n int id=gl_InvocationID;\n a[gl_InvocationID]=float(gl_InvocationID);\n pa=0.0;\n barrier();\n if(id==5%"+Ms+")pa=0.5;\n barrier();\n"
    " float t=pa+a[(id+1)%"+Ms+"];\n barrier();\n a[gl_InvocationID]=t;\n"
    " gl_out[gl_InvocationID].gl_Position=vec4(0,0,0,1);\n gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelInner[0]=1.0;\n}\n";
  std::string tes=V+"layout(triangles,point_mode) in;\nin float a[];\npatch in float pa;\nout float r_bad;out vec4 r_got;out float r_prim;\n"
    "void main(){\n float bad=-1.0;vec4 got=vec4(0);\n"
    " for(int k=0;k<"+Ms+";k++){float want=0.5+float((k+1)%"+Ms+");if(bad<0.0&&a[k]!=want){bad=float(k);got=vec4(a[k],want,pa,0);}}\n"
    " r_bad=bad;r_got=got;r_prim=float(gl_PrimitiveID);gl_Position=vec4(gl_TessCoord,1);\n}\n";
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
  glDrawArrays(GL_PATCHES,0,N*P);glEndTransformFeedback();glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
  GLuint w=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&w);
  float *m=(float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,init.size()*4,GL_MAP_READ_BIT);CHECK(m);
  int bad=0;
  for(int i=0;i<nv;i++){float *r=&m[i*per];if(r[0]!=-1.0f){if(bad<6)printf("BAD vtx=%d prim=%g k=%g got=(%g %g %g %g)\n",i,r[5],r[0],r[1],r[2],r[3],r[4]);bad++;}}
  printf("BARPROBE N=%d M=%d P=%d X=%d written=%u bad=%d gl=%x %s\n",N,M,P,X,w,bad,glGetError(),bad||w!=(unsigned)nv?"FAIL":"PASS");
  return 0;
}
