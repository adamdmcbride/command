// SPDX-License-Identifier: MIT
// ES 3.2 probe of KHR-GLES3x tessellation_control_to_tessellation_evaluation
// .gl_MaxPatchVertices_Position_PointSize (esextcTessellationShaderTCTE.cpp):
// empty VS, 1-vertex patches, TCS with vertices = GL_MAX_PATCH_VERTICES writing gl_Position,
// gl_PointSize and a block per vertex, TES that writes no gl_Position and sums gl_in[] into
// XFB outputs, rasterizer discard. Checks the first captured vertex.
//   tcte32 [isolines|quads|triangles] [point|fill] [pointsize|nopointsize] [program|pipeline]
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
static void link(GLuint p){glLinkProgram(p);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);
 if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);exit(4);}}
int main(int argc,char**argv){
  std::string mode=argc>1?argv[1]:"isolines";
  bool point=argc>2&&!strcmp(argv[2],"point"), psize=!(argc>3&&!strcmp(argv[3],"nopointsize")),
       pipe=argc>4&&!strcmp(argv[4],"pipeline");
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  GLint maxv=0;glGetIntegerv(GL_MAX_PATCH_VERTICES,&maxv);
  const std::string V="#version 320 es\n", N=std::to_string(maxv);
  const std::string PS=psize?"#extension GL_EXT_tessellation_point_size : require\n":"";
  const std::string inpv=psize?"in gl_PerVertex{vec4 gl_Position;float gl_PointSize;}gl_in[];\n":"in gl_PerVertex{vec4 gl_Position;}gl_in[];\n";
  std::string vs=V+(psize?"out gl_PerVertex{vec4 gl_Position;float gl_PointSize;};\n":"out gl_PerVertex{vec4 gl_Position;};\n")+"void main(){}\n";
  std::string tcs=V+PS+"layout(vertices="+N+") out;\n"+inpv+
    (psize?"out gl_PerVertex{vec4 gl_Position;float gl_PointSize;}gl_out[];\n":"out gl_PerVertex{vec4 gl_Position;}gl_out[];\n")+
    "out OUT_TC{vec2 value1;ivec4 value2;}result[];\nvoid main(){\n"+
    (psize?" gl_out[gl_InvocationID].gl_PointSize=1.0/float(gl_InvocationID+1);\n":"")+
    " gl_out[gl_InvocationID].gl_Position=vec4(float(gl_InvocationID*4+0),float(gl_InvocationID*4+1),float(gl_InvocationID*4+2),float(gl_InvocationID*4+3));\n"
    " result[gl_InvocationID].value1=vec2(1.0/float(gl_InvocationID+1),1.0/float(gl_InvocationID+2));\n"
    " result[gl_InvocationID].value2=ivec4(gl_InvocationID+1,gl_InvocationID+2,gl_InvocationID+3,gl_InvocationID+4);\n"
    " gl_TessLevelInner[0]=1.0;gl_TessLevelInner[1]=1.0;gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;gl_TessLevelOuter[2]=1.0;gl_TessLevelOuter[3]=1.0;\n}\n";
  std::string tes=V+PS+"layout("+mode+(point?", point_mode":"")+") in;\n"+inpv+
    (psize?"out gl_PerVertex{vec4 gl_Position;float gl_PointSize;};\n":"out gl_PerVertex{vec4 gl_Position;};\n")+
    "in OUT_TC{vec2 value1;ivec4 value2;}tc_data[];\n"+(psize?"out float te_pointsize;\n":"")+
    "out vec4 te_position;\nout vec2 te_value1;\nflat out ivec4 te_value2;\nvoid main(){\n"+(psize?" te_pointsize=0.0;\n":"")+
    " te_position=vec4(0.0);te_value1=vec2(0.0);te_value2=ivec4(0);\n for(int n=0;n<"+N+";++n){\n"+
    (psize?"  te_pointsize+=gl_in[n].gl_PointSize;\n":"")+
    "  te_position+=gl_in[n].gl_Position;\n  te_value1+=tc_data[n].value1;\n  te_value2+=tc_data[n].value2;\n }\n}\n";
  std::string fs=V+"precision highp float;\nlayout(location=0) out vec4 col;\n"+(psize?"in float te_pointsize;\n":"")+
    "in vec4 te_position;\nin vec2 te_value1;\nflat in ivec4 te_value2;\nvoid main(){col=vec4(1.0);}\n";
  const char *pv[]={"te_pointsize","te_position","te_value1","te_value2"};
  const char **vars=psize?pv:pv+1; int nv=psize?4:3;
  GLuint po=0,pp=0;
  if(!pipe){
    po=glCreateProgram();glAttachShader(po,sh(GL_VERTEX_SHADER,vs));glAttachShader(po,sh(GL_TESS_CONTROL_SHADER,tcs));
    glAttachShader(po,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(po,sh(GL_FRAGMENT_SHADER,fs));
    glTransformFeedbackVaryings(po,nv,vars,GL_INTERLEAVED_ATTRIBS);link(po);glUseProgram(po);
  }else{
    GLuint p[4];GLenum t[4]={GL_VERTEX_SHADER,GL_TESS_CONTROL_SHADER,GL_TESS_EVALUATION_SHADER,GL_FRAGMENT_SHADER};
    const std::string *src[4]={&vs,&tcs,&tes,&fs};
    GLbitfield bit[4]={GL_VERTEX_SHADER_BIT,GL_TESS_CONTROL_SHADER_BIT,GL_TESS_EVALUATION_SHADER_BIT,GL_FRAGMENT_SHADER_BIT};
    glGenProgramPipelines(1,&pp);
    for(int i=0;i<4;i++){p[i]=glCreateProgram();glProgramParameteri(p[i],GL_PROGRAM_SEPARABLE,GL_TRUE);
      glAttachShader(p[i],sh(t[i],*src[i]));if(i==2)glTransformFeedbackVaryings(p[i],nv,vars,GL_INTERLEAVED_ATTRIBS);
      link(p[i]);glUseProgramStages(pp,bit[i],p[i]);}
    glBindProgramPipeline(pp);
  }
  GLuint vao,bo;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  const int stride=(psize?1:0)+4+2+4; const int bo_size=4*stride*64;
  glGenBuffers(1,&bo);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,bo);glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,bo_size,nullptr,GL_STATIC_DRAW);
  glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,bo);
  glPatchParameteri(GL_PATCH_VERTICES,1);glEnable(GL_RASTERIZER_DISCARD);
  GLenum tf=point?GL_POINTS:mode=="isolines"?GL_LINES:GL_TRIANGLES;
  glBeginTransformFeedback(tf);glDrawArrays(GL_PATCHES,0,1);glEndTransformFeedback();
  GLenum e1=glGetError();
  const float *f=(const float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,bo_size,GL_MAP_READ_BIT);
  GLenum e2=glGetError();
  if(!f){printf("RESULT tcte32 %s %s %s %s map=0 gl=%x/%x\n",mode.c_str(),point?"point":"fill",psize?"ps":"nops",pipe?"pipeline":"program",e1,e2);return 1;}
  double eps=0, ps=0, pos[4]={0,0,0,0}, v1[2]={0,0}; int v2[4]={0,0,0,0};
  for(int n=0;n<maxv;n++){ps+=1.0/(n+1);for(int k=0;k<4;k++){pos[k]+=n*4+k;v2[k]+=n+1+k;}v1[0]+=1.0/(n+1);v1[1]+=1.0/(n+2);}
  int o=0; bool ok=true;
  if(psize){ok&=fabs(f[0]-ps)<1e-3;o=1;}
  for(int k=0;k<4;k++)ok&=f[o+k]==(float)pos[k];
  ok&=fabs(f[o+4]-v1[0])<1e-3&&fabs(f[o+5]-v1[1])<1e-3;
  const int *iv=(const int*)(f+o+6);for(int k=0;k<4;k++)ok&=iv[k]==v2[k];
  printf("RESULT tcte32 %s %s %s %s max=%d ok=%d got_ps=%g want_ps=%g got_pos=%g,%g,%g,%g want_pos=%g,%g,%g,%g got_v2=%d want_v2=%d gl=%x/%x\n",
    mode.c_str(),point?"point":"fill",psize?"ps":"nops",pipe?"pipeline":"program",maxv,ok,psize?f[0]:0.0,ps,
    f[o],f[o+1],f[o+2],f[o+3],pos[0],pos[1],pos[2],pos[3],iv[0],v2[0],e1,e2);
  (void)eps;
  return ok?0:1;
}
