// SPDX-License-Identifier: MIT
// Pi 5 hw lane: texture-unit probe. Uploads one texture, draws it into an
// RGBA32F target and prints every pixel, so the same image can be compared
// between the driver's emulation (no probe env) and a raw TMU mode forced by
// the driver's V3D_PROBE_* hooks (V3D_HW_PROBE=1).
//   texprobe FMT W H HEX WRAP FILTER U0 U1 N
//     FMT    dxt1 dxt5 rgtc1 rgtc2 srgtc1 bc6u bc6s bc7 astc4 r32f rgba8 r16f rgba8ui
//            (rgba8ui: usampler2D, integer border colour 10 20 30 40)
//     HEX    texel or block bytes as hex (mip 0 only)
//     WRAP   repeat clamp_edge clamp_border mirror mirror_clamp_edge
//     FILTER nearest linear fetch
//     U0 U1  texture coordinate range drawn across the N x N target
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#define GL_COMPRESSED_RED_RGTC1 0x8DBB
#define GL_COMPRESSED_SIGNED_RED_RGTC1 0x8DBC
#define GL_COMPRESSED_RG_RGTC2 0x8DBD
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
#define GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT 0x8E8E
#define GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT 0x8E8F
#define GL_MIRROR_CLAMP_TO_EDGE 0x8743
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
int main(int argc,char**argv){
  if(argc<10){fprintf(stderr,"usage: texprobe FMT W H HEX WRAP FILTER U0 U1 N\n");return 1;}
  std::string fmt=argv[1],hex=argv[4],wrap=argv[5],filter=argv[6];
  int W=atoi(argv[2]),H=atoi(argv[3]),N=atoi(argv[9]);float u0=atof(argv[7]),u1=atof(argv[8]);
  std::vector<unsigned char> data;for(size_t i=0;i+1<hex.size();i+=2)data.push_back((unsigned char)strtoul(hex.substr(i,2).c_str(),nullptr,16));
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  // TP_GL=1: desktop GL 4.0 core (no ES filterability rules: R32F linear goes to the TMU as is).
  const bool desk=getenv("TP_GL")!=nullptr;
  CHECK(eglBindAPI(desk?EGL_OPENGL_API:EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,desk?4:3,EGL_CONTEXT_MINOR_VERSION,desk?0:2,
    desk?EGL_CONTEXT_OPENGL_PROFILE_MASK:EGL_NONE,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
  struct{const char*n;GLenum f;bool comp;GLenum ext,type;}F[]={
    {"dxt1",GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,true,0,0},{"dxt5",GL_COMPRESSED_RGBA_S3TC_DXT5_EXT,true,0,0},
    {"rgtc1",GL_COMPRESSED_RED_RGTC1,true,0,0},{"srgtc1",GL_COMPRESSED_SIGNED_RED_RGTC1,true,0,0},{"rgtc2",GL_COMPRESSED_RG_RGTC2,true,0,0},
    {"bc6u",GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT,true,0,0},{"bc6s",GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT,true,0,0},
    {"bc7",GL_COMPRESSED_RGBA_BPTC_UNORM,true,0,0},{"astc4",GL_COMPRESSED_RGBA_ASTC_4x4,true,0,0},
    {"r32f",GL_R32F,false,GL_RED,GL_FLOAT},{"r16f",GL_R16F,false,GL_RED,GL_HALF_FLOAT},{"rgba8",GL_RGBA8,false,GL_RGBA,GL_UNSIGNED_BYTE},{"rgba8ui",GL_RGBA8UI,false,GL_RGBA_INTEGER,GL_UNSIGNED_BYTE}};
  const bool integer=fmt=="rgba8ui";
  bool found=false;
  for(auto &f:F)if(fmt==f.n){found=true;
    if(f.comp)glCompressedTexImage2D(GL_TEXTURE_2D,0,f.f,W,H,0,(GLsizei)data.size(),data.data());
    else glTexImage2D(GL_TEXTURE_2D,0,f.f,W,H,0,f.ext,f.type,data.data());}
  CHECK(found);GLenum up=glGetError();
  GLenum wm=wrap=="repeat"?GL_REPEAT:wrap=="clamp_edge"?GL_CLAMP_TO_EDGE:wrap=="clamp_border"?GL_CLAMP_TO_BORDER:
            wrap=="mirror"?GL_MIRRORED_REPEAT:GL_MIRROR_CLAMP_TO_EDGE;
  GLenum fm=filter=="linear"?GL_LINEAR:GL_NEAREST;
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wm);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wm);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,fm);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,fm);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
  const float border[4]={0.25f,0.5f,0.75f,1.0f};const GLuint iborder[4]={10,20,30,40};
  if(integer)glTexParameterIuiv(GL_TEXTURE_2D,GL_TEXTURE_BORDER_COLOR,iborder);else glTexParameterfv(GL_TEXTURE_2D,GL_TEXTURE_BORDER_COLOR,border);
  std::string V=desk?"#version 400 core\n":"#version 320 es\nprecision highp float;\n";
  std::string vs=V+"out vec2 uv;uniform vec2 r;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);uv=mix(vec2(r.x),vec2(r.y),p);gl_Position=vec4(p*2.0-1.0,0,1);}\n";
  std::string fs=V+"in vec2 uv;uniform highp "+std::string(integer?"usampler2D":"sampler2D")+" s;out vec4 o;void main(){"+
    (filter=="fetch"?std::string("o=vec4(texelFetch(s,ivec2(gl_FragCoord.xy),0));"):std::string("o=vec4(texture(s,uv));"))+"}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);CHECK(ok);
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA32F,N,N);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glViewport(0,0,N,N);glUseProgram(p);
  glUniform2f(glGetUniformLocation(p,"r"),u0,u1);glUniform1i(glGetUniformLocation(p,"s"),0);
  glClearColor(-1,-1,-1,-1);glClear(GL_COLOR_BUFFER_BIT);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
  std::vector<float> px(N*N*4);glReadPixels(0,0,N,N,GL_RGBA,GL_FLOAT,px.data());
  printf("TEXPROBE fmt=%s upload_gl=%x end_gl=%x\n",fmt.c_str(),up,glGetError());
  for(int y=0;y<N;y++)for(int x=0;x<N;x++){float*q=&px[(y*N+x)*4];printf("%d %d %.6g %.6g %.6g %.6g\n",x,y,q[0],q[1],q[2],q[3]);}
  return 0;
}
