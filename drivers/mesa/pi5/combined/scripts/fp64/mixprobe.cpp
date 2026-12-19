// SPDX-License-Identifier: MIT
// Compile and link fp64 mix() variants the way KHR-GL40.gpu_shader_fp64.builtin.mix_* does
// (vertex shader, captured with transform feedback). Driver compile only: run with the noop DRM shim.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static GLuint shader(GLenum t,const std::string&src){
    GLuint s=glCreateShader(t);const char*p=src.c_str();glShaderSource(s,1,&p,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char m[2048]{};glGetShaderInfoLog(s,sizeof m,nullptr,m);fprintf(stderr,"COMPILE %s\n",m);exit(3);}return s;}
int main(int argc,char**argv){
    const char* type=argc>1?argv[1]:"double"; const char* sel=argc>2?argv[2]:"bool";
    auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
    CHECK(eglBindAPI(EGL_OPENGL_API));
    const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,0,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
    std::string T=type, S=sel;
    std::string vs="#version 400 core\nuniform "+T+" x; uniform "+T+" y; uniform "+S+" k;\nflat out "+T+" r;\nvoid main(){ r = mix(x,y,k); gl_Position=vec4(0.0); }\n";
    GLuint p=glCreateProgram(); glAttachShader(p,shader(GL_VERTEX_SHADER,vs));
    const char* v[]={"r"}; glTransformFeedbackVaryings(p,1,v,GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p); GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok); CHECK(ok);
    GLuint fb,rb; glGenFramebuffers(1,&fb); glBindFramebuffer(GL_FRAMEBUFFER,fb); glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,4,4); glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    GLuint vao,buf; glGenVertexArrays(1,&vao); glBindVertexArray(vao); glGenBuffers(1,&buf);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf); glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,256,nullptr,GL_STREAM_READ);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf); glUseProgram(p); glEnable(GL_RASTERIZER_DISCARD);
    glBeginTransformFeedback(GL_POINTS); glDrawArrays(GL_POINTS,0,1); glEndTransformFeedback(); glFinish();
    printf("MIXPROBE %s %s OK gl=%x\n",type,sel,glGetError()); return 0;
}
