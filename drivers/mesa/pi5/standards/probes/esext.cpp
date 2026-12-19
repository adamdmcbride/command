// SPDX-License-Identifier: MIT
// ES 3.2 probe of small extensions added in esext2.patch:
//   GL_EXT_texture_sRGB_R8 / _RG8   (SR8_EXT / SRG8_EXT sampled through the TMU's sRGB decode)
//   GL_EXT_texture_compression_bptc (state-tracker CPU decode; one BC7 mode-6 white block)
//   GL_EXT_shader_samples_identical (compiles and runs; false is always allowed)
// Renders each into an RGBA8 FBO and reads back. Prints "RESULT esext fail=N".
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef GL_SR8_EXT
#define GL_SR8_EXT 0x8FBD
#endif
#ifndef GL_SRG8_EXT
#define GL_SRG8_EXT 0x8FBE
#endif
#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM_EXT
#define GL_COMPRESSED_RGBA_BPTC_UNORM_EXT 0x8E8C
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static int fails=0;
static GLuint prog(const char*fs){
  const char*vs="#version 320 es\nout vec2 uv;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);uv=p;gl_Position=vec4(p*2.0-1.0,0,1);}\n";
  GLuint p=glCreateProgram();
  for(int i=0;i<2;i++){GLuint s=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);const char*src=i?fs:vs;glShaderSource(s,1,&src,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);printf("COMPILE %s\n",m);return 0;}glAttachShader(p,s);}
  glLinkProgram(p);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);printf("LINK %s\n",m);return 0;}
  return p;}
static void draw_read(GLuint p,unsigned char*px){glUseProgram(p);glDrawArrays(GL_TRIANGLE_STRIP,0,4);glReadPixels(1,1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);}
static void expect(const char*name,const unsigned char*px,const int*want){
  bool bad=false;for(int i=0;i<4;i++)if(want[i]>=0&&std::abs(px[i]-want[i])>2)bad=true;
  printf("ESEXT %s got=(%d %d %d %d) want=(%d %d %d %d) %s\n",name,px[0],px[1],px[2],px[3],want[0],want[1],want[2],want[3],bad?"FAIL":"ok");
  if(bad)fails++;}
static bool has(const char*e){const char*x=(const char*)glGetString(GL_EXTENSIONS);bool h=x&&strstr(x,e);printf("%s %s\n",e,h?"yes":"no");if(!h)fails++;return h;}
int main(){
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  GLuint rt,fb,vao;glGenTextures(1,&rt);glBindTexture(GL_TEXTURE_2D,rt);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,4,4);
  glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,rt,0);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);glViewport(0,0,4,4);
  glGenVertexArrays(1,&vao);glBindVertexArray(vao);glActiveTexture(GL_TEXTURE0);
  GLuint sample=prog("#version 320 es\nprecision highp float;uniform highp sampler2D t;in vec2 uv;out vec4 o;void main(){o=texture(t,uv);}\n");
  // sRGB 128/255 decodes to 0.2158 -> 55.
  const int srgb=55;
  if(has("GL_EXT_texture_sRGB_R8")){
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexStorage2D(GL_TEXTURE_2D,1,GL_SR8_EXT,4,4);
    unsigned char v[16];memset(v,128,16);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,4,4,GL_RED,GL_UNSIGNED_BYTE,v);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);unsigned char px[4];draw_read(sample,px);
    const int w[4]={srgb,0,0,255};expect("SR8",px,w);
    printf("ESEXT SR8 gl=%x\n",glGetError());}
  if(has("GL_EXT_texture_sRGB_RG8")){
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexStorage2D(GL_TEXTURE_2D,1,GL_SRG8_EXT,4,4);
    unsigned char v[32];for(int i=0;i<16;i++){v[2*i]=128;v[2*i+1]=255;}glTexSubImage2D(GL_TEXTURE_2D,0,0,0,4,4,GL_RG,GL_UNSIGNED_BYTE,v);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);unsigned char px[4];draw_read(sample,px);
    const int w[4]={srgb,255,0,255};expect("SRG8",px,w);}
  if(has("GL_EXT_texture_compression_bptc")){
    // BC7 mode 6: every endpoint bit and p-bit set, indices 15 -> opaque white.
    unsigned char blk[16];memset(blk,0xff,16);blk[0]=0xc0;
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glCompressedTexImage2D(GL_TEXTURE_2D,0,GL_COMPRESSED_RGBA_BPTC_UNORM_EXT,4,4,0,16,blk);
    GLenum e=glGetError();glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    unsigned char px[4];draw_read(sample,px);const int w[4]={255,255,255,255};expect("BPTC",px,w);
    if(e){printf("ESEXT BPTC upload gl=%x FAIL\n",e);fails++;}}
  if(has("GL_EXT_shader_samples_identical")){
    GLuint p=prog("#version 320 es\n#extension GL_EXT_shader_samples_identical : require\nprecision highp float;uniform highp sampler2DMS t;out vec4 o;\n"
                  "void main(){bool s=textureSamplesIdenticalEXT(t,ivec2(0));o=vec4(texelFetch(t,ivec2(0),0).rgb,1.0);}\n");
    if(!p)fails++;else{
      GLuint ms;glGenTextures(1,&ms);glBindTexture(GL_TEXTURE_2D_MULTISAMPLE,ms);glTexStorage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE,4,GL_RGBA8,4,4,GL_TRUE);
      GLuint mfb;glGenFramebuffers(1,&mfb);glBindFramebuffer(GL_FRAMEBUFFER,mfb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D_MULTISAMPLE,ms,0);
      const float cl[4]={0.f,1.f,0.f,1.f};glClearBufferfv(GL_COLOR,0,cl);glBindFramebuffer(GL_FRAMEBUFFER,fb);
      unsigned char px[4];draw_read(p,px);const int w[4]={0,255,0,255};expect("samples_identical",px,w);}}
  printf("RESULT esext fail=%d gl=%x\n",fails,glGetError());return fails?1:0;}
