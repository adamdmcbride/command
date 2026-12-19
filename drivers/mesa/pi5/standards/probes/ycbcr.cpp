// SPDX-License-Identifier: MIT
// Pi 5 probe (with the debug-only ycbcrprobe.patch): what V3D 7.1's TMU returns for
// Texture Data Format YCBCR_LUMA (39) and YCBCR_420_CHROMA (40) with the Cb/Cr base pointers set.
// One linear R8 buffer, W x 3H rows: Y plane rows 0..H-1, a second plane at H rows, a third at 2H rows.
//   Y(x,y)  = 16 + x + 2y        second plane P1(x,y) = 200 - x      third plane P2(x,y) = 60 + y
// The probe samples it with texelFetch and texture() (nearest and linear) into an RGBA32F target and
// prints raw values (x255) at chosen texels, then scores simple hypotheses per channel.
// Run with V3D_YCBCR_PROBE=39|40 V3D_YCBCR_CB=<H*stride> V3D_YCBCR_CR=<2H*stride> [V3D_YCBCR_OFFS=00|11]
// (the probe prints the offsets to use); without V3D_YCBCR_PROBE it is the plain R8 baseline.
//   ycbcr [w=64] [h=32]
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <xf86drm.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const char*src){GLuint s=glCreateShader(t);glShaderSource(s,1,&src,nullptr);glCompileShader(s);
  GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
static int W,H;
static int Y(int x,int y){return 16+x+2*y;} static int P1(int x,int y){(void)y;return 200-x;} static int P2(int x,int y){(void)x;return 60+y;}
int main(int argc,char**argv){
  W=argc>1?atoi(argv[1]):64; H=argc>2?atoi(argv[2]):32;
  // Linear buffer: a KMS dumb buffer (no GBM backend needed), exported as a dma-buf for v3d to import.
  int fd=-1; drm_mode_create_dumb cd{};
  for(int i=0;i<8&&fd<0;i++){std::string n="/dev/dri/card"+std::to_string(i);int f=open(n.c_str(),O_RDWR|O_CLOEXEC);if(f<0)continue;
    cd={};cd.width=W;cd.height=3*H;cd.bpp=8;
    if(drmIoctl(f,DRM_IOCTL_MODE_CREATE_DUMB,&cd)==0){fd=f;drmVersionPtr v=drmGetVersion(f);printf("dumb buffer on %s (%s)\n",n.c_str(),v?v->name:"?");}else close(f);}
  CHECK(fd>=0);
  const uint32_t bstride=cd.pitch;
  drm_mode_map_dumb md{};md.handle=cd.handle;CHECK(drmIoctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&md)==0);
  uint8_t*m=(uint8_t*)mmap(nullptr,cd.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,md.offset);CHECK(m!=MAP_FAILED);
  for(int y=0;y<H;y++)for(int x=0;x<W;x++){m[y*bstride+x]=Y(x,y);m[(H+y)*bstride+x]=P1(x,y);m[(2*H+y)*bstride+x]=P2(x,y);}
  munmap(m,cd.size);
  int dfd=-1;CHECK(drmPrimeHandleToFD(fd,cd.handle,DRM_CLOEXEC|DRM_RDWR,&dfd)==0);
  printf("buffer %dx%d stride=%u  use V3D_YCBCR_CB=%u V3D_YCBCR_CR=%u\n",W,3*H,bstride,H*bstride,2*H*bstride);
  if((H*bstride)%64){printf("plane offset not 64-byte aligned\n");return 5;}
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  const EGLAttrib ia[]={EGL_WIDTH,W,EGL_HEIGHT,3*H,EGL_LINUX_DRM_FOURCC_EXT,DRM_FORMAT_R8,EGL_DMA_BUF_PLANE0_FD_EXT,dfd,
    EGL_DMA_BUF_PLANE0_OFFSET_EXT,0,EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLAttrib)bstride,EGL_NONE};
  EGLImage img=eglCreateImage(d,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,nullptr,ia);CHECK(img!=EGL_NO_IMAGE);
  auto target=(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");CHECK(target);
  GLuint tex;glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);target(GL_TEXTURE_2D,img);CHECK(glGetError()==0);
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA32F,W,H);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  const char*vs="#version 320 es\nvoid main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.0-1.0,0,1);}\n";
  // mode 0: texelFetch at (x,y) of the Y plane; 1: texture() at the texel centre (y in the Y plane's row range).
  const char*fs="#version 320 es\nprecision highp float;uniform highp sampler2D t;uniform int mode;uniform vec2 sz;out vec4 o;\n"
    "void main(){ivec2 p=ivec2(gl_FragCoord.xy);o=mode==0?texelFetch(t,p,0):texture(t,(vec2(p)+0.5)/sz);}\n";
  GLuint pr=glCreateProgram();glAttachShader(pr,sh(GL_VERTEX_SHADER,vs));glAttachShader(pr,sh(GL_FRAGMENT_SHADER,fs));glLinkProgram(pr);glUseProgram(pr);
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glViewport(0,0,W,H);
  glUniform2f(glGetUniformLocation(pr,"sz"),float(W),float(3*H));
  std::vector<float> px(W*H*4);
  const int pts[][2]={{0,0},{1,0},{2,0},{3,0},{1,1},{2,2},{10,5},{11,5},{W-1,H-1}};
  for(int mode=0;mode<3;mode++){
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mode==2?GL_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mode==2?GL_LINEAR:GL_NEAREST);
    glUniform1i(glGetUniformLocation(pr,"mode"),mode==0?0:1);
    glClearColor(-1,-1,-1,-1);glClear(GL_COLOR_BUFFER_BIT);glDrawArrays(GL_TRIANGLES,0,3);
    glReadPixels(0,0,W,H,GL_RGBA,GL_FLOAT,px.data());
    const char*mn[]={"texelFetch","texture-nearest","texture-linear"};
    for(auto&q:pts){int x=q[0],y=q[1];const float*v=&px[(y*W+x)*4];
      printf("%s (%d,%d) out*255=(%.1f %.1f %.1f %.1f)  Y=%d P1=%d P2=%d P1h=%d P2h=%d\n",mn[mode],x,y,v[0]*255,v[1]*255,v[2]*255,v[3]*255,
             Y(x,y),P1(x,y),P2(x,y),P1(x/2,y/2),P2(x/2,y/2));}
    // Per channel: which source (Y, plane1, plane2, at full or half resolution, or interleaved pairs) matches everywhere?
    struct Hyp{const char*n;int(*f)(int,int);};
    static const Hyp hs[]={{"Y",[](int x,int y){return Y(x,y);}},{"P1",[](int x,int y){return P1(x,y);}},{"P2",[](int x,int y){return P2(x,y);}},
      {"P1half",[](int x,int y){return P1(x/2,y/2);}},{"P2half",[](int x,int y){return P2(x/2,y/2);}},
      {"P1even",[](int x,int y){return P1((x/2)*2,y/2);}},{"P1odd",[](int x,int y){return P1((x/2)*2+1,y/2);}},
      {"zero",[](int,int){return 0;}},{"one",[](int,int){return 255;}}};
    for(int ch=0;ch<4;ch++){std::string m;for(auto&h:hs){int bad=0;for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        if(fabsf(px[(y*W+x)*4+ch]*255-h.f(x,y))>0.6f)bad++; if(!bad)m+=std::string(m.empty()?"":",")+h.n;}
      printf("%s channel %c matches: %s\n",mn[mode],"RGBA"[ch],m.empty()?"none":m.c_str());}
  }
  printf("RESULT ycbcr type=%s gl=%x\n",getenv("V3D_YCBCR_PROBE")?getenv("V3D_YCBCR_PROBE"):"R8",glGetError());
  return 0;}
