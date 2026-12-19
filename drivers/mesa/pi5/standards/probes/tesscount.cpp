// SPDX-License-Identifier: MIT
// ES 3.2 probe of TessellationShaderUtils::captureTessellationData (KHR-GLES3x tessellation_shader):
// 1-vertex patches, generic TC/TE shaders, GL_PRIMITIVES_GENERATED around one draw, no XFB active.
// Variants (argv[1]): const  = levels written as constants in the TCS
//                     uniform = levels from default-block uniforms (as the CTS does)
//                     ubo     = levels from a uniform block
//                     attr    = levels passed from the VS as a varying
// argv[2]: triangles|quads|isolines   argv[3]: point|fill   argv[4]: xfb (declare result_uvw varyings)
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint sh(GLenum t,const std::string &src){GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
 GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n%s\n",m,p);exit(3);}return s;}
int main(int argc,char**argv){
  std::string var=argc>1?argv[1]:"uniform", mode=argc>2?argv[2]:"triangles";
  bool point=argc>3&&!strcmp(argv[3],"point"), xfb=argc>4&&!strcmp(argv[4],"xfb"), discard=argc>5&&!strcmp(argv[5],"discard");
  auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
  CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE};
  auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
  std::string V="#version 320 es\n";
  std::string vs=V+(var=="attr"?"out vec4 lv;\n":"")+"void main(){\n gl_Position=vec4(1.0,0.0,0.0,1.0);\n"+(var=="attr"?" lv=vec4(2.0,3.0,4.0,5.0);\n":"")+"}\n";
  std::string tcs=V+"layout(vertices=1) out;\n";
  std::string lv;
  if(var=="uniform"){tcs+="uniform vec2 inner_tess_level;\nuniform vec4 outer_tess_level;\n";lv="inner_tess_level.x,inner_tess_level.y,outer_tess_level.x,outer_tess_level.y,outer_tess_level.z,outer_tess_level.w";}
  else if(var=="ubo"){tcs+="layout(std140) uniform L{vec2 inner_tess_level;vec4 outer_tess_level;};\n";lv="inner_tess_level.x,inner_tess_level.y,outer_tess_level.x,outer_tess_level.y,outer_tess_level.z,outer_tess_level.w";}
  else if(var=="attr"){tcs+="in vec4 lv[];\n";lv="lv[0].x,lv[0].y,lv[0].z,lv[0].w,lv[0].z,lv[0].w";}
  else lv="2.0,3.0,4.0,5.0,4.0,5.0";
  {std::string a[6];size_t p=0;for(int i=0;i<6;i++){size_t q=lv.find(',',p);a[i]=lv.substr(p,q==std::string::npos?q:q-p);p=q+1;}
   tcs+="void main(){\n gl_out[gl_InvocationID].gl_Position=gl_in[0].gl_Position;\n gl_TessLevelInner[0]="+a[0]+";\n gl_TessLevelInner[1]="+a[1]+
   ";\n gl_TessLevelOuter[0]="+a[2]+";\n gl_TessLevelOuter[1]="+a[3]+";\n gl_TessLevelOuter[2]="+a[4]+";\n gl_TessLevelOuter[3]="+a[5]+";\n}\n";}
  std::string tes=V+"layout("+mode+(point?", point_mode":"")+") in;\nout vec3 result_uvw;\nvoid main(){\n gl_Position=gl_in[0].gl_Position;\n result_uvw=gl_TessCoord;\n}\n";
  std::string fs=V+"void main(){}\n";
  GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_TESS_CONTROL_SHADER,tcs));
  glAttachShader(p,sh(GL_TESS_EVALUATION_SHADER,tes));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
  if(xfb){const char*v[]={"result_uvw"};glTransformFeedbackVaryings(p,1,v,GL_INTERLEAVED_ATTRIBS);}
  glLinkProgram(p);
  GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){char m[2048]{};glGetProgramInfoLog(p,sizeof m,nullptr,m);fprintf(stderr,"LINK %s\n",m);return 4;}
  GLuint fb,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
  glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
  GLuint vao,q,ubo;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  glUseProgram(p);
  const float in[2]={2.0f,3.0f},out[4]={4.0f,5.0f,4.0f,5.0f};
  if(var=="uniform"){glUniform2fv(glGetUniformLocation(p,"inner_tess_level"),1,in);glUniform4fv(glGetUniformLocation(p,"outer_tess_level"),1,out);}
  if(var=="ubo"){float data[8]={in[0],in[1],0,0,out[0],out[1],out[2],out[3]};glGenBuffers(1,&ubo);glBindBuffer(GL_UNIFORM_BUFFER,ubo);
    glBufferData(GL_UNIFORM_BUFFER,sizeof data,data,GL_STATIC_DRAW);glUniformBlockBinding(p,glGetUniformBlockIndex(p,"L"),0);glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);}
  glPatchParameteri(GL_PATCH_VERTICES,1);
  glGenQueries(1,&q);
  if(discard)glEnable(GL_RASTERIZER_DISCARD);  // the TCTE tests count with discard on (esextcTessellationShaderTCTE.cpp:251)
  printf("setup gl=%x\n",glGetError());
  glBeginQuery(GL_PRIMITIVES_GENERATED,q);
  glDrawArrays(GL_PATCHES,0,1);printf("draw gl=%x\n",glGetError());
  glEndQuery(GL_PRIMITIVES_GENERATED);
  GLuint n=0;glGetQueryObjectuiv(q,GL_QUERY_RESULT,&n);
  printf("RESULT %s %s %s %s %s primitives_generated=%u gl=%x\n",var.c_str(),mode.c_str(),point?"point":"fill",xfb?"xfb":"noxfb",discard?"discard":"raster",n,glGetError());
  return 0;
}
