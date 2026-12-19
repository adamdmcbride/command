// SPDX-License-Identifier: MIT
// ES 3.2 probe for GL_EXT_shader_clock (clock2x32ARB) on V3D 7.1, where the driver counts reads
// (shader_clock.cpp). Checks, per stage, that reads in one invocation strictly increase in
// program order, including across divergent loops, and in compute and fragment shaders that all
// active lanes of a 16-lane subgroup read the same value (subgroupAllEqual, if KHR_shader_subgroup
// is exposed). Prints one line per stage and "RESULT clock fail=N".
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)

static bool sg = false;
static std::string head(){
  return std::string("#version 320 es\n#extension GL_EXT_shader_clock : require\n") +
         (sg ? "#extension GL_KHR_shader_subgroup_vote : require\n#define SG 1\n" : "#define SG 0\n") +
         "precision highp float; precision highp int;\n"
         // Each invocation: read, a divergent loop of reads, read again. ok bit0 = strictly
         // increasing; bit1 = reads outside divergence agree across the subgroup.
         "uint probe(uint id, out uvec2 span){\n"
         "  uvec2 a=clock2x32ARB(); uvec2 p=a; bool inc=true;\n"
         "  for(uint i=0u;i<id%5u;i++){ uvec2 t=clock2x32ARB();\n"
         "    inc=inc&&(t.y>p.y||(t.y==p.y&&t.x>p.x)); p=t; }\n"
         "  uvec2 b=clock2x32ARB(); inc=inc&&(b.y>p.y||(b.y==p.y&&b.x>p.x));\n"
         "  bool same=true;\n"
         "#if SG\n  same=subgroupAllEqual(b.x)&&subgroupAllEqual(b.y);\n#endif\n"
         "  span=b-a; return (inc?1u:0u)|(same?2u:0u);\n}\n";
}
static GLuint sh(GLenum t, const std::string &s){
  GLuint o=glCreateShader(t);const char*p=s.c_str();glShaderSource(o,1,&p,nullptr);glCompileShader(o);
  GLint k;glGetShaderiv(o,GL_COMPILE_STATUS,&k);
  if(!k){char l[4096];glGetShaderInfoLog(o,4096,nullptr,l);fprintf(stderr,"compile:\n%s\n%s\n",s.c_str(),l);exit(3);}
  return o;
}
static GLuint prog(std::initializer_list<GLuint> s){
  GLuint p=glCreateProgram();for(auto x:s)glAttachShader(p,x);glLinkProgram(p);
  GLint k;glGetProgramiv(p,GL_LINK_STATUS,&k);
  if(!k){char l[4096];glGetProgramInfoLog(p,4096,nullptr,l);fprintf(stderr,"link: %s\n",l);exit(3);}
  return p;
}
static int fails=0;
static void report(const char *stage,unsigned n,unsigned inc,unsigned same,bool want_same,unsigned minspan,unsigned maxspan){
  bool ok=inc==n&&(!want_same||same==n)&&minspan>=1;
  printf("%s invocations=%u increasing=%u subgroup_same=%u%s span=%u..%u %s\n",stage,n,inc,same,
         want_same?"":" (not required: one-invocation sub-group)",minspan,maxspan,ok?"PASS":"FAIL");
  if(!ok)fails++;
}
int main(){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const char *ext=(const char*)glGetString(GL_EXTENSIONS);
  bool have=strstr(ext,"GL_EXT_shader_clock")!=nullptr;
  sg=strstr(ext,"GL_KHR_shader_subgroup")!=nullptr;
  printf("renderer=%s EXT_shader_clock=%d KHR_shader_subgroup=%d EXT_shader_realtime_clock=%d\n",
         glGetString(GL_RENDERER),have,sg,strstr(ext,"GL_EXT_shader_realtime_clock")!=nullptr);
  if(!have){printf("RESULT clock fail=1 (not exposed)\n");return 1;}

  // Compute: 4 workgroups of 64.
  {
    const unsigned N=256;
    GLuint p=prog({sh(GL_COMPUTE_SHADER,head()+
      "layout(local_size_x=64) in; layout(std430,binding=0) buffer O{ uvec4 o[]; };\n"
      "void main(){ uint id=gl_GlobalInvocationID.x; uvec2 s; uint f=probe(id,s); o[id]=uvec4(f,s.x,s.y,0u);}\n")});
    GLuint b;glGenBuffers(1,&b);glBindBuffer(GL_SHADER_STORAGE_BUFFER,b);
    std::vector<unsigned> z(N*4,0);glBufferData(GL_SHADER_STORAGE_BUFFER,z.size()*4,z.data(),GL_STATIC_READ);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,b);glUseProgram(p);glDispatchCompute(N/64,1,1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    auto m=(const unsigned*)glMapBufferRange(GL_SHADER_STORAGE_BUFFER,0,N*16,GL_MAP_READ_BIT);CHECK(m);
    unsigned inc=0,same=0,lo=~0u,hi=0;
    for(unsigned i=0;i<N;i++){inc+=m[i*4]&1;same+=(m[i*4]>>1)&1;lo=std::min(lo,m[i*4+1]);hi=std::max(hi,m[i*4+1]);}
    glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
    report("compute",N,inc,same,sg,lo,hi);
  }
  // Vertex + fragment: 64x64 RGBA32UI target. The VS result rides a flat varying.
  {
    const int W=64;
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA32UI,W,W);
    GLuint f;glGenFramebuffers(1,&f);glBindFramebuffer(GL_FRAMEBUFFER,f);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t,0);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    std::string vh=head(); size_t k=vh.find("#extension GL_KHR");
    if(k!=std::string::npos){vh.erase(k,vh.find('\n',k)-k+1);} size_t q=vh.find("#define SG 1");
    if(q!=std::string::npos)vh.replace(q,12,"#define SG 0");
    GLuint p=prog({sh(GL_VERTEX_SHADER,vh+
      "flat out uvec2 vr;\nvoid main(){ uint id=uint(gl_VertexID); uvec2 s; uint f=probe(id*7u,s);\n"
      " vec2 v=vec2(float(id&1u),float(id>>1))*2.0-1.0; gl_Position=vec4(v,0.0,1.0); vr=uvec2(f,s.x);}\n"),
      sh(GL_FRAGMENT_SHADER,head()+
      "flat in uvec2 vr; layout(location=0) out uvec4 o;\n"
      "void main(){ uint id=uint(gl_FragCoord.x)+uint(gl_FragCoord.y)*64u; uvec2 s; uint f=probe(id,s); o=uvec4(f,s.x,vr);}\n")});
    glViewport(0,0,W,W);glUseProgram(p);GLuint va;glGenVertexArrays(1,&va);glBindVertexArray(va);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    std::vector<unsigned> px(W*W*4);glReadPixels(0,0,W,W,GL_RGBA_INTEGER,GL_UNSIGNED_INT,px.data());
    unsigned inc=0,same=0,lo=~0u,hi=0,vinc=0,vlo=~0u,vhi=0;
    for(int i=0;i<W*W;i++){unsigned *x=&px[i*4];inc+=x[0]&1;same+=(x[0]>>1)&1;lo=std::min(lo,x[1]);hi=std::max(hi,x[1]);
      vinc+=x[2]&1;vlo=std::min(vlo,x[3]);vhi=std::max(vhi,x[3]);}
    report("fragment",W*W,inc,same,sg,lo,hi);
    report("vertex(provoking, per pixel)",W*W,vinc,W*W,false,vlo,vhi);
  }
  printf("RESULT clock fail=%d gl=%x\n",fails,glGetError());
  return fails!=0;
}
