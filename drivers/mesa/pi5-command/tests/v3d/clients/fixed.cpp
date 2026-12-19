// SPDX-License-Identifier: MIT
// Native ES 3.1 conformance probes for fixed-size dispatch. No API overrides.
#include <cstdint>
#include <string>
#include <vector>
#include <set>
#include <cstddef>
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

struct Shape {unsigned x,y,z;};
constexpr Shape regular[]={{1,1,1},{7,3,3},{8,8,1},{13,5,1},{9,9,1},{8,4,4},
    {3,5,17},{16,16,1},{256,1,1},{1,1,256},{8,8,4},{13,5,1}};
constexpr Shape large[]={{257,1,1},{17,17,1},{1,512,1},{16,8,4},{32,24,1},
    {31,33,1},{32,32,1},{1024,1,1},{1,1024,1},{8,8,16},{2,2,256},{257,1,1}};
static std::string layout(Shape d) {
    return "layout(local_size_x="+std::to_string(d.x)+",local_size_y="+std::to_string(d.y)+
        ",local_size_z="+std::to_string(d.z)+") in;\n";
}
static constexpr auto pre="#version 310 es\nprecision highp int;\n";
static constexpr auto body=R"(
const uint count = gl_WorkGroupSize.x*gl_WorkGroupSize.y*gl_WorkGroupSize.z;
shared uint tile[count];
struct Row {uvec4 localID; uvec4 globalID; uvec4 group; uvec4 dims;};
layout(std430,binding=0) buffer Out { uint calls; uint errors; uint spare0; uint spare1; Row rows[]; };
uniform uint tag;
void main(){
    uint i=gl_LocalInvocationIndex, g=gl_WorkGroupID.x+2u*(gl_WorkGroupID.y+3u*gl_WorkGroupID.z);
    uint addr=min(i,count-1u);
    tile[addr]=tag+g*2048u+i;
    barrier();
    uint mirror=tile[count-1u-addr];
    // A second exchange forces an ordering point before reusing the storage.
    barrier();
    tile[addr]=mirror^0x51924u;
    barrier();
    uint next=tile[(addr+1u)%count];
    if(i>=count || g>=12u){atomicAdd(errors,1u);return;}
    uint row=g*count+i;
    atomicAdd(calls,1u);
    atomicAdd(rows[row].dims.w,1u);
    rows[row].localID=uvec4(gl_LocalInvocationID,i);
    rows[row].globalID=uvec4(gl_GlobalInvocationID,mirror);
    rows[row].group=uvec4(gl_WorkGroupID,next);
    rows[row].dims.xyz=gl_NumWorkGroups;
})";
using Row=std::array<unsigned,16>;
static_assert(sizeof(Row)==64);
static uint64_t digest=14695981039346656037ULL;
static unsigned tested=0,dispatches=0;
static void dispatch(Shape s,GLuint result,GLuint indirect){
    unsigned n=s.x*s.y*s.z;
    std::string src=layout(s)+body;
    GLuint p=linkProgram(pre,{{GL_COMPUTE_SHADER,src.c_str()}});
    glUseProgram(p);GLint dims[3]={};glGetProgramiv(p,GL_COMPUTE_WORK_GROUP_SIZE,dims);
    check(dims[0]==int(s.x)&&dims[1]==int(s.y)&&dims[2]==int(s.z),"logical group query");
    GLint u=glGetUniformLocation(p,"tag");check(u>=0,"tag");
    const unsigned bytes=16+12*n*sizeof(Row)+64;
    std::vector<unsigned> initial(bytes/4,0);
    std::fill(initial.end()-16,initial.end(),0xdeadc0deu);
    for(unsigned mode=0;mode<2;mode++){
        unsigned tag=++dispatches*100000u;
        glUniform1ui(u,tag);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER,result);
        glBufferData(GL_SHADER_STORAGE_BUFFER,bytes,initial.data(),GL_DYNAMIC_READ);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,result);
        glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER,indirect);
        check(glGetError()==GL_NO_ERROR,"setup");
        if(mode)glDispatchComputeIndirect(4);
        else glDispatchCompute(2,3,2);
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT|GL_SHADER_STORAGE_BARRIER_BIT);
        check(glGetError()==GL_NO_ERROR,"dispatch");
        auto ptr=static_cast<const unsigned*>(glMapBufferRange(GL_SHADER_STORAGE_BUFFER,0,bytes,GL_MAP_READ_BIT));
        check(ptr&&ptr[0]==n*12&&!ptr[1]&&!ptr[2]&&!ptr[3],"dispatch counts");
        check(std::equal(initial.end()-16,initial.end(),ptr+bytes/4-16),"overrun");
        for(unsigned g=0;g<12;g++)for(unsigned i=0;i<n;i++){
            unsigned gx=g%2,gy=g/2%3,gz=g/6;
            unsigned x=i%s.x,y=(i/s.x)%s.y,z=i/(s.x*s.y);
            unsigned base=tag+g*2048;
            Row expected={x,y,z,i,gx*s.x+x,gy*s.y+y,gz*s.z+z,base+n-1-i,
                          gx,gy,gz,(base+n-1-((i+1)%n))^0x51924u,2,3,2,1};
#ifdef BAD_EXPECTATION
            expected[7]^=1;
#endif
            auto actual=ptr+4+16*(g*n+i);
            for(unsigned k=0;k<16;k++){
                if(actual[k]!=expected[k]){
                    fprintf(stderr,"shape=%u,%u,%u mode=%u group=%u local=%u field=%u got=%u expected=%u\n",
                        s.x,s.y,s.z,mode,g,i,k,actual[k],expected[k]);std::exit(2);
                }
                digest=(digest^actual[k])*1099511628211ULL;
            }
            tested++;
        }
        check(glUnmapBuffer(GL_SHADER_STORAGE_BUFFER)&&glGetError()==GL_NO_ERROR,"read");
    }
    glUseProgram(0);glDeleteProgram(p);
    printf("shape=%ux%ux%u direct=1 indirect=1 checked=%u digest=%016llx\n",
           s.x,s.y,s.z,24*n,(unsigned long long)digest);
}
static void invalid(Shape s){
    auto code=layout(s)+"void main(){}";
    auto cs=glCreateShader(GL_COMPUTE_SHADER);const char* parts[]={pre,code.c_str()};
    glShaderSource(cs,2,parts,nullptr);glCompileShader(cs);
    GLint ok=0;glGetShaderiv(cs,GL_COMPILE_STATUS,&ok);
    if(ok){
        auto p=glCreateProgram();glAttachShader(p,cs);glLinkProgram(p);
        glGetProgramiv(p,GL_LINK_STATUS,&ok);glDeleteProgram(p);
    }
    glDeleteShader(cs);check(!ok&&!glGetError(),"unsupported layout accepted");
    printf("rejected=%u,%u,%u\n",s.x,s.y,s.z);
}
static void run(bool ref){
    GLint max=0,limit[3]={},count=0;
    glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS,&max);
    glGetIntegerv(GL_NUM_EXTENSIONS,&count);
    for(unsigned a=0;a<3;a++)glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE,a,&limit[a]);
    std::set<std::string> exts;
    for(GLint i=0;i<count;i++)exts.emplace((const char*)glGetStringi(GL_EXTENSIONS,i));
    uint64_t h=14695981039346656037ULL;
    for(auto &s:exts)for(unsigned char ch:s+'\n')h=(h^ch)*1099511628211ULL;
    printf("limits=%d,%d,%d total=%d extensions=%d signature=%016llx\n",limit[0],limit[1],limit[2],max,count,(unsigned long long)h);
    check(glGetError()==GL_NO_ERROR&&max>=256&&count>0,"capabilities");
