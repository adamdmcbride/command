// SPDX-License-Identifier: MIT
// ES 3.2 probe of KHR-GLES31 shader_multisample_interpolation.render / sample_variables.position:
// draws a quad into a SAMPLES-sample RGBA32F texture with one fragment expression, then copies each
// sample out with texelFetch and prints pixel (1,1) and (2,5) for every sample.
//   msinterp SAMPLES MODE     MODE: pos | sample | at_sample | at_offset | sample_check | id
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <set>
#include <tuple>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint prog(const std::string &v,const std::string &f){GLuint p=glCreateProgram();for(auto [t,s]:{std::pair{GL_VERTEX_SHADER,v},{GL_FRAGMENT_SHADER,f}}){
 GLuint o=glCreateShader(t);const char*c=s.c_str();glShaderSource(o,1,&c,nullptr);glCompileShader(o);GLint ok;glGetShaderiv(o,GL_COMPILE_STATUS,&ok);
 if(!ok){char m[2048]{};glGetShaderInfoLog(o,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s",m,c);exit(3);}glAttachShader(p,o);}
 glLinkProgram(p);GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);CHECK(ok);return p;}
int main(int argc,char**argv){
  int S=argc>1?atoi(argv[1]):4; std::string mode=argc>2?argv[2]:"pos"; const int W=8,H=8;
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::string V="#version 320 es\n", q=(mode=="sample"||mode=="sample_check")?"sample ":"";
  std::string expr= mode=="pos"?"vec4(gl_SamplePosition,0.0,1.0)": mode=="id"?"vec4(float(gl_SampleID),0.0,0.0,1.0)":
     mode=="at_sample"||mode=="sample_check"?"interpolateAtSample(base,gl_SampleID)": mode=="at_offset"?"interpolateAtOffset(base,gl_SamplePosition-0.5)":"v";
  std::string cond= mode=="sample_check"?"t==v":"true";
  GLuint p=prog(V+"layout(location=0) in vec2 pos;\nout highp vec4 base;\n"+q+"out highp vec4 v;\nvoid main(){base=vec4(pos*0.5+0.5,0.0,1.0);v=base;gl_Position=vec4(pos,0.0,1.0);}\n",
                V+"in highp vec4 base;\n"+q+"in highp vec4 v;\nlayout(location=0) out highp vec4 o;\nvoid main(){highp vec4 t="+expr+";o=vec4(t.x,t.y,("+cond+")?1.0:0.0,1.0);}\n");
  GLuint tex,fb;glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D_MULTISAMPLE,tex);glTexStorage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE,S,GL_RGBA32F,W,H,GL_FALSE);
  GLint got=0;glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE,0,GL_TEXTURE_SAMPLES,&got);
  glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D_MULTISAMPLE,tex,0);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
  printf("requested=%d texture_samples=%d\n",S,got);
  for(int i=0;i<S;i++){float sp[2];glGetMultisamplefv(GL_SAMPLE_POSITION,i,sp);printf("GL_SAMPLE_POSITION[%d]=%.4f,%.4f\n",i,sp[0],sp[1]);}
  glViewport(0,0,W,H);const float quad[]={-1,-1,-1,1,1,-1,1,1};GLuint vao,vb;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  glGenBuffers(1,&vb);glBindBuffer(GL_ARRAY_BUFFER,vb);glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);glVertexAttribPointer(0,2,GL_FLOAT,0,0,nullptr);glEnableVertexAttribArray(0);
  glUseProgram(p);glDrawArrays(GL_TRIANGLE_STRIP,0,4);printf("draw gl=%x\n",glGetError());
  // copy all samples into a W*S x H float texture
  GLuint out,fb2;glGenTextures(1,&out);glBindTexture(GL_TEXTURE_2D,out);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA32F,W*S,H);
  glGenFramebuffers(1,&fb2);glBindFramebuffer(GL_FRAMEBUFFER,fb2);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,out,0);
  GLuint r=prog(V+"layout(location=0) in vec2 pos;\nvoid main(){gl_Position=vec4(pos,0.0,1.0);}\n",
                V+"uniform highp sampler2DMS t;\nuniform int n;\nlayout(location=0) out highp vec4 o;\nvoid main(){ivec2 c=ivec2(int(gl_FragCoord.x)/n,int(gl_FragCoord.y));o=texelFetch(t,c,int(gl_FragCoord.x)%n);}\n");
  glUseProgram(r);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D_MULTISAMPLE,tex);glUniform1i(glGetUniformLocation(r,"t"),0);glUniform1i(glGetUniformLocation(r,"n"),S);
  glViewport(0,0,W*S,H);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
  std::vector<float> px(W*S*H*4);glReadPixels(0,0,W*S,H,GL_RGBA,GL_FLOAT,px.data());printf("read gl=%x\n",glGetError());
  std::set<std::tuple<float,float>> uniq;int bad=0;
  for(int y=0;y<H;y++)for(int x=0;x<W;x++)for(int s=0;s<S;s++){float*f=&px[((y*W*S)+x*S+s)*4];uniq.insert({f[0],f[1]});if(f[2]!=1.0f)bad++;
    if((x==1&&y==1)||(x==2&&y==5))printf("px(%d,%d) s%d = %.4f %.4f %.1f %.1f\n",x,y,s,f[0],f[1],f[2],f[3]);}
  printf("RESULT samples=%d mode=%s unique=%zu expected_unique=%d cond_fail=%d\n",S,mode.c_str(),uniq.size(),W*H*S,bad);
  return 0;
}
