// SPDX-License-Identifier: MIT
// Pi 5 hw lane: do the V3D 7.1 TMU texture types YCBCR_LUMA (39) and YCBCR_420_CHROMA (40) sample
// multi-plane YCbCr in one lookup? Needs the driver probe hook (V3D_HW_PROBE=1 V3D_PROBE_YUV=<type>
// V3D_PROBE_YUV_W=<W>): R8/RG8 textures of width W/2 become the Cb and Cr plane pointers of the R8 luma
// texture of width W. The textures are ordinary GL textures, so the driver tiles them (UIF at this size).
//   yuvprobe planar|nv12 nearest|linear [W=256] [scale=1: output pixels per luma texel] [luma|chroma: texture sampled] [rand|x|y: data]
// Planar: Cb and Cr are separate R8 planes (W/2 x H/2). nv12: one RG8 plane (Cb,Cr interleaved).
// Prints the first texels and the worst error of each CPU model; the model with error 0 is the layout.
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[4096]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
static GLuint prog(const std::string &fs){const std::string vs="#version 320 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
 GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));glLinkProgram(p);
 GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);CHECK(ok);return p;}
static GLuint tex(GLenum ifmt,GLenum fmt,int w,int h,const void *d,bool lin){GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
 glTexStorage2D(GL_TEXTURE_2D,1,ifmt,w,h);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,fmt,GL_UNSIGNED_BYTE,d);
 GLenum f=lin?GL_LINEAR:GL_NEAREST;glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,f);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,f);
 glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);return t;}
