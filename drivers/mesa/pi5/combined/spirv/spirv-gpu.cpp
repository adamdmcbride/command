// SPDX-License-Identifier: MIT
// GPU variant of Codex native18 binary1/import.cpp: mode gpu runs on the real V3D and checks pixels and buffer data.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <vector>
#include <cerrno>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CHECK %d %s gl=%x\n",__LINE__,#x,glGetError());exit(2);}}while(0)
static bool extension(const char *name){
    GLint count=0;glGetIntegerv(GL_NUM_EXTENSIONS,&count);
    for(int i=0;i<count;++i)if(!strcmp((const char*)glGetStringi(GL_EXTENSIONS,i),name))return true;
    return false;
}
#include <set>
#include <string>
static PFNGLSPECIALIZESHADERARBPROC spec;
static GLuint module(GLenum type,const char* file,const char* kind) {
    GLuint s=glCreateShader(type); CHECK(s);
    std::string path=std::string(file)+"."+kind+".spv";
    auto *f=fopen(path.c_str(),"rb"); CHECK(f && !fseek(f,0,SEEK_END));
    long n=ftell(f); CHECK(n>0&&n<=65536&&n%4==0); rewind(f);
    std::vector<GLuint> b(n/4);
    CHECK(fread(b.data(),1,n,f)==size_t(n)&&!fclose(f)&&b[0]==0x07230203);
    glShaderBinary(1,&s,GL_SHADER_BINARY_FORMAT_SPIR_V_ARB,b.data(),n);CHECK(!glGetError());
    GLint v=0;glGetShaderiv(s,GL_SPIR_V_BINARY_ARB,&v);CHECK(v);
    glGetShaderiv(s,GL_COMPILE_STATUS,&v);CHECK(!v);
    return s;
}
static GLuint ready(GLenum type,const char* file,const char* kind,GLuint k) {
    GLuint s=module(type,file,kind),id=7;
    bool change=type!=GL_VERTEX_SHADER&&k!=3;
    spec(s,"main",change,change?&id:nullptr,change?&k:nullptr);
    GLint v=0;glGetShaderiv(s,GL_COMPILE_STATUS,&v);CHECK(v&&!glGetError());
    return s;
}
static GLuint program(GLuint a, GLuint b=0, bool good=true){
    GLuint p=glCreateProgram();glAttachShader(p,a);if(b)glAttachShader(p,b);
    glLinkProgram(p);GLint ok=-1;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    char msg[1024]={};glGetProgramInfoLog(p,sizeof msg,nullptr,msg);
    if(ok!=int(good)) fprintf(stderr,"unexpected link status %d: %s\n",ok,msg);
    CHECK(ok==int(good)&&!glGetError());return p;
}
static void negative(){
    GLuint id=99,v=1;
    for(int j:{0,1,2}){
        auto s=module(GL_FRAGMENT_SHADER,"tag.frag","1");
        if(j==2) spec(s,"main",0,nullptr,nullptr);
        CHECK(!glGetError());
        spec(s,j?"main":"missing",j==1,j==1?&id:nullptr,j==1?&v:nullptr);
        auto err=glGetError();printf("negative %d error=%x\n",j,err);
        CHECK(err==(j==2?GL_INVALID_OPERATION:GL_INVALID_VALUE));
        glDeleteShader(s);
    }
    auto vtx=glCreateShader(GL_VERTEX_SHADER);
    const char* src="#version 400 core\nvoid main(){gl_Position=vec4(0.0);}";
    glShaderSource(vtx,1,&src,nullptr);glCompileShader(vtx);
    GLint ok;glGetShaderiv(vtx,GL_COMPILE_STATUS,&ok);CHECK(ok);
    GLuint frag=ready(GL_FRAGMENT_SHADER,"tag.frag","strip",3);
    glDeleteProgram(program(vtx,frag,false));
    glDeleteProgram(program(frag,vtx,false));
    glDeleteShader(vtx);glDeleteShader(frag);
    CHECK(!glGetError());
    puts("NEGATIVE missing=1 id=1 duplicate=1 mixed=2");
}
int main(int argc,char**argv){
    setbuf(stdout,nullptr);CHECK(argc==2);
    bool ref=!strcmp(argv[1],"ref"),active=!strcmp(argv[1],"on"),gpu=!strcmp(argv[1],"gpu");
    CHECK(ref||active||gpu||!strcmp(argv[1],"off"));
    if(!gpu)CHECK(access("/dev/dri",F_OK)<0&&errno==ENOENT);
    auto mod=getenv("LD_PRELOAD");CHECK((ref||gpu)?!mod:mod&&strstr(mod,"libv3d_noop_drm_shim.so"));
    for(auto k:{"DISPLAY","WAYLAND_DISPLAY","LIBGL_ALWAYS_SOFTWARE","GALLIUM_DRIVER","MESA_EXTENSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_GL_VERSION_OVERRIDE","MESA_GLES_VERSION_OVERRIDE"}) CHECK(!getenv(k));
    auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);CHECK(d&&eglInitialize(d,nullptr,nullptr));
    CHECK(eglBindAPI(EGL_OPENGL_API));
    const EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,0,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    auto ctx=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);CHECK(ctx&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
    auto renderer=(const char*)glGetString(GL_RENDERER);
    auto version=(const char*)glGetString(GL_VERSION);
    auto lang=(const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    CHECK(renderer&&version&&lang);printf("CONTEXT %s %s %s\n",renderer,version,lang);
    if(ref)CHECK(!strncmp(renderer,"llvmpipe",8));
    else CHECK(!strcmp(renderer,"V3D 7.1.10.2")&&!strcmp(version,"4.0 (Core Profile) Mesa 27.0.0-devel (git-5040b58efe)")&&!strcmp(lang,"4.00"));
    GLint n=-1;glGetIntegerv(GL_NUM_SHADER_BINARY_FORMATS,&n);CHECK(!glGetError());
    bool enable=ref||active||gpu;
    CHECK(extension("GL_ARB_gl_spirv")==enable&&extension("GL_ARB_spirv_extensions")==enable&&n==int(enable));
    if(enable) {
        GLint f=0;glGetIntegerv(GL_SHADER_BINARY_FORMATS,&f);CHECK(f==GL_SHADER_BINARY_FORMAT_SPIR_V_ARB);
        spec=(PFNGLSPECIALIZESHADERARBPROC)eglGetProcAddress("glSpecializeShaderARB");CHECK(spec);
        glGetIntegerv(GL_NUM_SPIR_V_EXTENSIONS,&n);CHECK(n>0&&n<64);
        std::set<std::string> e;
        for(int i=0;i<n;i++){
            auto *name=(const char*)glGetStringi(GL_SPIR_V_EXTENSIONS,i);
            CHECK(name&&e.insert(name).second);printf("EXT %s\n",name);
        }
        CHECK(e.count("SPV_KHR_storage_buffer_storage_class")&& !glGetError());
        if(!ref)CHECK(!e.count("SPV_KHR_variable_pointers"));
        CHECK(!glGetStringi(GL_SPIR_V_EXTENSIONS,n)&&glGetError()==GL_INVALID_VALUE);
        if(!ref) negative();
        GLuint vao,fb,rb,buf;
        glGenVertexArrays(1,&vao);glBindVertexArray(vao);
        glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);
        glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8UI,4,4);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
        glViewport(0,0,4,4);glGenBuffers(1,&buf);
        unsigned nd=0,nc=0;
        for(auto kind:{"1","strip"})for(unsigned k:{3u,29u,3u}){
            printf("BEGIN format=%s constant=%u\n",kind,k);
            GLuint vs=ready(GL_VERTEX_SHADER,"tri.vert",kind,3),fs=ready(GL_FRAGMENT_SHADER,"tag.frag",kind,k);
            GLuint p=program(vs,fs);glUseProgram(p);glDrawArrays(GL_TRIANGLES,0,3);glFinish();CHECK(!glGetError());
            if(ref||gpu){
                unsigned char bytes[16][4]={};glReadPixels(0,0,4,4,GL_RGBA_INTEGER,GL_UNSIGNED_BYTE,bytes);
                for(unsigned j=0;j<16;j++)CHECK(bytes[j][0]==j%4&&bytes[j][1]==j/4&&bytes[j][2]==k&&bytes[j][3]==255);
            }
            glUseProgram(0);glDeleteProgram(p);glDeleteShader(fs);glDeleteShader(vs);nd++;
            auto cs=ready(GL_COMPUTE_SHADER,"spec.comp",kind,k);
            p=program(cs);glUseProgram(p);
            GLuint values[12];memset(values,0xa5,sizeof values);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER,buf);
            glBufferData(GL_SHADER_STORAGE_BUFFER,sizeof values,values,GL_DYNAMIC_READ);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buf);glDispatchCompute(1,1,1);
            glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);glFinish();CHECK(!glGetError());
            if(ref||gpu){
                glGetBufferSubData(GL_SHADER_STORAGE_BUFFER,0,sizeof values,values);
                for(unsigned j=0;j<12;j++)CHECK(values[j]==(j<8?(j+1)*k+5:0xa5a5a5a5u));
            }
            glUseProgram(0);glDeleteProgram(p);glDeleteShader(cs);nc++;
        }
        glDeleteBuffers(1,&buf);glDeleteFramebuffers(1,&fb);glDeleteRenderbuffers(1,&rb);glDeleteVertexArrays(1,&vao);
        CHECK(nd==6&&nc==6);printf("EXEC draws=%u dispatches=%u pixels=%u data=%u guards=%u\n",nd,nc,(ref||gpu)?96:0,(ref||gpu)?48:0,(ref||gpu)?24:0);
    }
    CHECK(!glGetError()&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    CHECK(eglDestroyContext(d,ctx)&&eglTerminate(d));
    printf("PASS mode=%s hardware=0\n",argv[1]);
}
