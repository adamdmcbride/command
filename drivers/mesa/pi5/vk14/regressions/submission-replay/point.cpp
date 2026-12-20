// SPDX-License-Identifier: MIT
// Offline GL isolines + point_mode. Adapted from tes-cull and stageprobe.c.
// c++ -std=c++17 -O2 tes-point.cpp -lEGL -lGL -o tes-point
// ./tes-point trace (V3D no-device), or ./tes-point reference (llvmpipe).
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
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "REFUSE line=%d %s\n",__LINE__,#x); std::exit(2); } } while (0)
static void check(int line) {
    const GLenum err = glGetError();
    if (err) {
        std::fprintf(stderr,"GL_ERROR line=%d code=%04x\n", line, err);
        std::exit(3);
    }
}
#define CHECK() check(__LINE__)
static void attach(GLuint program, GLenum type, const std::string &body) {
    const char *parts[] = {"#version 460 core\n", body.c_str()};
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 2, parts, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096]{};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "stage=%04x %s\n%s\n", type, log, body.c_str());
    }
    REQUIRE(ok);
    glAttachShader(program, s);
    glDeleteShader(s);
}

static void run(bool trace, bool gs, bool dynamic) {
    const GLuint p=glCreateProgram();
    attach(p,GL_VERTEX_SHADER,std::string(dynamic?"uniform int gate;\n":"")+
           "flat out int out_vs; void main(){ gl_Position=vec4(0,0,0,1); out_vs="+
           (dynamic?"gate":"8")+"; }");
    attach(p,GL_TESS_CONTROL_SHADER,R"(
        layout(vertices=1) out;
        flat in int out_vs[]; flat out int out_tc[];
        void main(){
            out_tc[gl_InvocationID]=out_vs[0]==8 ? 8 : -1;
            gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;
            gl_TessLevelOuter[0]=1.0; gl_TessLevelOuter[1]=1.0;
        })");
    attach(p,GL_TESS_EVALUATION_SHADER,R"(
        layout(isolines,equal_spacing,point_mode) in;
        flat in int out_tc[]; flat out int out_te;
        void main(){ out_te=out_tc[0]==8 ? 8 : 0; gl_Position=vec4(0,0,0,1); })");
    if (gs) {
        attach(p,GL_GEOMETRY_SHADER,R"(
            layout(points) in;
            layout(triangle_strip,max_vertices=4) out;
            flat in int out_te[]; flat out int out_gs;
            void main(){
                int r=out_te[0]==8 ? 8 : -1;
                gl_Position=vec4(-1, 1,0,1); out_gs=r; EmitVertex();
                gl_Position=vec4(-1,-1,0,1); out_gs=r; EmitVertex();
                gl_Position=vec4( 1, 1,0,1); out_gs=r; EmitVertex();
                gl_Position=vec4( 1,-1,0,1); out_gs=r; EmitVertex();
                EndPrimitive();
            })");
        attach(p,GL_FRAGMENT_SHADER,R"(
            flat in int out_gs; layout(location=0) out vec4 c;
            void main(){ c=vec4(out_gs==8 ? 1.0 : 0.0,1,0,1); })");
    }
    const char *v=gs?"out_gs":"out_te";
    glTransformFeedbackVaryings(p,1,&v,GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    GLint ok=0;
    glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if (!ok) {
        char log[4096]{};
        glGetProgramInfoLog(p,sizeof log,nullptr,log);
        std::fprintf(stderr,"link %s\n",log);
    }
    REQUIRE(ok);
    glUseProgram(p);
    GLint loc=dynamic?glGetUniformLocation(p,"gate"):-1;
    REQUIRE(!dynamic || loc>=0);
    GLuint buf,q;
    glGenBuffers(1,&buf);
    glGenQueries(1,&q);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buf);
    const unsigned prim=gs?4:2, words=gs?12:2;
    for (int gate:{8,7}) {
        if (!dynamic && gate!=8) continue;
        if (dynamic) glUniform1i(loc,gate);
        glClearColor(0,0,1,1);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!gs) glEnable(GL_RASTERIZER_DISCARD);
        // Two points, or two strips expanded to four independent triangles.
        std::array<GLint,16> data;
        data.fill(-7);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof data,data.data(),GL_DYNAMIC_READ);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buf);
        CHECK();
        std::fprintf(stderr,"ISO_DRAW gs=%u dynamic=%u gate=%d want=%u words=%u\n",
                     unsigned(gs),unsigned(dynamic),gate,prim,words);
        glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,q);
        glBeginTransformFeedback(gs?GL_TRIANGLES:GL_POINTS);
        glDrawArrays(GL_PATCHES,0,1);
        glEndTransformFeedback();
        glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
        glDisable(GL_RASTERIZER_DISCARD);
        glFinish();
        CHECK();
        GLuint count=0;
        glGetQueryObjectuiv(q,GL_QUERY_RESULT,&count);
        CHECK();
        const GLint value=gate==8?8:(gs?-1:0);
        std::printf("ISO_CASE gs=%u dynamic=%u gate=%d reported=%u expected=%u value=%d words=%u\n",
                    unsigned(gs),unsigned(dynamic),gate,count,prim,value,words);
        if (!trace) {
            REQUIRE(count==prim);
            glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof data,data.data());
            CHECK();
            for (unsigned i=0;i<data.size();++i) REQUIRE(data[i]==(i<words?value:-7));
            std::array<GLubyte,8*8*4> pixels{};
            glReadPixels(0,0,8,8,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            CHECK();
            for (unsigned i=0;i<pixels.size();i+=4) {
                REQUIRE(pixels[i]==(gs && value==8?255:0) && pixels[i+1]==(gs?255:0) &&
                        pixels[i+2]==(gs?0:255) && pixels[i+3]==255);
            }
        }
    }
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,0);
    glDeleteQueries(1,&q);
    glDeleteBuffers(1,&buf);
    glUseProgram(0);
    glDeleteProgram(p);
    CHECK();
}

