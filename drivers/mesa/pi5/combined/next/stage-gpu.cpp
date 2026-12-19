// SPDX-License-Identifier: MIT
// GPU variant of Codex patchio46 ss1.in/stage.cpp: the REFERENCE path (pixel checks) on the real V3D.
#define REFERENCE 1
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include "device.hpp"
#include <string>
#include <cstdint>
#include <cerrno>
#include <array>
#include <cmath>
#include <limits>
#include <fcntl.h>
#include <sys/syscall.h>

#define CHECK(x) do{if(!(x)){fprintf(stderr,"REFUSED line=%d expr=%s gl=%x egl=%x\n",__LINE__,#x,glGetError(),eglGetError());std::exit(2);}}while(false)
using Word=uint32_t;
using Pixel=std::array<Word,4>;


using std::string;
#include <algorithm>
#include <cstring>
#include <cstdio>
using Order=std::array<int,3>;
using std::to_string;
static unsigned draws,pixels,wrong,refusals,failed;
static bool build(GLuint p,GLenum stage,const string& text,bool refuse){
    GLuint s=glCreateShader(stage);
    const char* ptr=text.c_str();
    glShaderSource(s,1,&ptr,nullptr);
    glCompileShader(s);
    GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){
        char msg[1024]{};
        glGetShaderInfoLog(s,sizeof msg,nullptr,msg);
        if(refuse) CHECK(strstr(msg,"GL_ARB_enhanced_layouts"));
        else fprintf(stderr,"STAGE %x %s\n",stage,msg);
    }
    if(ok)glAttachShader(p,s);
    glDeleteShader(s);
    return ok;
}
static void run(unsigned width,bool dynamic){
    const string header="#version 400 core\n#extension GL_ARB_arrays_of_arrays : require\n#extension GL_ARB_separate_shader_objects : require\n";
    const string kind=width==0?"uvec2":width==1?"double":"dvec"+to_string(width);
    const string decl=" "+kind+" values[][3]; uniform int key;\n";
    string cs=header+"layout(vertices=3) out; layout(location=1) out"+decl;
    string es=header+"layout(triangles,equal_spacing,ccw) in; flat out uvec4 result; layout(location=1) in"+decl;
    const int n=width?int(width):1;
    cs+="void main(){ gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;"
        "if(gl_InvocationID==0){gl_TessLevelOuter[0]=1.;gl_TessLevelOuter[1]=1.;gl_TessLevelOuter[2]=1.;gl_TessLevelInner[0]=1.;}\n";
    for(int j=0;j<3;++j){
        const string idx=dynamic?"((key+"+to_string(j)+")%3)":to_string(j);
        cs+=" {uint a=uint(1000+100*gl_InvocationID+10*"+idx+");values[gl_InvocationID]["+idx+"]="+kind+"(";
        for(int i=0;i<n;i++){
            string pair="uvec2(a+"+to_string(i)+"u,0x3ff00000u+a+"+to_string(i)+"u)";
            if(i)cs+=",";
            cs+=width?"packDouble2x32("+pair+")":pair;
        }
        cs+=");}\n";
    }
    cs+="}\n";
    const string element="values[key%3][(key/3)%3]";
    const string lane=width>=2?"[(key/9)%"+to_string(width)+"]":"";
    string data=width?"unpackDouble2x32("+element+lane+")":element;
    es+="void main(){result=uvec4("+data+",uint(key),937u);"
        "gl_Position=gl_TessCoord.x*gl_in[0].gl_Position+gl_TessCoord.y*gl_in[1].gl_Position+gl_TessCoord.z*gl_in[2].gl_Position;}\n";
    string vs=header+"void main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0.,1.);}";
    string fs=header+"flat in uvec4 result;layout(location=0)out uvec4 color;void main(){color=result;}";
    auto p=glCreateProgram(); CHECK(p);
    fprintf(stderr,"DP_START %u %u\n",width,unsigned(dynamic));
    CHECK(build(p,GL_TESS_CONTROL_SHADER,cs,false)&&build(p,GL_TESS_EVALUATION_SHADER,es,false));
    CHECK(build(p,GL_VERTEX_SHADER,vs,false)&&build(p,GL_FRAGMENT_SHADER,fs,false));
    glLinkProgram(p);
    GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){ char msg[1024]{};glGetProgramInfoLog(p,sizeof msg,nullptr,msg);fprintf(stderr,"LINK %s\n",msg);++failed;glDeleteProgram(p);return;}
    glUseProgram(p); GLint key=glGetUniformLocation(p,"key");CHECK(key>=0);
    printf("PROGRAM %u %u %d\n",width,unsigned(dynamic),9*n);
    for(unsigned i=0;i<unsigned(9*n);i++){
        glUniform1i(key,i);
        const unsigned blank[4]={};
        glClearBufferuiv(GL_COLOR,0,blank);
        glDrawArrays(GL_PATCHES,0,3);glFinish();CHECK(!glGetError());++draws;
#ifdef REFERENCE
        Pixel pixel{};
        glReadPixels(0,0,1,1,GL_RGBA_INTEGER,GL_UNSIGNED_INT,pixel.data());
        CHECK(!glGetError());
        printf("PIXEL %u %u %u %u %u\n",draws,pixel[0],pixel[1],pixel[2],pixel[3]);
        unsigned a=1000+100*(i%3)+10*((i/3)%3)+i/9;
        Pixel expect={a,0x3ff00000u+a,i,937u};
        ++pixels;wrong+=pixel!=expect;
#endif
    }
    glUseProgram(0);glDeleteProgram(p);
}
static void clip(unsigned width) {
    const string header="#version 400 core\n#extension GL_ARB_separate_shader_objects : require\n";
    const string block=" gl_PerVertex { vec4 gl_Position; float gl_ClipDistance["+to_string(width)+"]; } ";
    string cs=header+"layout(vertices=3) out; in gl_PerVertex { vec4 gl_Position; } gl_in[]; out"+block+"gl_out[]; layout(location=2) out float witness[];\n";
    string es=header+"layout(triangles,equal_spacing,ccw) in; in"+block+"gl_in[]; layout(location=2) in float witness[]; out gl_PerVertex { vec4 gl_Position; }; uniform int key; flat out uvec4 result;\n";
    cs+="void main(){gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;"
        "if(gl_InvocationID==0){gl_TessLevelOuter[0]=1.;gl_TessLevelOuter[1]=1.;gl_TessLevelOuter[2]=1.;gl_TessLevelInner[0]=1.;}"
        "witness[gl_InvocationID]=float(601+gl_InvocationID);\n";
    for(unsigned j=0;j<width;++j)
        cs+="gl_out[gl_InvocationID].gl_ClipDistance["+to_string(j)+"]=float("+to_string(100+j)+"+10*gl_InvocationID);\n";
    cs+="}\n";
    es+="void main(){int v=key%3;int k=key/3;float d=0.0;\n";
    for(unsigned j=0;j<width;++j)
        es+="if(k=="+to_string(j)+")d=gl_in[v].gl_ClipDistance["+to_string(j)+"];\n";
    es+="result=uvec4(uint(d),uint(witness[v]),uint(key),937u);"
        "gl_Position=gl_TessCoord.x*gl_in[0].gl_Position+gl_TessCoord.y*gl_in[1].gl_Position+gl_TessCoord.z*gl_in[2].gl_Position;}\n";
    string vs=header+"out gl_PerVertex { vec4 gl_Position; }; void main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0.,1.);}";
    string fs=header+"flat in uvec4 result;layout(location=0)out uvec4 color;void main(){color=result;}";
    fprintf(stderr,"DP_CLIP %u\n",width);
    auto linkPair=[](GLenum first,const string& code,GLenum second,const string& next){
        auto p=glCreateProgram(); CHECK(p);
        glProgramParameteri(p,GL_PROGRAM_SEPARABLE,GL_TRUE);
        CHECK(build(p,first,code,false)&&build(p,second,next,false));
        glLinkProgram(p);
        GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);
        if(!ok){ char msg[1024]{};glGetProgramInfoLog(p,sizeof msg,nullptr,msg);fprintf(stderr,"LINK %s\n",msg); }
        CHECK(ok);
        return p;
    };
    GLuint producer=linkPair(GL_VERTEX_SHADER,vs,GL_TESS_CONTROL_SHADER,cs);
    GLuint consumer=linkPair(GL_TESS_EVALUATION_SHADER,es,GL_FRAGMENT_SHADER,fs);
    GLuint pipeline=0;
    glGenProgramPipelines(1,&pipeline); CHECK(pipeline);
    glBindProgramPipeline(pipeline);
    glUseProgramStages(pipeline,GL_VERTEX_SHADER_BIT|GL_TESS_CONTROL_SHADER_BIT,producer);
    glUseProgramStages(pipeline,GL_TESS_EVALUATION_SHADER_BIT|GL_FRAGMENT_SHADER_BIT,consumer);
    glValidateProgramPipeline(pipeline);
    GLint valid=0;
    glGetProgramPipelineiv(pipeline,GL_VALIDATE_STATUS,&valid);
    if(!valid){ char msg[1024]{};glGetProgramPipelineInfoLog(pipeline,sizeof msg,nullptr,msg);fprintf(stderr,"LINK validation %s\n",msg); }
    CHECK(valid && !glGetError());
    GLint key=glGetUniformLocation(consumer,"key");CHECK(key>=0);
    printf("CLIP %u %u\n",width,3*width);
    for(unsigned i=0;i<3*width;i++){
        glProgramUniform1i(consumer,key,i);
        const unsigned blank[4]={};
        glClearBufferuiv(GL_COLOR,0,blank);
        glDrawArrays(GL_PATCHES,0,3);glFinish();CHECK(!glGetError());++draws;
#ifdef REFERENCE
        Pixel pixel{};
        glReadPixels(0,0,1,1,GL_RGBA_INTEGER,GL_UNSIGNED_INT,pixel.data());
        CHECK(!glGetError());
        printf("PIXEL %u %u %u %u %u\n",draws,pixel[0],pixel[1],pixel[2],pixel[3]);
        unsigned a=100+10*(i%3)+i/3;
        Pixel expect={a,601u+i%3,i,937u};
        ++pixels;wrong+=pixel!=expect;
#endif
    }
    glBindProgramPipeline(0);
    glDeleteProgramPipelines(1,&pipeline);
    glDeleteProgram(producer);glDeleteProgram(consumer);
    CHECK(!glGetError());
}
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);

