// SPDX-License-Identifier: MIT
// ES 3.2 probe for the tessellation hardware failures that the no-device shim cannot show
// (kit-f2 Pi run: zeros for later patches in TCTE data_pass_through and tc_barriers, 65535 for
// gl_InvocationID / gl_PrimitiveID in gl_InvocationID_PatchVerticesIn_PrimitiveID).
// Draws P patches (x instances, optionally indexed, optionally split over several draw calls)
// through VS -> TCS -> TES(isolines, point_mode, 2 points per patch) with XFB and checks every
// captured point: TCS-seen gl_InvocationID / gl_PrimitiveID / gl_PatchVerticesIn, TES-seen
// gl_PrimitiveID, the VS vertex id and instance id that reached the TCS, and a value written
// by another TCS invocation after barrier().
//   tessmulti [in=1..4] [out=1..4] [patches] [instances] [indexed 0|1] [draws]
// Bisect knobs (environment): TM_NOBAR=1 computes the peer value without patch out + barrier();
// TM_NV=n captures only the first n varyings; TM_DRAW=1 keeps rasterization on;
// TM_PLAIN=1 uses glDrawArrays/glDrawElements when instances is 1;
// TM_NOXFB=1 counts PRIMITIVES_GENERATED without an active transform feedback;
// TM_MIN=1 constant TES outputs and no user varyings before the TES; TM_MIN=2 like tesscount (vec3 output,
// use with TM_NOXFB: the data check is then meaningless, only generated counts).
// Without arguments runs a sweep. Prints one line per configuration and "RESULT tessmulti fail=N".
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <algorithm>
#include <cstdint>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
static const int NV7=7; // ints per captured point (all varyings)
static int NV=NV7;
static int run(int in,int out,int patches,int instances,bool indexed,int draws){
  const std::string V="#version 320 es\n", O=std::to_string(out);
  std::string vs=V+"flat out int vid; flat out int iid;\nvoid main(){vid=gl_VertexID;iid=gl_InstanceID;gl_Position=vec4(float(gl_VertexID),0,0,1);}\n";
  std::string tcs=V+"layout(vertices="+O+") out;\nflat in int vid[]; flat in int iid[];\n"
    "out TC{flat int inv; flat int prim; flat int pvi; flat int vid; flat int iid; flat int peer;}tc[];\n"
    "patch out int first;\n"
    "void main(){int src=min(gl_InvocationID,gl_PatchVerticesIn-1);\n"
    " tc[gl_InvocationID].inv=gl_InvocationID; tc[gl_InvocationID].prim=gl_PrimitiveID; tc[gl_InvocationID].pvi=gl_PatchVerticesIn;\n"
    " tc[gl_InvocationID].vid=vid[src]; tc[gl_InvocationID].iid=iid[src];\n"
    +std::string(getenv("TM_NOBAR")?" tc[gl_InvocationID].peer=vid[0]+1000;\n":
    " if(gl_InvocationID==0) first=vid[0]+1000;\n barrier();\n tc[gl_InvocationID].peer=first;\n")+
    " gl_out[gl_InvocationID].gl_Position=gl_in[src].gl_Position;\n"
    " gl_TessLevelOuter[0]=1.0; gl_TessLevelOuter[1]=1.0;}\n";
  std::string tes=V+"layout(isolines,point_mode) in;\n"
    "in TC{flat int inv; flat int prim; flat int pvi; flat int vid; flat int iid; flat int peer;}tc[];\n"
    "flat out int r_inv; flat out int r_prim; flat out int r_pvi; flat out int r_vid; flat out int r_iid; flat out int r_peer; flat out int r_teprim;\n"
    "void main(){int k=gl_PatchVerticesIn-1; r_inv=tc[k].inv; r_prim=tc[k].prim; r_pvi=tc[k].pvi; r_vid=tc[k].vid; r_iid=tc[k].iid;\n"
    " r_peer=tc[k].peer; r_teprim=gl_PrimitiveID; gl_Position=gl_in[0].gl_Position;}\n";
  if(getenv("TM_MIN")){ // bisect: the smallest pipeline with the same draw (no user varyings into the TCS/TES)
    vs=V+"void main(){gl_Position=vec4(0,0,0,1);}\n";
    tcs=V+"layout(vertices="+O+") out;\nvoid main(){gl_out[gl_InvocationID].gl_Position=gl_in[0].gl_Position;\n"
      " gl_TessLevelOuter[0]=1.0; gl_TessLevelOuter[1]=1.0;}\n";
    tes=V+"layout(isolines,point_mode) in;\n"
      "flat out int r_inv; flat out int r_prim; flat out int r_pvi; flat out int r_vid; flat out int r_iid; flat out int r_peer; flat out int r_teprim;\n"
      "void main(){r_inv=1;r_prim=2;r_pvi=3;r_vid=4;r_iid=5;r_peer=6;r_teprim=gl_PrimitiveID;gl_Position=gl_in[0].gl_Position;}\n";
    if(atoi(getenv("TM_MIN"))>=2)tes=V+"layout(isolines,point_mode) in;\nout vec3 r_uvw;\n"
      "void main(){r_uvw=gl_TessCoord;gl_Position=gl_in[0].gl_Position;}\n";
  }
  std::string fs=V+"precision highp float;out vec4 o;void main(){o=vec4(1);}\n";
  GLuint p=glCreateProgram();
  for(auto [t,s]:{std::pair{GL_VERTEX_SHADER,vs},{GL_TESS_CONTROL_SHADER,tcs},{GL_TESS_EVALUATION_SHADER,tes},{GL_FRAGMENT_SHADER,fs}})glAttachShader(p,sh(t,s));
  NV=getenv("TM_NV")?std::max(1,std::min(NV7,atoi(getenv("TM_NV")))):NV7;
  const char*vary[NV7]={"r_inv","r_prim","r_pvi","r_vid","r_iid","r_peer","r_teprim"};
  if(!getenv("TM_NOXFB"))glTransformFeedbackVaryings(p,NV,vary,GL_INTERLEAVED_ATTRIBS);
  glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);exit(4);}
  glUseProgram(p);glPatchParameteri(GL_PATCH_VERTICES,in);
  const int points=patches*instances*2;
  GLuint xfb,ib=0,q;glGenBuffers(1,&xfb);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,xfb);
  std::vector<int> fill(points*NV+64,-7);
  glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,fill.size()*4,fill.data(),GL_DYNAMIC_READ);glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,xfb);
  // Indexed draws use reversed indices so a wrong index fetch shows up as a wrong vertex id.
  const int verts=patches*in; std::vector<GLushort> idx(verts);
  for(int i=0;i<verts;i++)idx[i]=GLushort(verts-1-i);
  if(indexed){glGenBuffers(1,&ib);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ib);glBufferData(GL_ELEMENT_ARRAY_BUFFER,verts*2,idx.data(),GL_STATIC_DRAW);}
  glGenQueries(1,&q);const bool discard=!getenv("TM_DRAW");if(discard)glEnable(GL_RASTERIZER_DISCARD);
  const bool xfbon=!getenv("TM_NOXFB");
  glBeginQuery(GL_PRIMITIVES_GENERATED,q);if(xfbon)glBeginTransformFeedback(GL_POINTS);
  // Split the patches over `draws` calls; gl_PrimitiveID restarts at 0 in each call.
  std::vector<int> firstp(draws+1);
  for(int d=0;d<=draws;d++)firstp[d]=patches*d/draws;
  for(int d=0;d<draws;d++){
    int n=firstp[d+1]-firstp[d]; if(!n)continue;
    const bool plain=instances==1&&getenv("TM_PLAIN");
    if(indexed&&plain)glDrawElements(GL_PATCHES,n*in,GL_UNSIGNED_SHORT,(void*)(uintptr_t)(firstp[d]*in*2));
    else if(indexed)glDrawElementsInstanced(GL_PATCHES,n*in,GL_UNSIGNED_SHORT,(void*)(uintptr_t)(firstp[d]*in*2),instances);
    else if(plain)glDrawArrays(GL_PATCHES,firstp[d]*in,n*in);
    else glDrawArraysInstanced(GL_PATCHES,firstp[d]*in,n*in,instances);
  }
  if(xfbon)glEndTransformFeedback();glEndQuery(GL_PRIMITIVES_GENERATED);glDisable(GL_RASTERIZER_DISCARD);
  GLuint gen=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&gen);
  GLenum e=glGetError();
  const int*r=(const int*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,points*NV*4,GL_MAP_READ_BIT);
  int bad=0; char first[256]="";
  if(!r){bad=1;snprintf(first,sizeof first,"map gl=%x",glGetError());}
  else{
    // Expected order: for each draw call, for each instance, for each patch of the call, two points.
    int at=0;
    for(int d=0;d<draws;d++)for(int i=0;i<instances;i++)for(int pp=firstp[d];pp<firstp[d+1];pp++)for(int k=0;k<2;k++,at++){
      const int*v=r+at*NV; int src=std::min(out-1,in-1);
      int vtx=pp*in+src; int vid=indexed?idx[vtx]:vtx; int v0=indexed?idx[pp*in]:pp*in;
      int want[NV7]={out-1,pp-firstp[d],in,vid,i,v0+1000,pp-firstp[d]};
      for(int c=0;c<NV;c++)if(v[c]!=want[c]){
        if(!bad)snprintf(first,sizeof first,"point %d (draw %d inst %d patch %d) %s=%d want %d",at,d,i,pp,vary[c],v[c],want[c]);
        bad++;}
    }
    glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
  }
  if(gen!=GLuint(points)){if(!bad)snprintf(first,sizeof first,"generated=%u want %d",gen,points);bad++;}
  if(e){if(!bad)snprintf(first,sizeof first,"gl=%x",e);bad++;}
  printf("TESSMULTI in=%d out=%d patches=%d inst=%d indexed=%d draws=%d generated=%u gl=%x bad=%d %s\n",in,out,patches,instances,indexed,draws,gen,e,bad,first);
  glDeleteBuffers(1,&xfb);if(ib)glDeleteBuffers(1,&ib);glDeleteQueries(1,&q);glDeleteProgram(p);
  return bad?1:0;}
int main(int argc,char**argv){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  // A surfaceless context has no default framebuffer: without a complete FBO every draw is
  // GL_INVALID_FRAMEBUFFER_OPERATION and nothing runs (the first Pi run of this probe did exactly that).
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  int fails=0;
  if(argc>1){
    fails+=run(atoi(argv[1]),argc>2?atoi(argv[2]):1,argc>3?atoi(argv[3]):1,argc>4?atoi(argv[4]):1,argc>5&&atoi(argv[5]),argc>6?atoi(argv[6]):1);
  }else{
    for(int in:{1,2,3,4})for(int out:{1,2,4})for(int patches:{1,2,5,17})
      fails+=run(in,out,patches,1,false,1);
    for(int inst:{2,3})for(int indexed:{0,1})for(int draws:{1,3})
      fails+=run(4,2,5,inst,indexed,draws);
    for(int indexed:{0,1})fails+=run(1,4,9,1,indexed,2);
  }
  printf("RESULT tessmulti fail=%d\n",fails);return fails?1:0;}