#ifdef TRIAL_LARGE
    constexpr int expected=1024;
#else
    constexpr int expected=256;
#endif
    if(!ref)check(max==expected&&limit[0]==max&&limit[1]==max&&limit[2]==256&&
                  !exts.count("GL_ARB_compute_variable_group_size"),"unreviewed limits");
    GLuint result,indirect;glGenBuffers(1,&result);glGenBuffers(1,&indirect);
    glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER,indirect);
    unsigned args[]={0,2,3,2};glBufferData(GL_DISPATCH_INDIRECT_BUFFER,sizeof args,args,GL_STATIC_DRAW);
    for(auto s:regular)dispatch(s,result,indirect);
    printf("REGULAR_PASS dispatches=%u rows=%u digest=%016llx\n",dispatches,tested,(unsigned long long)digest);
    if(expected==1024){
        check(max>=1024,"missing logical capacity");
        for(auto s:large)dispatch(s,result,indirect);
    }
    invalid({unsigned(limit[0]+1),1,1});invalid({1,1,unsigned(limit[2]+1)});
    invalid({unsigned(max/2+1),2,1});invalid({0,1,1});
    glDeleteBuffers(1,&indirect);glDeleteBuffers(1,&result);check(glGetError()==GL_NO_ERROR,"cleanup");
    printf("FIXED_PASS dispatches=%u rows=%u checks=%u rejects=4 digest=%016llx\n",
           dispatches,tested,tested*16,(unsigned long long)digest);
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
        run(reference);
        check(glXMakeCurrent(d,None,nullptr),"release");
        glXDestroyPbuffer(d,surface);glXDestroyContext(d,ctx);
    }
    XFree(cfg);XCloseDisplay(d);return 0;
}
