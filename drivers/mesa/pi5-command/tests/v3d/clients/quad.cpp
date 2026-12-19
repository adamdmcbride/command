// Equal-spaced uniform quad patch. GL ES 3.1 compute emits the UV stream
// and indirect draw count. Cross-check against real TCS/TES where supported.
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
constexpr auto compute=R"(
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) writeonly buffer Mesh {vec2 points[];};
layout(std430,binding=1) writeonly buffer Args {uint count,instances,first,reserved;};
uniform float level;
void main(){
    uvec2 cell=gl_GlobalInvocationID.xy;
    uint n=level>0.?uint(ceil(clamp(level,1.,64.))):0u;
    if(all(equal(cell,uvec2(0)))){
        count=6u*n*n;instances=1u;first=0u;reserved=0u;
    }
    if(any(greaterThanEqual(cell,uvec2(n))))return;
    uint start=6u*(cell.y*n+cell.x);
    vec2 lo=vec2(cell)/float(n),hi=vec2(cell+uvec2(1))/float(n);
    points[start]=lo;points[start+1u]=vec2(hi.x,lo.y);points[start+2u]=hi;
    points[start+3u]=lo;points[start+4u]=hi;points[start+5u]=vec2(lo.x,hi.y);
})";
constexpr auto vertex=R"(
layout(location=0) in vec2 uv;
out vec2 shade;
void main(){gl_Position=vec4(uv*2.0-1.0,0,1);shade=uv*uv;}
)";
constexpr auto frag=R"(
in vec2 shade;
layout(location=0) out vec4 color;
void main(){color=vec4(shade,1,1);}
)";
constexpr auto ctrl=R"(
layout(vertices=4) out;
uniform float level;
void main(){
    if(gl_InvocationID==0){
        gl_TessLevelOuter[0]=level;gl_TessLevelOuter[1]=level;
        gl_TessLevelOuter[2]=level;gl_TessLevelOuter[3]=level;
        gl_TessLevelInner[0]=level;gl_TessLevelInner[1]=level;
    }
})";
constexpr auto eval=R"(
layout(quads,equal_spacing,ccw) in;
out vec2 shade;
void main(){vec2 uv=gl_TessCoord.xy;gl_Position=vec4(2.*uv-1.,0,1);shade=uv*uv;}
)";
static void use(GLuint p,float level){
    glUseProgram(p);auto loc=glGetUniformLocation(p,"level");check(loc>=0,"uniform");glUniform1f(loc,level);
}
static void read(Image& i){
    glReadPixels(0,0,64,64,GL_RGBA,GL_UNSIGNED_BYTE,i.data());
    check(!glGetError(),"draw or read");
}
static void verify(const Image& image,int n){
    auto channel=[&](int pos){
        if(!n)return 0;
        double t=(pos+.5)*n/64.,i=std::floor(t),f=t-i;
        return int(std::round(255.*(i*i+f*(2*i+1))/(n*n)));
    };
    int wrong=0;
    for(int y=0;y<64;y++)for(int x=0;x<64;x++){
        auto p=image[y*64+x];
        wrong+=std::abs(channel(x)-p[0])>1||std::abs(channel(y)-p[1])>1||p[2]!=(n?255:0)||p[3]!=255;
    }
    if(wrong)fprintf(stderr,"level=%d wrong=%d\n",n,wrong);
    check(!wrong,"independent pixel check");
}
static void run(bool es,bool oracle) {
    const char* cs=es?"#version 310 es\nprecision highp float; precision highp int;\n":"#version 430 core\n";
    const char* ts=es?"#version 320 es\nprecision highp float; precision highp int;\n":"#version 430 core\n";
    GLuint gen=linkProgram(cs,{{GL_COMPUTE_SHADER,compute}});
    GLuint draw=linkProgram(cs,{{GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,frag}});
    GLuint tess=0;
    if(oracle)tess=linkProgram(ts,{{GL_VERTEX_SHADER,"void main(){gl_Position=vec4(0);}"},{GL_TESS_CONTROL_SHADER,ctrl},{GL_TESS_EVALUATION_SHADER,eval},{GL_FRAGMENT_SHADER,frag}});
    GLuint mesh,args,vao,rb,fb;
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,64);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"framebuffer");
    glViewport(0,0,64,64);glDisable(GL_DITHER);glEnable(GL_CULL_FACE);glCullFace(GL_BACK);
    glClearColor(0,0,0,1);
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);
    glGenBuffers(1,&mesh);glBindBuffer(GL_ARRAY_BUFFER,mesh);
    glBufferData(GL_ARRAY_BUFFER,64*64*6*2*sizeof(float),nullptr,GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,mesh);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,nullptr);glEnableVertexAttribArray(0);
    glGenBuffers(1,&args);glBindBuffer(GL_DRAW_INDIRECT_BUFFER,args);
    glBufferData(GL_DRAW_INDIRECT_BUFFER,16,nullptr,GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,args);
    check(!glGetError(),"buffers");
    for(float level:{0.f,1.f,1.25f,3.f,4.f,7.25f,16.f,32.f,64.f,0.f,2.f}){
        int n=int(std::ceil(level));
        use(gen,level);
        glDispatchCompute(8,8,1);
        glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT|GL_COMMAND_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
        glClear(GL_COLOR_BUFFER_BIT);glUseProgram(draw);
        glDrawArraysIndirect(GL_TRIANGLES,nullptr);
        Image actual{},expected{};read(actual);verify(actual,n);
        auto data=(const unsigned*)glMapBufferRange(GL_DRAW_INDIRECT_BUFFER,0,16,GL_MAP_READ_BIT);
        check(data&&data[0]==unsigned(6*n*n)&&data[1]==1&&!data[2]&&!data[3],"indirect draw");
        check(glUnmapBuffer(GL_DRAW_INDIRECT_BUFFER),"unmap");
        if(n){
            glBindBuffer(GL_ARRAY_BUFFER,mesh);
            const int vertices=6*n*n;
            const auto* stream=static_cast<const float*>(glMapBufferRange(
                GL_ARRAY_BUFFER,0,vertices*2*sizeof(float),GL_MAP_READ_BIT));
            check(stream,"map generated coordinates");
            constexpr int corner[6][2]={{0,0},{1,0},{1,1},{0,0},{1,1},{0,1}};
            int wrong=0;
            for(int i=0;i<vertices;i++)for(int axis=0;axis<2;axis++){
                int cell=axis?i/(6*n):(i/6)%n;
                double expected=double(cell+corner[i%6][axis])/n;
                double got=stream[2*i+axis];
                if(!std::isfinite(got)||std::abs(got-expected)>1e-6)++wrong;
            }
            check(glUnmapBuffer(GL_ARRAY_BUFFER)&&!glGetError(),"coordinate unmap");
            if(wrong)fprintf(stderr,"level=%d wrong_coords=%d\n",n,wrong);
            check(!wrong,"generated coordinates");
        }
        int delta=0;
        if(oracle){
            glClear(GL_COLOR_BUFFER_BIT);use(tess,level);
            glPatchParameteri(GL_PATCH_VERTICES,4);
            glDrawArrays(GL_PATCHES,0,4);read(expected);verify(expected,n);
            for(size_t i=0;i<actual.size();i++)for(int c=0;c<4;c++)
                delta=std::max(delta,std::abs(int(actual[i][c])-int(expected[i][c])));
            check(delta<=1,"TES mismatch");
        }
        printf("level=%g vertices=%d pixels=4096 coords=%d oracle=%d delta=%d\n",level,6*n*n,12*n*n,oracle,delta);
    }
    glUseProgram(0);glDeleteProgram(gen);glDeleteProgram(draw);if(tess)glDeleteProgram(tess);
    glDeleteBuffers(1,&args);glDeleteBuffers(1,&mesh);glDeleteVertexArrays(1,&vao);
    glDeleteRenderbuffers(1,&rb);glDeleteFramebuffers(1,&fb);
    check(!glGetError(),"cleanup");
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
    for(bool es:{true,false}){
        if(!es&&!reference)continue;
        int args[]={GLX_CONTEXT_MAJOR_VERSION_ARB,es?3:4,GLX_CONTEXT_MINOR_VERSION_ARB,es?(reference?2:1):3,GLX_CONTEXT_PROFILE_MASK_ARB,es?GLX_CONTEXT_ES2_PROFILE_BIT_EXT:GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
        auto ctx=make(d,cfg[0],nullptr,True,args);
        int size[]={GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
        auto surface=glXCreatePbuffer(d,cfg[0],size);
        check(ctx&&surface&&glXMakeCurrent(d,surface,ctx)&&glXIsDirect(d,ctx),"direct context");
        auto renderer=(const char*)glGetString(GL_RENDERER),version=(const char*)glGetString(GL_VERSION);
        printf("renderer=%s version=%s\n",renderer,version);
        if(!renderer||!version||strncmp(renderer,reference?"llvmpipe":"V3D ",reference?8:4)||(es!=(strncmp(version,"OpenGL ES ",10)==0)))return 70;
        run(es,reference);
        check(glXMakeCurrent(d,None,nullptr),"release");
        glXDestroyPbuffer(d,surface);glXDestroyContext(d,ctx);
    }
    XFree(cfg);XCloseDisplay(d);return 0;
}
