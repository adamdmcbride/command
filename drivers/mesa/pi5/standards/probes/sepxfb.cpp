// SPDX-License-Identifier: MIT
// ES 3.2 probe for KHR-GLES32.core.tessellation_shader.xfb_captures_data_from_correct_stage
// (kit-f9 Pi run: zeros captured). Separable programs in a pipeline object, as the CTS builds them:
// VS, TCS, TES(isolines, point_mode) and GS(points) each in their own program; any of VS/TES/GS may
// declare "BLOCK_INOUT.value" for transform feedback. GL only captures from the last vertex stage,
// so the expected values come from the GS if bound, else the TES.
// Also runs the same stages linked into one program object (mode "linked").
// Prints one line per configuration and "RESULT sepxfb fail=N".
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static const char *V="#version 320 es\n";
static std::string vs(){return std::string(V)+"precision highp float;\nout BLOCK_INOUT { vec4 value; } user_out;\n"
  "void main(){gl_Position=vec4(1.0,0.0,0.0,1.0);user_out.value=vec4(4.0,5.0,6.0,7.0);}\n";}
static std::string tcs(){return std::string(V)+"layout(vertices=4) out;\nprecision highp float;\n"
  "in BLOCK_INOUT { vec4 value; } user_in[];\nout BLOCK_INOUT { vec4 value; } user_out[];\n"
  "void main(){gl_out[gl_InvocationID].gl_Position=vec4(0.0,0.0,0.0,1.0);user_out[gl_InvocationID].value=vec4(2.0,3.0,4.0,5.0);\n"
  " gl_TessLevelOuter[0]=1.0;gl_TessLevelOuter[1]=1.0;}\n";}
static std::string tes(){return std::string(V)+"layout(isolines,point_mode) in;\nprecision highp float;\n"
  "in BLOCK_INOUT { vec4 value; } user_in[];\nout BLOCK_INOUT { vec4 value; } user_out;\n"
  "void main(){gl_Position=gl_in[0].gl_Position;user_out.value=vec4(3.0,4.0,5.0,6.0);}\n";}
static std::string gs(){return std::string(V)+"layout(points) in;\nlayout(points,max_vertices=1) out;\nprecision highp float;\n"
  "in BLOCK_INOUT { vec4 value; } user_in[];\nout BLOCK_INOUT { vec4 value; } user_out;\n"
  "void main(){user_out.value=vec4(1.0,2.0,3.0,4.0);gl_Position=vec4(0.0,0.0,0.0,1.0);EmitVertex();}\n";}
static std::string fs(){return std::string(V)+"precision highp float;\nin BLOCK_INOUT { vec4 value; } user_in;\nvoid main(){}\n";}
static const char *vary="BLOCK_INOUT.value";
static GLuint shader(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
  GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
static GLuint separable(GLenum t,const std::string &src,bool xfb){
  GLuint p=glCreateProgram();glProgramParameteri(p,GL_PROGRAM_SEPARABLE,GL_TRUE);
  if(xfb)glTransformFeedbackVaryings(p,1,&vary,GL_SEPARATE_ATTRIBS);
  GLuint s=shader(t,src);glAttachShader(p,s);glLinkProgram(p);glDeleteShader(s);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);exit(4);}
  return p;}
