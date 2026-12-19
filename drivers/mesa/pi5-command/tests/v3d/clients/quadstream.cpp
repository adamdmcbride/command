// SPDX-License-Identifier: MIT
// A bounded Poly layout test using real ES 3.1 dispatch and an indexed draw.
#include <cstdint>
#include <vector>
#include <string>
#include <limits>
#include "poly_layout.hpp"
#include "poly/tessellator.h"
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glx.h>
#include <GL/glxext.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>
using Pixel=std::array<unsigned char,4>;
using Image=std::array<Pixel,64*64>;
using Stage=std::pair<GLenum,const char*>;
static void check(bool pass,const char* msg){
    if(!pass){fprintf(stderr,"failed %s\n",msg);std::exit(1);}
}
static GLuint linkProgram(const char* pre,std::initializer_list<Stage> stages){
    auto p=glCreateProgram();
    GLint ok=0;char msg[2048]{};
    for(auto [type,body]:stages){
        const char* parts[]={pre,body};
        auto sh=glCreateShader(type);
        glShaderSource(sh,2,parts,nullptr);glCompileShader(sh);
        glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
        if(!ok){glGetShaderInfoLog(sh,sizeof msg,nullptr,msg);check(false,msg);}
        glAttachShader(p,sh);glDeleteShader(sh);
    }
    glLinkProgram(p);glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){glGetProgramInfoLog(p,sizeof msg,nullptr,msg);check(false,msg);}
    return p;
}

