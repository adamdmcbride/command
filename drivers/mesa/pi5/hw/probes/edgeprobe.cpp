// SPDX-License-Identifier: MIT
// Pi 5 hw lane: shared-edge probe for the hardware tessellator (CTS common_edge cracks).
// Two patches in one draw share an edge. Patch p gets its own inner level and its own outer levels,
// except the shared edge, whose outer level is L in both. The TES (point_mode) writes gl_TessCoord and
// gl_PrimitiveID to transform feedback. The probe prints the shared-edge coordinates of both patches,
// in the shared edge's own parameter, and says whether the two sets are identical.
//   triangles: shared edge u == 0 (outer[0]), parameter v.
//   quads:     shared edge u == 0 (outer[0]), parameter v.
// Usage: edgeprobe tri|quad equal|odd|even L I0 I1 [V=0: 1 = verbose, print every coordinate]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[4096]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
int main(int argc,char**argv){
  if(argc<6){fprintf(stderr,"usage: edgeprobe tri|quad equal|odd|even L I0 I1 [V]\n");return 1;}
  const bool quad=!strcmp(argv[1],"quad");
  const std::string sp=!strcmp(argv[2],"odd")?"fractional_odd_spacing":!strcmp(argv[2],"even")?"fractional_even_spacing":"equal_spacing";
  const float L=atof(argv[3]), I0=atof(argv[4]), I1=atof(argv[5]); const int V=argc>6?atoi(argv[6]):0;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const std::string Vh="#version 320 es\nprecision highp float;\n";
  const int n=quad?4:3;
  std::string vs=Vh+"void main(){gl_Position=vec4(0,0,0,1);}\n";
  // Patch 0: inner I0, other outers 2 and 3. Patch 1: inner I1, other outers 5 and 7. Shared outer[0] = L.
  char lv[512];snprintf(lv,sizeof lv,
    " bool p1=gl_PrimitiveID==1;\n gl_TessLevelOuter[0]=%f;gl_TessLevelOuter[1]=p1?5.0:2.0;gl_TessLevelOuter[2]=p1?7.0:3.0;gl_TessLevelOuter[3]=p1?4.0:6.0;\n"
    " gl_TessLevelInner[0]=p1?%f:%f;gl_TessLevelInner[1]=p1?%f:%f;\n",L,I1,I0,I1+1.0f,I0+1.0f);
  std::string tcs=Vh+"layout(vertices="+std::to_string(n)+") out;\nvoid main(){\n gl_out[gl_InvocationID].gl_Position=vec4(0,0,0,1);\n"+lv+"}\n";
  std::string tes=Vh+"layout("+std::string(quad?"quads":"triangles")+","+sp+",point_mode) in;\nout vec4 r;\n"
    "void main(){r=vec4(gl_TessCoord,float(gl_PrimitiveID));gl_Position=vec4(0,0,0,1);}\n";
  std::string fs=Vh+"out vec4 o;void main(){o=vec4(1);}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_TESS_CONTROL_SHADER,tcs));
  glAttachShader(p,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  const char*vv[]={"r"};glTransformFeedbackVaryings(p,1,vv,GL_INTERLEAVED_ATTRIBS);glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[4096]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);return 4;}
  GLuint vao,buf,q;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  const int cap=20000; std::vector<float> init(cap*4,-9.0f);
  glGenBuffers(1,&buf);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,init.size()*4,init.data(),GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf);glUseProgram(p);glPatchParameteri(GL_PATCH_VERTICES,n);
  {GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,4,4);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);}
  glEnable(GL_RASTERIZER_DISCARD);glGenQueries(1,&q);
  glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);glBeginTransformFeedback(GL_POINTS);
  glDrawArrays(GL_PATCHES,0,2*n);glEndTransformFeedback();glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
  GLuint w=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&w);CHECK(w<=(GLuint)cap);
  float *m=(float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,w*16,GL_MAP_READ_BIT);CHECK(m);
  std::vector<float> e[2]; int cnt[2]={0,0}, near0[2]={0,0}, badz=0;
  for(GLuint i=0;i<w;i++){float *r=&m[i*4];int pid=(int)r[3];if(pid<0||pid>1)continue;cnt[pid]++;
    if(V)printf("V p=%d %.9g %.9g %.9g\n",pid,r[0],r[1],r[2]);
    if(!quad&&r[0]+r[1]+r[2]!=1.0f)badz++;
    if(r[0]==0.0f)e[pid].push_back(r[1]); else if(r[0]<1e-5f)near0[pid]++;}
  for(auto &x:e)std::sort(x.begin(),x.end());
  printf("EDGE %s %s L=%g I0=%g I1=%g written=%u per_patch=%d/%d edge_pts=%zu/%zu near0=%d/%d sum!=1:%d gl=%x\n",
    argv[1],argv[2],L,I0,I1,w,cnt[0],cnt[1],e[0].size(),e[1].size(),near0[0],near0[1],badz,glGetError());
  bool same=e[0]==e[1];
  if(!same){size_t k=std::max(e[0].size(),e[1].size());
    for(size_t i=0;i<k&&i<40;i++)printf("  %2zu  p0 %.9g  p1 %.9g\n",i,i<e[0].size()?e[0][i]:-1.f,i<e[1].size()?e[1][i]:-1.f);}
  printf("RESULT %s\n",same?"SAME":"DIFFER");
  return 0;
}