// mode 0: pipeline; 1: linked program. use_gs: bind the GS. vx/tx/gx: that program declares the varying.
static int run(int mode,bool use_gs,bool vx,bool tx,bool gx,bool notess=false){
  GLuint keep[5]{};GLuint pipe=0,prog=0;
  if(mode==0){
    glGenProgramPipelines(1,&pipe);glUseProgram(0);glBindProgramPipeline(pipe);
    keep[0]=separable(GL_VERTEX_SHADER,vs(),vx);
    if(!notess){keep[1]=separable(GL_TESS_CONTROL_SHADER,tcs(),false);keep[2]=separable(GL_TESS_EVALUATION_SHADER,tes(),tx);}keep[3]=use_gs?separable(GL_GEOMETRY_SHADER,gs(),gx):0;
    keep[4]=separable(GL_FRAGMENT_SHADER,fs(),false);
    glUseProgramStages(pipe,GL_VERTEX_SHADER_BIT,keep[0]);glUseProgramStages(pipe,GL_TESS_CONTROL_SHADER_BIT,keep[1]);
    glUseProgramStages(pipe,GL_TESS_EVALUATION_SHADER_BIT,keep[2]);glUseProgramStages(pipe,GL_GEOMETRY_SHADER_BIT,keep[3]);
    glUseProgramStages(pipe,GL_FRAGMENT_SHADER_BIT,keep[4]);
    glValidateProgramPipeline(pipe);GLint v=0;glGetProgramPipelineiv(pipe,GL_VALIDATE_STATUS,&v);CHECK(v);
  }else{
    glBindProgramPipeline(0);prog=glCreateProgram();
    glAttachShader(prog,shader(GL_VERTEX_SHADER,vs()));if(!notess)glAttachShader(prog,shader(GL_TESS_CONTROL_SHADER,tcs()));
    if(!notess)glAttachShader(prog,shader(GL_TESS_EVALUATION_SHADER,tes()));if(use_gs)glAttachShader(prog,shader(GL_GEOMETRY_SHADER,gs()));
    glAttachShader(prog,shader(GL_FRAGMENT_SHADER,fs()));glTransformFeedbackVaryings(prog,1,&vary,GL_SEPARATE_ATTRIBS);
    glLinkProgram(prog);GLint ok=0;glGetProgramiv(prog,GL_LINK_STATUS,&ok);CHECK(ok);glUseProgram(prog);
  }
  GLuint b;glGenBuffers(1,&b);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,b);float fill[16];for(float &f:fill)f=-7;
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof fill,fill,GL_DYNAMIC_READ);glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,b);
  glPatchParameteri(GL_PATCH_VERTICES,1);GLuint q;glGenQueries(1,&q);
  while(glGetError()){} // the previous negative case leaves INVALID_OPERATION from End
  glEnable(GL_RASTERIZER_DISCARD);glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);glBeginTransformFeedback(GL_POINTS);
  GLenum e0=glGetError();glDrawArrays(notess?GL_POINTS:GL_PATCHES,0,notess?2:1);GLenum e1=glGetError();glEndTransformFeedback();glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
  glDisable(GL_RASTERIZER_DISCARD);GLuint written=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&written);
  const float *r=(const float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,32,GL_MAP_READ_BIT);CHECK(r);
  const float want0=use_gs?1.f:3.f;int bad=0;
  const bool last_xfb=mode==1||(use_gs?gx:tx); // without it Begin or the draw must fail
  if(!last_xfb)bad=(e0==GL_INVALID_OPERATION||e1==GL_INVALID_OPERATION)?0:1;
  else{if(e0||e1)bad++;for(int n=0;n<2;n++)for(int c=0;c<4;c++)if(r[4*n+c]!=want0+c)bad++;}
  printf("sepxfb mode=%s%s gs=%d vs_xfb=%d tes_xfb=%d gs_xfb=%d err=%x/%x written=%u got=(%g %g %g %g)(%g %g %g %g) %s\n",
         mode?"linked":"pipeline",notess?"-notess":"",use_gs,vx,tx,gx,e0,e1,written,r[0],r[1],r[2],r[3],r[4],r[5],r[6],r[7],bad?"FAIL":"ok");
  glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);glDeleteBuffers(1,&b);glDeleteQueries(1,&q);
  for(GLuint p:keep)if(p)glDeleteProgram(p);if(pipe)glDeleteProgramPipelines(1,&pipe);if(prog){glUseProgram(0);glDeleteProgram(prog);}
  return bad?1:0;}
int main(){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  int fail=0;
  fail+=run(1,true,false,false,false);fail+=run(1,false,false,false,false);
  for(int g=1;g>=0;g--)for(int m=0;m<(g?8:4);m++)fail+=run(0,g,m&1,m&2,m&4);
  // No tessellation: VS -> GS, with and without capture declared in the VS program.
  fail+=run(1,true,false,false,false,true);fail+=run(0,true,false,false,true,true);fail+=run(0,true,true,false,true,true);
  // CTS shape: every program declares the varying.
  fail+=run(0,true,true,true,true);fail+=run(0,false,true,true,false);
  printf("RESULT sepxfb fail=%d\n",fail);return fail?1:0;}