constexpr unsigned stride=POLY_TES_PATCH_ID_STRIDE;
static_assert(stride==8192);
constexpr uint64_t mask=VARYING_BIT_POS | VARYING_BIT_VAR(0);
static constexpr auto pre="#version 310 es\nprecision highp float;precision highp int;\n";
static constexpr auto tcs=R"(
layout(local_size_x=32) in;
layout(std430,binding=0) coherent buffer P {uint data[];};
uniform uvec4 levels;
void main() {
    uint patchID=gl_WorkGroupID.x+gl_WorkGroupID.y*2u;
    uint b=patchID*STRIDE;
    uint i=gl_LocalInvocationIndex;
    uint n=levels[patchID];
    if(i<6u)data[b+i]=n;
    for(uint j=0u;j<4u;j++){
        data[b+POS+i*8u+j]=patchID*1024u+i*4u+j;
        data[b+VAR+i*8u+j]=n*1024u+i*4u+j;
    }
    memoryBarrierBuffer();
    barrier();
    // The first four lanes consume values from lanes 28..31 on another QPU.
    if(i<4u)data[b+META+i]=data[b+POS+(31u-i)*8u]+data[b+VAR+(31u-i)*8u+3u];
})";
static constexpr auto gen=R"(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer P {uint data[];};
layout(std430,binding=1) writeonly buffer V {uvec4 verts[];};
layout(std430,binding=2) writeonly buffer E {uint indices[];};
layout(std430,binding=3) writeonly buffer D {uint count,instances,first,base,pad;};
void main(){
    uint id=gl_WorkGroupID.x+2u*gl_WorkGroupID.y;
    uint b=id*STRIDE,n=data[b];
    uint i=gl_LocalInvocationIndex,offset=0u,total=0u;
    for(uint p=0u;p<4u;p++){
        uint level=data[p*STRIDE];
        if(p<id)offset+=6u*level*level;
        total+=6u*level*level;
    }
    if(id==0u&&i==0u){count=total;instances=1u;first=0u;base=0u;pad=0u;}
    if(n==0u||n>64u)return;
    uint vbase=id*BIAS;
    for(uint v=i;v<(n+1u)*(n+1u);v+=64u){
        uvec2 uv=uvec2(v%(n+1u),v/(n+1u));
        verts[vbase+v]=uvec4((uv*65536u+n/2u)/n,id,data[b+META+v%4u]);
    }
    for(uint f=i;f<n*n;f+=64u){
        uint low=vbase+f+f/n,hi=low+n+1u,k=offset+6u*f;
        indices[k]=low;indices[k+1u]=low+1u;indices[k+2u]=hi+1u;
        indices[k+3u]=low;indices[k+4u]=hi+1u;indices[k+5u]=hi;
    }
})";
constexpr auto vs=R"(
layout(location=0) in uvec4 recordIn;
out highp vec3 color;
void main(){
    uint id=uint(gl_VertexID)/BIAS;
    vec2 uv=vec2(recordIn.xy)/65536.0;
    gl_Position=vec4(uv+vec2(float(id%2u),float(id/2u))-1.,0.,1.);
    color=vec3(uv,recordIn.z==id?(float(id)+1.0)*0.25:0.0);
})";
constexpr auto fs=R"(
in highp vec3 color;
layout(location=0) out highp vec4 outColor;
void main(){outColor=vec4(color,1.0);}
)";
template<class F>
static void inspect(GLuint bo,unsigned words,F checkValues) {
    glBindBuffer(GL_COPY_READ_BUFFER,bo);
    auto v=static_cast<const unsigned*>(glMapBufferRange(GL_COPY_READ_BUFFER,0,4*words,GL_MAP_READ_BIT));
    check(v&&!glGetError(),"buffer map");checkValues(v);
    check(glUnmapBuffer(GL_COPY_READ_BUFFER)&&!glGetError(),"buffer unmap");
}
static void run(bool,bool){
    auto slot=[](unsigned v,gl_varying_slot loc){return poly_tcs_out_offs_el(v,loc,1,mask);};
    const unsigned size=poly_tcs_out_stride_el(1,32,mask);
    check(size==266&&slot(0,VARYING_SLOT_TESS_LEVEL_INNER)==4&&slot(0,VARYING_SLOT_TESS_LEVEL_OUTER)==0,"poly layout");
    const std::string head=std::string(pre)+"const uint STRIDE="+std::to_string(size)+"u, BIAS="+std::to_string(stride)+
        "u, POS="+std::to_string(slot(0,VARYING_SLOT_POS))+"u, VAR="+std::to_string(slot(0,VARYING_SLOT_VAR0))+
        "u, META="+std::to_string(slot(0,VARYING_SLOT_PATCH0))+"u;\n";
    GLuint control=linkProgram(head.c_str(),{{GL_COMPUTE_SHADER,tcs}});
    GLuint mesh=linkProgram(head.c_str(),{{GL_COMPUTE_SHADER,gen}});
    GLuint raster=linkProgram(head.c_str(),{{GL_VERTEX_SHADER,vs},{GL_FRAGMENT_SHADER,fs}});
    unsigned words[]={size*4,4*stride*4,4*64*64*6,5};GLuint buf[4]={};
    GLuint fb,rb,vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenBuffers(4,buf);
    for(unsigned j=0;j<4;j++){
        glBindBuffer(GL_SHADER_STORAGE_BUFFER,buf[j]);
        glBufferData(GL_SHADER_STORAGE_BUFFER,4*words[j],nullptr,GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,j,buf[j]);
    }
    glBindBuffer(GL_ARRAY_BUFFER,buf[1]);glEnableVertexAttribArray(0);
    glVertexAttribIPointer(0,4,GL_UNSIGNED_INT,16,nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buf[2]);glBindBuffer(GL_DRAW_INDIRECT_BUFFER,buf[3]);
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenRenderbuffers(1,&rb);
    glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"FBO");
    glViewport(0,0,64,64);glDisable(GL_DITHER);glEnable(GL_CULL_FACE);glCullFace(GL_BACK);
    glClearColor(0,0,0,1);check(!glGetError(),"init");
    using Levels=std::array<unsigned,4>;
    unsigned cases=0,patches=0,culls=0,coords=0,indices=0;
    for(Levels levels:{Levels{0,0,0,0},Levels{1,2,3,4},Levels{0,5,0,9},Levels{15,16,17,31},Levels{64,63,32,1},Levels{4,0,2,0},Levels{64,64,64,64},Levels{1,2,3,4}}){
        glUseProgram(control);auto loc=glGetUniformLocation(control,"levels");check(loc>=0,"levels");
        glUniform4uiv(loc,1,levels.data());glDispatchCompute(2,2,1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
        glUseProgram(mesh);glDispatchCompute(2,2,1);
        glMemoryBarrier(GL_COMMAND_BARRIER_BIT|GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT|GL_ELEMENT_ARRAY_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
        check(!glGetError(),"compute");unsigned count=0;
        for(auto n:levels)count+=6*n*n;
        inspect(buf[3],5,[&](auto v){check(v[0]==count&&v[1]==1&&!v[2]&&!v[3]&&!v[4],"indirect");});
        auto meta=[](unsigned id,unsigned n,unsigned lane){return (id+n)*1024+8*(31-lane)+3;};
        inspect(buf[0],words[0],[&](auto v){
            for(unsigned id=0;id<4;id++){
                auto p=v+size*id;auto n=levels[id];++patches;if(!n)++culls;
                for(unsigned k=0;k<6;k++)check(p[k]==n,"level output");
                for(unsigned k=0;k<4;k++)check(p[6+k]==meta(id,n,k),"control barrier");
                for(unsigned i=0;i<32;i++)for(unsigned j=0;j<4;j++){
                    check(p[slot(i,VARYING_SLOT_POS)+j]==id*1024+i*4+j,"position slot");
                    check(p[slot(i,VARYING_SLOT_VAR0)+j]==n*1024+i*4+j,"varying slot");
                }
            }
        });
        inspect(buf[1],words[1],[&](auto v){
            for(unsigned id=0;id<4;id++){
                auto n=levels[id];if(!n)continue;
                for(unsigned y=0;y<=n;y++)for(unsigned x=0;x<=n;x++){
                    unsigned i=y*(n+1)+x;
                    auto p=v+4*(id*stride+i);
                    check(p[0]==std::lround(x*65536.0/n)&&p[1]==std::lround(y*65536.0/n)&&
                        p[2]==id&&p[3]==meta(id,n,i%4),"Q16 vertex");coords+=2;
                }
            }
        });
        if(count)inspect(buf[2],count,[&](auto v){
            unsigned k=0;
            for(unsigned id=0;id<4;id++){
                auto n=levels[id];
                for(unsigned y=0;y<n;y++)for(unsigned x=0;x<n;x++){
                    auto lo=id*stride+y*(n+1)+x;
                    for(auto want:{lo,lo+1,lo+n+2,lo,lo+n+2,lo+n+1})check(v[k++]==want,"index");
                }
            }
            check(k==count,"indices");indices+=k;
        });
        glClear(GL_COLOR_BUFFER_BIT);glUseProgram(raster);glDrawElementsIndirect(GL_TRIANGLES,GL_UNSIGNED_INT,nullptr);
        Image img{};glReadPixels(0,0,64,64,GL_RGBA,GL_UNSIGNED_BYTE,img.data());check(!glGetError(),"render");
        for(int y=0;y<64;y++)for(int x=0;x<64;x++){
            auto pixel=img[64*y+x];int id=x/32+2*(y/32);
            auto channel=[&](int pos){return levels[id]?int(std::lround(((pos%32)+.5)*255/32)):0;};
            int blue=levels[id]?int(std::lround((id+1)*255./4)):0;
            check(std::abs(pixel[0]-channel(x))<=1&&std::abs(pixel[1]-channel(y))<=1&&
                  std::abs(pixel[2]-blue)<=1&&pixel[3]==255,"pixel");
        }
        printf("case=%u levels=%u,%u,%u,%u indices=%u pixels=4096\n",++cases,levels[0],levels[1],levels[2],levels[3],count);
    }
    glUseProgram(0);glDeleteProgram(control);glDeleteProgram(mesh);glDeleteProgram(raster);
    glDeleteBuffers(4,buf);glDeleteVertexArrays(1,&vao);glDeleteRenderbuffers(1,&rb);glDeleteFramebuffers(1,&fb);
    check(!glGetError(),"cleanup");
    printf("POLY_PASS cases=%u patches=%u culls=%u controls=%u coordinates=%u indices=%u pixels=%u\n",
        cases,patches,culls,size*patches,coords,indices,cases*4096);
}
int main(int argc,char**){
    if(argc!=1)return 64;
    setvbuf(stdout,nullptr,_IOLBF,0);
    for(auto k:{"MESA_GL_VERSION_OVERRIDE","MESA_GLES_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LD_PRELOAD","LIBGL_ALWAYS_SOFTWARE","MESA_LOADER_DRIVER_OVERRIDE","GALLIUM_DRIVER"})
        if(getenv(k))return 64;
#ifdef REFERENCE_ONLY
    constexpr bool reference=true;
#else
    constexpr bool reference=false;
#endif
    auto d=XOpenDisplay(nullptr);check(d,"display");
    int attr[]={GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_DRAWABLE_TYPE,GLX_PBUFFER_BIT,None},n=0;
    auto cfg=glXChooseFBConfig(d,DefaultScreen(d),attr,&n);check(cfg&&n,"config");
    auto make=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
    check(make,"proc");
    for(bool es:{true}){
        if(!es&&!reference)continue;
        int args[]={GLX_CONTEXT_MAJOR_VERSION_ARB,es?3:4,GLX_CONTEXT_MINOR_VERSION_ARB,es?1:3,GLX_CONTEXT_PROFILE_MASK_ARB,es?GLX_CONTEXT_ES2_PROFILE_BIT_EXT:GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
        auto ctx=make(d,cfg[0],nullptr,True,args);
        int size[]={GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
        auto surface=glXCreatePbuffer(d,cfg[0],size);
        check(ctx&&surface&&glXMakeCurrent(d,surface,ctx)&&glXIsDirect(d,ctx),"direct context");
        auto renderer=(const char*)glGetString(GL_RENDERER),version=(const char*)glGetString(GL_VERSION);
        printf("renderer=%s version=%s\n",renderer,version);
        if(!renderer||!version||strncmp(renderer,reference?"llvmpipe":"V3D ",reference?8:4)||(es!=(strncmp(version,"OpenGL ES ",10)==0)))return 70;
        if(!reference&&(strcmp(renderer,"V3D 7.1.10.2")||strncmp(version,"OpenGL ES 3.1 ",14)))return 71;
        run(es,reference);
        check(glXMakeCurrent(d,None,nullptr),"release");
        glXDestroyPbuffer(d,surface);glXDestroyContext(d,ctx);
    }
    XFree(cfg);XCloseDisplay(d);return 0;
}