#ifdef REFERENCE
    for(auto k:{"DISPLAY","WAYLAND_DISPLAY","LD_PRELOAD","GALLIUM_DRIVER","MESA_LOADER_DRIVER_OVERRIDE",
                "MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LIBGL_ALWAYS_SOFTWARE"})
        CHECK(!getenv(k));
    auto d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
    CHECK(d&&eglInitialize(d,nullptr,nullptr));
#else
    auto d=headless_v3d::initialize();
#endif
    CHECK(eglBindAPI(EGL_OPENGL_API));
    EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,0,EGL_CONTEXT_OPENGL_PROFILE_MASK,
                EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    auto c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);
    CHECK(c&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c));
    auto str=[](GLenum e){auto p=(const char*)glGetString(e);CHECK(p);return p;};
    auto r=str(GL_RENDERER),v=str(GL_VERSION),l=str(GL_SHADING_LANGUAGE_VERSION);
    printf("CONTEXT %s %s GLSL %s\n",r,v,l);
#ifdef REFERENCE
    CHECK(!strcmp(r,"V3D 7.1.10.2")&&!strcmp(l,"4.00"));
#else
    CHECK(!strcmp(r,"V3D 7.1.10.2")&&!strcmp(l,"4.00"));
    CHECK(!strcmp(v,"4.0 (Core Profile) Mesa 27.0.0-devel (git-5040b58efe)"));
#endif

    GLuint vao=0,fb=0,rb=0;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA32UI,1,1);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glViewport(0,0,1,1);glPatchParameteri(GL_PATCH_VERTICES,3);
    for(unsigned width=0;width<=4;width++)for(bool dynamic:{false,true})run(width,dynamic);
    for(unsigned n:{1u,4u,5u,8u})clip(n);
    glDeleteFramebuffers(1,&fb);glDeleteRenderbuffers(1,&rb);glDeleteVertexArrays(1,&vao);
    CHECK(!glGetError()&&eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    CHECK(eglDestroyContext(d,c)&&eglTerminate(d));
    printf("END draws=%u pixels=%u wrong=%u refused=%u failed=%u hardware=0\n",draws,pixels,wrong,refusals,failed);
}
