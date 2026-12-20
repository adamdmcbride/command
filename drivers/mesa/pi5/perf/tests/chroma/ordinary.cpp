// SPDX-License-Identifier: MIT
// Offline only. Exercise real V3D draw/clear dispatch on Mesa's no-op shim.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"FAIL line %d\n",__LINE__); std::exit(1);} } while(0)
static GLuint shader(GLenum stage,bool es,const char *body) {
    const char *parts[] = {es ? "#version 320 es\nprecision highp float;\n" : "#version 400 core\n",body};
    GLuint s = glCreateShader(stage);
    glShaderSource(s,2,parts,nullptr);
    glCompileShader(s);
    GLint ok=0;
    glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    CHECK(ok);
    return s;
}
static void exercise(EGLDisplay d,bool es) {
    CHECK(eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API));
    EGLint attrs[] = { EGL_CONTEXT_MAJOR_VERSION,es?3:4,EGL_CONTEXT_MINOR_VERSION,es?2:0,
                      es?EGL_NONE:EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE };
    auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,attrs);
    CHECK(c && eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
    const char *r = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    CHECK(r && std::strstr(r,"V3D"));
    GLuint prog=glCreateProgram(),vao=0,fbo=0,rb=0;
    GLuint vs=shader(GL_VERTEX_SHADER,es,"void main(){ gl_Position=vec4(gl_VertexID==1?1.:-1.,gl_VertexID==2?1.:-1.,0.,1.); }");
    GLuint fs=shader(GL_FRAGMENT_SHADER,es,"layout(location=0) out vec4 color; void main(){color=vec4(1.,0.,1.,1.);}");
    glAttachShader(prog,vs); glAttachShader(prog,fs); glLinkProgram(prog);
    GLint ok=0;
    glGetProgramiv(prog,GL_LINK_STATUS,&ok); CHECK(ok);
    glUseProgram(prog);
    glGenVertexArrays(1,&vao); glBindVertexArray(vao);
    glGenFramebuffers(1,&fbo); glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,32,32);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glViewport(0,0,32,32);
    for(unsigned i=0;i<16;++i){
        glClearColor(0.f,0.f,float(i)/16.f,1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        for(unsigned j=0;j<16;++j) {
            glColorMask(GL_TRUE,(j&1)?GL_TRUE:GL_FALSE,GL_TRUE,GL_TRUE);
            glDrawArraysInstanced(GL_TRIANGLES,0,3,1+j);
        }
    }
    glFlush();
    CHECK(glGetError()==GL_NO_ERROR);
    std::printf("TRACE api=%s draws=256 clears=16 renderer=%s version=%s\n",es?"ES":"GL",r,glGetString(GL_VERSION));
    glDeleteRenderbuffers(1,&rb); glDeleteFramebuffers(1,&fbo); glDeleteVertexArrays(1,&vao);
    glUseProgram(0); glDeleteProgram(prog); glDeleteShader(vs); glDeleteShader(fs);
    CHECK(glGetError()==GL_NO_ERROR);
    CHECK(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    CHECK(eglDestroyContext(d,c));
}
int main(){
    auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
    CHECK(d && eglInitialize(d,nullptr,nullptr));
    exercise(d,false); exercise(d,true);
    CHECK(eglTerminate(d));
}