int main(int argc,char**argv){
  const bool nv12=argc>1&&!strcmp(argv[1],"nv12"); const bool lin=argc>2&&!strcmp(argv[2],"linear");
  const int W=argc>3?atoi(argv[3]):256, H=W, S=argc>4?atoi(argv[4]):1, w=W/2, h=H/2;
  const bool onc=argc>5&&!strcmp(argv[5],"chroma");
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::vector<unsigned char> Y(W*H),Cb(w*h),Cr(w*h),CbCr(2*w*h);
  unsigned r=12345; auto rnd=[&]{r=r*1103515245u+12345u;return (unsigned char)(r>>16);};
  // [pattern]: rand, or x / y (each texel holds its own x or y, so the output names the texel each channel read).
  const char *pat=argc>6?argv[6]:"rand";
  for(int i=0;i<W*H;i++)Y[i]=!strcmp(pat,"x")?i%W:!strcmp(pat,"y")?i/W:rnd();
  for(int i=0;i<w*h;i++){Cb[i]=!strcmp(pat,"x")?i%w:!strcmp(pat,"y")?i/w:rnd();Cr[i]=!strcmp(pat,"x")?128+i%w:!strcmp(pat,"y")?128+i/w:rnd();
    CbCr[2*i]=Cb[i];CbCr[2*i+1]=Cr[i];}
  // Planes first, sampled once by their own draw, so the driver creates their views before the luma's.
  GLuint tcb=nv12?tex(GL_RG8,GL_RG,w,h,CbCr.data(),lin):tex(GL_R8,GL_RED,w,h,Cb.data(),lin);
  GLuint tcr=nv12?tcb:tex(GL_R8,GL_RED,w,h,Cr.data(),lin);
  GLuint ty=tex(GL_R8,GL_RED,W,H,Y.data(),lin);
  const int OW=W*S,OH=H*S; GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA32F,OW,OH);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);glViewport(0,0,OW,OH);
  const std::string H0="#version 320 es\nprecision highp float;\nout vec4 o;\n";
  GLuint pw=prog(H0+"uniform highp sampler2D a,b;void main(){o=texture(a,vec2(0.5))+texture(b,vec2(0.5));}\n");
  glUseProgram(pw);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,tcb);glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,tcr);
  glUniform1i(glGetUniformLocation(pw,"a"),1);glUniform1i(glGetUniformLocation(pw,"b"),2);glDrawArrays(GL_TRIANGLES,0,3);glFinish();
  GLuint pm=prog(H0+"uniform highp sampler2D y,cb,cr;uniform vec2 sz;void main(){vec2 uv=gl_FragCoord.xy/sz;"+std::string(onc?"o=texture(cb,uv)+0.0*(texture(y,uv)+texture(cr,uv));":"o=texture(y,uv)+0.0*(texture(cb,uv)+texture(cr,uv));")+"}\n");
  glUseProgram(pm);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,ty);
  glUniform1i(glGetUniformLocation(pm,"y"),0);glUniform1i(glGetUniformLocation(pm,"cb"),1);glUniform1i(glGetUniformLocation(pm,"cr"),2);
  glUniform2f(glGetUniformLocation(pm,"sz"),OW,OH);glDrawArrays(GL_TRIANGLES,0,3);
  std::vector<float> out(OW*OH*4);glReadPixels(0,0,OW,OH,GL_RGBA,GL_FLOAT,out.data());
  printf("YUVPROBE %s %s W=%d S=%d on=%s gl=%x\n",nv12?"nv12":"planar",lin?"linear":"nearest",W,S,onc?"chroma":"luma",glGetError());
  for(int i=0;i<6;i++){int x=i*S,y=0;float *o=&out[(y*OW+x)*4];
    printf("  px(%d,0) got %.6f %.6f %.6f %.6f   Y=%d Cb=%d Cr=%d\n",x,o[0],o[1],o[2],o[3],Y[i],Cb[i/2],Cr[i/2]);}
  for(int y=0;y<4;y++){printf("  grid y=%d:",y);for(int x=0;x<8;x++){float *o=&out[((y*S)*OW+x*S)*4];printf(" (%d,%d,%d,%d)",(int)lrintf(o[0]*255),(int)lrintf(o[1]*255),(int)lrintf(o[2]*255),(int)lrintf(o[3]*255));}printf("\n");}
  // CPU models: one sample position u,v in luma texels for output pixel (x,y).
  auto clampi=[](int v,int n){return v<0?0:v>=n?n-1:v;};
  auto samp=[&](const std::vector<unsigned char>&p,int pw_,int ph_,float u,float v,bool l)->float{
    if(!l){int i=clampi((int)floorf(u),pw_),j=clampi((int)floorf(v),ph_);return p[j*pw_+i]/255.0f;}
    float fu=u-0.5f,fv=v-0.5f;int i0=(int)floorf(fu),j0=(int)floorf(fv);float au=fu-i0,av=fv-j0;
    auto g=[&](int i,int j){return p[clampi(j,ph_)*pw_+clampi(i,pw_)]/255.0f;};
    return (1-au)*(1-av)*g(i0,j0)+au*(1-av)*g(i0+1,j0)+(1-au)*av*g(i0,j0+1)+au*av*g(i0+1,j0+1);};
  struct M{const char*name;std::function<float(float,float)> f;};
  // chroma siting: c0 = chroma texel centres at luma (2i+1,2j+1) (centred), c1 = co-sited at (2i+0.5).
  std::vector<M> models={
    {"Y",[&](float u,float v){return samp(Y,W,H,u,v,lin);}},
    {"Cb_centred",[&](float u,float v){return samp(Cb,w,h,u/2,v/2,lin);}},
    {"Cr_centred",[&](float u,float v){return samp(Cr,w,h,u/2,v/2,lin);}},
    {"Cb_cosited_x",[&](float u,float v){return samp(Cb,w,h,(u+0.5f)/2,v/2,lin);}},
    {"Cr_cosited_x",[&](float u,float v){return samp(Cr,w,h,(u+0.5f)/2,v/2,lin);}},
    {"Cb_cosited_xy",[&](float u,float v){return samp(Cb,w,h,(u+0.5f)/2,(v+0.5f)/2,lin);}},
    {"Cr_cosited_xy",[&](float u,float v){return samp(Cr,w,h,(u+0.5f)/2,(v+0.5f)/2,lin);}},
    {"zero",[&](float,float){return 0.0f;}},{"one",[&](float,float){return 1.0f;}}};
  for(int ch=0;ch<4;ch++){printf("  channel %c:","RGBA"[ch]);
    for(auto &m:models){float worst=0;for(int y=0;y<OH;y++)for(int x=0;x<OW;x++){float u=(x+0.5f)/S,v=(y+0.5f)/S;
        float e=fabsf(out[(y*OW+x)*4+ch]-m.f(u,v));if(e>worst)worst=e;}
      if(worst<0.02f)printf(" %s=%.2g",m.name,worst);}
    printf("\n");}
  return 0;
}
