// SPDX-License-Identifier: MIT
// cl_khr_gl_sharing check on EGL surfaceless + ES 3.2: an OpenCL kernel writes a GL buffer and a
// GL RGBA8 texture created in the same EGL context; GL reads both back.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_gl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CK(x) do{cl_int e_=(x);if(e_!=CL_SUCCESS){printf("CLFAIL %d %s = %d\n",__LINE__,#x,e_);return 2;}}while(0)
static const char *src =
 "kernel void fill(global uint *b){ uint i=get_global_id(0); b[i]=i*3u+7u; }\n"
 "kernel void paint(write_only image2d_t im){ int2 p=(int2)(get_global_id(0),get_global_id(1));\n"
 "  write_imagef(im,p,(float4)(p.x/63.0f,p.y/63.0f,0.5f,1.0f)); }\n";
int main(){
  EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr); if(!eglInitialize(d,0,0)){puts("EGLFAIL");return 2;}
  eglBindAPI(EGL_OPENGL_ES_API); const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  EGLContext c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a); if(!c||!eglMakeCurrent(d,0,0,c)){puts("EGLFAIL ctx");return 2;}
  const int N=4096,W=64,H=64; GLuint buf,tex; glGenBuffers(1,&buf); glBindBuffer(GL_ARRAY_BUFFER,buf);
  std::vector<unsigned> z(N,0); glBufferData(GL_ARRAY_BUFFER,N*4,z.data(),GL_DYNAMIC_DRAW);
  glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex); glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,W,H); glFinish();
  cl_platform_id pl[4]; cl_uint np=0; CK(clGetPlatformIDs(4,pl,&np));
  cl_platform_id P=nullptr; for(cl_uint i=0;i<np;i++){char n[64]={};clGetPlatformInfo(pl[i],CL_PLATFORM_NAME,64,n,0);if(!strcmp(n,"rusticl"))P=pl[i];}
  if(!P){puts("NO rusticl platform");return 2;}
  cl_context_properties pr[]={CL_CONTEXT_PLATFORM,(cl_context_properties)P,CL_GL_CONTEXT_KHR,(cl_context_properties)c,CL_EGL_DISPLAY_KHR,(cl_context_properties)d,0};
  auto getdev=(clGetGLContextInfoKHR_fn)clGetExtensionFunctionAddressForPlatform(P,"clGetGLContextInfoKHR");
  cl_device_id dev; size_t sz=0; if(!getdev){puts("NO clGetGLContextInfoKHR");return 2;}
  CK(getdev(pr,CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR,sizeof dev,&dev,&sz));
  cl_int e; cl_context cx=clCreateContext(pr,1,&dev,0,0,&e); CK(e);
  cl_command_queue q=clCreateCommandQueueWithProperties(cx,dev,0,&e); CK(e);
  cl_program pg=clCreateProgramWithSource(cx,1,&src,0,&e); CK(e); e=clBuildProgram(pg,1,&dev,"",0,0);
  if(e){char log[4096]={};clGetProgramBuildInfo(pg,dev,CL_PROGRAM_BUILD_LOG,sizeof log,log,0);printf("BUILD %d %s\n",e,log);return 2;}
  cl_mem mb=clCreateFromGLBuffer(cx,CL_MEM_WRITE_ONLY,buf,&e); CK(e);
  cl_mem mt=clCreateFromGLTexture(cx,CL_MEM_WRITE_ONLY,GL_TEXTURE_2D,0,tex,&e); CK(e);
  cl_kernel k1=clCreateKernel(pg,"fill",&e); CK(e); cl_kernel k2=clCreateKernel(pg,"paint",&e); CK(e);
  CK(clSetKernelArg(k1,0,sizeof mb,&mb)); CK(clSetKernelArg(k2,0,sizeof mt,&mt));
  cl_mem objs[2]={mb,mt}; CK(clEnqueueAcquireGLObjects(q,2,objs,0,0,0));
  size_t g1=N, g2[2]={W,H}; CK(clEnqueueNDRangeKernel(q,k1,1,0,&g1,0,0,0,0)); CK(clEnqueueNDRangeKernel(q,k2,2,0,g2,0,0,0,0));
  CK(clEnqueueReleaseGLObjects(q,2,objs,0,0,0)); CK(clFinish(q));
  int bad=0; auto *m=(unsigned*)glMapBufferRange(GL_ARRAY_BUFFER,0,N*4,GL_MAP_READ_BIT);
  if(!m){printf("MAPFAIL gl=%x\n",glGetError());return 2;} for(int i=0;i<N;i++) if(m[i]!=unsigned(i)*3u+7u) bad++; glUnmapBuffer(GL_ARRAY_BUFFER);
  GLuint fb; glGenFramebuffers(1,&fb); glBindFramebuffer(GL_FRAMEBUFFER,fb); glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
  std::vector<unsigned char> px(W*H*4); glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px.data()); int tbad=0;
  for(int y=0;y<H;y++)for(int x=0;x<W;x++){unsigned char*p=&px[(y*W+x)*4]; int ex=int(x/63.0f*255+0.5f), ey=int(y/63.0f*255+0.5f);
    if(abs(p[0]-ex)>1||abs(p[1]-ey)>1||abs(p[2]-128)>1||p[3]!=255) tbad++;}
  printf("RESULT clgl buffer_bad=%d/%d texture_bad=%d/%d gl=%x\n",bad,N,tbad,W*H,glGetError());
  return bad||tbad;}