int main(int argc,char **argv) {
    REQUIRE(argc==2);
    const bool trace=!std::strcmp(argv[1],"trace");
    REQUIRE(trace || !std::strcmp(argv[1],"reference"));
    struct stat st{};
    REQUIRE(syscall(SYS_newfstatat,AT_FDCWD,"/dev/dri",&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT);
    for (const char *key:{"MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE",
                          "MESA_EXTENSION_OVERRIDE","V3D_HW_TESS","V3D_HW_TESS_XFB"})
        REQUIRE(!std::getenv(key));
    EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
    REQUIRE(d && eglInitialize(d,nullptr,nullptr) && eglBindAPI(EGL_OPENGL_API));
    const EGLint attrs[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,6,
                          EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    EGLContext ctx=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,attrs);
    REQUIRE(ctx && eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
    auto renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    auto version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
    REQUIRE(renderer && version);
    std::printf("CONTEXT %s | %s\n",renderer,version);
    REQUIRE(trace?!std::strcmp(renderer,"V3D 7.1.10.2"):!std::strncmp(renderer,"llvmpipe",8));
    GLuint vao,fb,rb;
    glGenVertexArrays(1,&vao); glBindVertexArray(vao);
    glGenFramebuffers(1,&fb); glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,8,8);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glViewport(0,0,8,8);
    glDisable(GL_DITHER);
    glPatchParameteri(GL_PATCH_VERTICES,1);
    for (bool dynamic:{false,true}) for (bool gs:{false,true}) run(trace,gs,dynamic);
    glDeleteFramebuffers(1,&fb); glDeleteRenderbuffers(1,&rb); glDeleteVertexArrays(1,&vao);
    CHECK();
    REQUIRE(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    REQUIRE(eglDestroyContext(d,ctx) && eglTerminate(d));
    std::printf("ISO_END mode=%s draws=6 verified_payload=%u guards=%u pixels=%u\n",
                trace?"TRACE_ONLY":"REFERENCE",trace?0u:42u,trace?0u:54u,trace?0u:384u);
}
