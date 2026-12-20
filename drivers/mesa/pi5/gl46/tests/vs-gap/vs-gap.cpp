// SPDX-License-Identifier: MIT
// Offline only. c++ -std=c++17 -O2 vs-gap.cpp -lEGL -lGL -o vs-gap
// Run with "reference" (llvmpipe) or "trace" (no-device V3D).
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr,"REFUSE line=%d %s\n",__LINE__,#x); std::exit(2); } } while (0)

static void check(int line) {
    GLenum e=glGetError();
    if(e) { std::fprintf(stderr,"GL_ERROR line=%d code=%04x\n",line,e); std::exit(3); }
}
#define CHECK() check(__LINE__)

static GLuint program(bool gaps) {
    const char *source=R"(#version 400 core
flat out uint lane;
flat out uvec2 pairOut;
void main() {
    uint n=uint(gl_VertexID)+32u*uint(gl_InstanceID);
    lane=0x81000000u+n;
    pairOut=uvec2(0x51000000u+n,0x71000000u+n);
    gl_Position=vec4(0.125,0,0,1);
})";
    GLuint vs=glCreateShader(GL_VERTEX_SHADER), p=glCreateProgram();
    glShaderSource(vs,1,&source,nullptr);
    glCompileShader(vs);
    GLint ok=0;
    char log[2048]{};
    glGetShaderiv(vs,GL_COMPILE_STATUS,&ok);
    if(!ok) { glGetShaderInfoLog(vs,sizeof log,nullptr,log); std::fprintf(stderr,"%s\n",log); }
    REQUIRE(ok);
    glAttachShader(p,vs);
    glDeleteShader(vs);
    const char *sparse[]={"gl_SkipComponents1","lane","gl_SkipComponents2","pairOut","gl_SkipComponents3"};
    const char *dense[]={"lane","pairOut"};
    glTransformFeedbackVaryings(p,gaps?5:2,gaps?sparse:dense,GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok) { glGetProgramInfoLog(p,sizeof log,nullptr,log); std::fprintf(stderr,"%s\n",log); }
    REQUIRE(ok);
    CHECK();
    return p;
}

static unsigned trial(GLuint p,bool gaps,bool pause,bool trace,unsigned ordinal) {
    constexpr unsigned prefix=16, rows=6;
    const unsigned stride=gaps?9:3;
    using Data=std::array<GLuint,prefix+rows*9+16>;
    Data initial{},got{};
    for(unsigned i=0;i<initial.size();++i) initial[i]=0xdede0000u+ordinal*256u+i;
    auto want=initial;
    // Two points followed by two instances of two points. The first draw
    // and second draw deliberately use different starting vertices.
    constexpr GLuint keys[rows]={3,4,8,9,40,41};
    for(unsigned j=0;j<rows;++j){
        auto at=prefix+j*stride;
        want[at+(gaps?1:0)]=0x81000000u+keys[j];
        want[at+(gaps?4:1)]=0x51000000u+keys[j];
        want[at+(gaps?5:2)]=0x71000000u+keys[j];
    }
    GLuint buf,q;
    glGenBuffers(1,&buf);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof initial,initial.data(),GL_DYNAMIC_COPY);
    glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf,prefix*4,rows*stride*4);
    glGenQueries(1,&q);
    glUseProgram(p);
    glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);
    glBeginTransformFeedback(GL_POINTS);
    CHECK();
    glDrawArrays(GL_POINTS,3,2);
    CHECK();
    if(pause){
        glPauseTransformFeedback();
        glDrawArrays(GL_POINTS,17,1);
        glResumeTransformFeedback();
        CHECK();
    }
    glDrawArraysInstanced(GL_POINTS,8,2,2);
    glEndTransformFeedback();
    glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
    CHECK();
    GLuint written=0;
    glGetQueryObjectuiv(q,GL_QUERY_RESULT,&written);
    glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof got,got.data());
    CHECK();
    unsigned wrong=0;
    if(!trace){
        for(unsigned i=0;i<want.size();++i) if(want[i]!=got[i]) {
            if(++wrong<=6) std::fprintf(stderr,"MISMATCH case=%u word=%u field=%s got=%08x want=%08x\n",
                ordinal,i,want[i]==initial[i]?"guard":"data",got[i],want[i]);
        }
        wrong+=written!=rows;
    }
    std::printf("VS_GAP case=%u stride=%u pause=%u written=%u checked=%zu mismatches=%u\n",
                ordinal,stride,unsigned(pause),written,trace?size_t(0):want.size(),wrong);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,0);
    glDeleteQueries(1,&q);
    glDeleteBuffers(1,&buf);
    glUseProgram(0);
    CHECK();
    return wrong;
}

int main(int argc,char **argv){
    REQUIRE(argc==2);
    const bool trace=!std::strcmp(argv[1],"trace");
    REQUIRE(trace||!std::strcmp(argv[1],"reference"));
    struct stat st{};
    REQUIRE(syscall(SYS_newfstatat,AT_FDCWD,"/dev/dri",&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT);
    for(const char *k:{"MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE"})
        REQUIRE(!std::getenv(k));
    EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
    REQUIRE(d && eglInitialize(d,nullptr,nullptr) && eglBindAPI(EGL_OPENGL_API));
    EGLint attrs[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,0,
                    EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    EGLContext ctx=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,attrs);
    REQUIRE(ctx && eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
    auto r=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    auto v=reinterpret_cast<const char*>(glGetString(GL_VERSION));
    REQUIRE(r && v);
    std::printf("CONTEXT %s | %s\n",r,v);
    REQUIRE(trace?!std::strcmp(r,"V3D 7.1.10.2"):!std::strncmp(r,"llvmpipe",8));
    GLuint vao,fb,rb;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,4,4);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glViewport(0,0,4,4);
    glEnable(GL_RASTERIZER_DISCARD);
    GLuint dense=program(false), sparse=program(true);
    unsigned wrong=0, ordinal=0;
    for(bool pause:{false,true}) for(bool gaps:{false,true,false})
        wrong+=trial(gaps?sparse:dense,gaps,pause,trace,++ordinal);
    glDisable(GL_RASTERIZER_DISCARD);
    glDeleteProgram(sparse);glDeleteProgram(dense);
    glDeleteFramebuffers(1,&fb);glDeleteRenderbuffers(1,&rb);glDeleteVertexArrays(1,&vao);
    CHECK();
    REQUIRE(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    REQUIRE(eglDestroyContext(d,ctx) && eglTerminate(d));
    std::printf("VS_GAP_END mode=%s trials=%u words=%u mismatches=%u\n",
                trace?"TRACE_ONLY":"REFERENCE",ordinal,trace?0:86*ordinal,wrong);
    return wrong?1:0;
}
