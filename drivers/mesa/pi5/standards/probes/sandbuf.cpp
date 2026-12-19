// SPDX-License-Identifier: MIT
// Pi 5 timing probe: can the GPU draw a 4K frame straight from SAND128 decoder planes (no TFU detile)?
// V3D samples raster memory only as 1D/buffer textures, so the planes are read as texel buffers with
// SAND column addressing, bilinear filtering in the shader, and BT.709 limited-range YCbCr -> RGB.
//   sandbuf [bits 8|10] [frames 60] [width 3840] [height 2160]
// Draws `frames` full frames into a WxH RGBA8 target and prints fps; also times a plain tiled RGBA8
// texture blit of the same size (the draw cost the detile path has as well) and checks a few pixels
// of the SAND path against a CPU reference.
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string&s){GLuint o=glCreateShader(t);const char*p=s.c_str();glShaderSource(o,1,&p,nullptr);glCompileShader(o);
  GLint ok=0;glGetShaderiv(o,GL_COMPILE_STATUS,&ok);if(!ok){char m[4096]{};glGetShaderInfoLog(o,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return o;}
static GLuint prog(const std::string&vs,const std::string&fs){GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  glLinkProgram(p);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[4096]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);exit(4);}return p;}
static double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
int main(int argc,char**argv){
  const int bits=argc>1?atoi(argv[1]):10, frames=argc>2?atoi(argv[2]):60, W=argc>3?atoi(argv[3]):3840, H=argc>4?atoi(argv[4]):2160;
  const int colh=((H+15)/16)*16+16;           // luma column height in rows (decoder pads; 2176 for 2160)
  const int per=bits==8?128:96;               // samples per 128-byte column row
  const int cols=(W+per-1)/per;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  GLint maxtb=0;glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE,&maxtb);
  // Synthetic planes in SAND layout: luma Y(x,y), chroma (Cb,Cr)(cx,cy) at half resolution.
  auto Yv=[&](int x,int y){return (bits==8?16:64)+((x*7+y*3)%(bits==8?200:800));};
  auto Cb=[&](int x,int y){return (bits==8?40:160)+((x*5+y)%(bits==8?150:600));};
  auto Cr=[&](int x,int y){return (bits==8?60:240)+((x+y*9)%(bits==8?120:480));};
  const size_t lbytes=size_t(cols)*128*colh, cbytes=size_t(cols)*128*(colh/2);
  std::vector<uint8_t> L(lbytes,0),C(cbytes,0);
  for(int y=0;y<H;y++)for(int x=0;x<W;x++){
    size_t base=size_t(x/per)*128*colh+size_t(y)*128;
    if(bits==8)L[base+x%per]=uint8_t(Yv(x,y));
    else{uint32_t*w=(uint32_t*)&L[base+((x%per)/3)*4];*w|=uint32_t(Yv(x,y))<<(10*(x%3));}}
  for(int y=0;y<H/2;y++)for(int x=0;x<W/2;x++){
    // chroma pairs: 8-bit 64 pairs per column row; 10-bit 48 pairs (Cb,Cr,Cb | Cr,Cb,Cr in words)
    int s0=2*x,pc=per; size_t base=size_t(s0/pc)*128*(colh/2)+size_t(y)*128; int i=s0%pc;
    if(bits==8){C[base+i]=uint8_t(Cb(x,y));C[base+i+1]=uint8_t(Cr(x,y));}
    else{for(int k=0;k<2;k++){int j=i+k;uint32_t*w=(uint32_t*)&C[base+(j/3)*4];*w|=uint32_t(k?Cr(x,y):Cb(x,y))<<(10*(j%3));}}}
  auto tbuf=[&](const std::vector<uint8_t>&v,GLenum fmt,GLuint&b,GLuint&t){glGenBuffers(1,&b);glBindBuffer(GL_TEXTURE_BUFFER,b);
    glBufferData(GL_TEXTURE_BUFFER,v.size(),v.data(),GL_STATIC_DRAW);glGenTextures(1,&t);glBindTexture(GL_TEXTURE_BUFFER,t);glTexBuffer(GL_TEXTURE_BUFFER,fmt,b);};
  GLuint lb,lt,cb,ct;
  const GLenum fmt=bits==8?GL_R8UI:GL_R32UI;
  tbuf(L,fmt,lb,lt);tbuf(C,fmt,cb,ct);CHECK(glGetError()==0);
  printf("SANDBUF bits=%d %dx%d cols=%d colh=%d luma=%zu B chroma=%zu B max_texture_buffer=%d elems\n",bits,W,H,cols,colh,lbytes,cbytes,maxtb);
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,W,H);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  const std::string V="#version 320 es\n";
  const std::string vs=V+"out vec2 uv;void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));uv=p;gl_Position=vec4(p*2.0-1.0,0,1);}\n";
  const std::string D="#define PER "+std::to_string(per)+"\n#define COLH "+std::to_string(colh)+"\n#define W "+std::to_string(W)+"\n#define H "+std::to_string(H)+"\n";
  std::string fs=V+"precision highp float;precision highp int;precision highp usamplerBuffer;\n"+D+
    "uniform usamplerBuffer yl;uniform usamplerBuffer cl;in vec2 uv;out vec4 o;\n";
  if(bits==8) fs+=
    "float Y(ivec2 p){p=clamp(p,ivec2(0),ivec2(W-1,H-1));return float(texelFetch(yl,(p.x/PER)*128*COLH+p.y*128+p.x%PER).r);}\n"
    "vec2 C(ivec2 p){p=clamp(p,ivec2(0),ivec2(W/2-1,H/2-1));int s=2*p.x;int a=(s/PER)*128*(COLH/2)+p.y*128+s%PER;"
    " return vec2(float(texelFetch(cl,a).r),float(texelFetch(cl,a+1).r));}\n#define SC 255.0\n";
  else fs+=
    "uint word(usamplerBuffer t,int colrows,int s,int y){return texelFetch(t,(s/PER)*32*colrows+y*32+(s%PER)/3).r;}\n"
    "float Y(ivec2 p){p=clamp(p,ivec2(0),ivec2(W-1,H-1));return float((word(yl,COLH,p.x,p.y)>>uint(10*(p.x%3)))&1023u);}\n"
    "vec2 C(ivec2 p){p=clamp(p,ivec2(0),ivec2(W/2-1,H/2-1));int s=2*p.x;"
    " float b=float((word(cl,COLH/2,s,p.y)>>uint(10*(s%3)))&1023u);float r=float((word(cl,COLH/2,s+1,p.y)>>uint(10*((s+1)%3)))&1023u);return vec2(b,r);}\n#define SC 1023.0\n";
  fs+="float bY(vec2 q){q-=0.5;ivec2 i=ivec2(floor(q));vec2 f=fract(q);"
    " return mix(mix(Y(i),Y(i+ivec2(1,0)),f.x),mix(Y(i+ivec2(0,1)),Y(i+ivec2(1,1)),f.x),f.y);}\n"
    "vec2 bC(vec2 q){q-=0.5;ivec2 i=ivec2(floor(q));vec2 f=fract(q);"
    " return mix(mix(C(i),C(i+ivec2(1,0)),f.x),mix(C(i+ivec2(0,1)),C(i+ivec2(1,1)),f.x),f.y);}\n"
    "void main(){vec2 q=uv*vec2(W,H);float y=bY(q)/SC;vec2 cc=bC(q*0.5)/SC;"
    " y=(y-16.0/255.0)*(255.0/219.0);cc=(cc-128.0/255.0)*(255.0/224.0);"
    " o=vec4(clamp(vec3(y+1.5748*cc.y,y-0.1873*cc.x-0.4681*cc.y,y+1.8556*cc.x),0.0,1.0),1.0);}\n";
  GLuint p=prog(vs,fs);
  GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glViewport(0,0,W,H);
  glUseProgram(p);glUniform1i(glGetUniformLocation(p,"yl"),0);glUniform1i(glGetUniformLocation(p,"cl"),1);
  glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_BUFFER,lt);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_BUFFER,ct);
  glDrawArrays(GL_TRIANGLES,0,3);glFinish();
  double t0=now();for(int i=0;i<frames;i++)glDrawArrays(GL_TRIANGLES,0,3);glFinish();double t1=now();
  printf("TIMING sand_direct bits=%d frames=%d seconds=%.3f fps=%.1f ms=%.2f gl=%x\n",bits,frames,t1-t0,frames/(t1-t0),1000*(t1-t0)/frames,glGetError());
  // Check a few output pixels against a CPU evaluation at exact texel centres (no filtering there).
  std::vector<uint8_t> px(4);int bad=0;
  const int pts[][2]={{0,0},{95,0},{96,1},{127,7},{128,8},{1000,500},{W-2,H-2}};
  for(auto&q:pts){int x=q[0],y=q[1];glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px.data());
    double sc=bits==8?255.0:1023.0;
    double yy=(Yv(x,y)/sc-16.0/255.0)*(255.0/219.0);
    // chroma at q*0.5-0.5 for an exact luma texel centre: bilinear of chroma texels, evaluated on the CPU.
    double cx=(x+0.5)*0.5-0.5,cy=(y+0.5)*0.5-0.5;int ix=(int)floor(cx),iy=(int)floor(cy);double fx=cx-ix,fy=cy-iy;
    auto cl=[&](int X,int Y2,int k){X=std::min(std::max(X,0),W/2-1);Y2=std::min(std::max(Y2,0),H/2-1);return double(k?Cr(X,Y2):Cb(X,Y2));};
    double cc[2];for(int k=0;k<2;k++)cc[k]=((cl(ix,iy,k)*(1-fx)+cl(ix+1,iy,k)*fx)*(1-fy)+(cl(ix,iy+1,k)*(1-fx)+cl(ix+1,iy+1,k)*fx)*fy)/sc;
    double cb2=(cc[0]-128.0/255.0)*(255.0/224.0),cr2=(cc[1]-128.0/255.0)*(255.0/224.0);
    double rgb[3]={yy+1.5748*cr2,yy-0.1873*cb2-0.4681*cr2,yy+1.8556*cb2};int e=0;
    for(int k=0;k<3;k++){int want=(int)lround(std::min(std::max(rgb[k],0.0),1.0)*255);e=std::max(e,abs(want-px[k]));}
    if(e>2)bad++;printf("PIXEL (%d,%d) got=%u,%u,%u maxerr=%d\n",x,y,px[0],px[1],px[2],e);}
  // Baseline: the same full-screen draw sampling a tiled RGBA8 texture (what the detile path draws after the TFU).
  GLuint tt;glGenTextures(1,&tt);glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,tt);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,W,H);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
  GLuint p2=prog(vs,V+"precision highp float;uniform sampler2D t;in vec2 uv;out vec4 o;void main(){o=texture(t,uv);}\n");
  glUseProgram(p2);glUniform1i(glGetUniformLocation(p2,"t"),2);glDrawArrays(GL_TRIANGLES,0,3);glFinish();
  t0=now();for(int i=0;i<frames;i++)glDrawArrays(GL_TRIANGLES,0,3);glFinish();t1=now();
  printf("TIMING tiled_rgba_blit frames=%d fps=%.1f ms=%.2f\n",frames,frames/(t1-t0),1000*(t1-t0)/frames);
  printf("RESULT sandbuf bits=%d bad=%d gl=%x\n",bits,bad,glGetError());return bad?1:0;}
