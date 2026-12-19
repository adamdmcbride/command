// Nonseamless cube gather. Exercise independent face orientation, texel order and clamp.
#include <algorithm>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glx.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

static GLuint compile(GLenum stage, const char *s) {
    GLuint shader=glCreateShader(stage);
    glShaderSource(shader,1,&s,nullptr);
    glCompileShader(shader);
    GLint ok=0;
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char error[1024]{};
        glGetShaderInfoLog(shader,sizeof error,nullptr,error);
        fprintf(stderr,"%s\n",error);
        return 0;
    }
    return shader;
}
int main(int argc,char **argv) {
    if(argc!=2||(strcmp(argv[1],"v3d")&&strcmp(argv[1],"reference")))return 64;
    setvbuf(stdout,nullptr,_IOLBF,0);
    for(auto key:{"MESA_GLES_VERSION_OVERRIDE","MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LD_PRELOAD","LIBGL_ALWAYS_SOFTWARE","MESA_LOADER_DRIVER_OVERRIDE","GALLIUM_DRIVER"})
        if(getenv(key))return 64;
    Display *d=XOpenDisplay(nullptr);
    if(!d)return 10;
    int count=0,config[]={GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_DRAWABLE_TYPE,GLX_PBUFFER_BIT,None};
    auto fb=glXChooseFBConfig(d,DefaultScreen(d),config,&count);
    if(!fb||count<1)return 11;
    int sz[]={GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
    auto surface=glXCreatePbuffer(d,fb[0],sz);
    auto ctx=glXCreateNewContext(d,fb[0],GLX_RGBA_TYPE,nullptr,True);
    if(!ctx||!surface||!glXMakeContextCurrent(d,surface,surface,ctx))return 12;
    GLint major=0,minor=0,n=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
    glGetIntegerv(GL_NUM_EXTENSIONS,&n);
    bool supported=major>=4,hasExtension=false,canToggle=major>3||(major==3&&minor>=2);
    for(int i=0;i<n;i++) {
        auto key=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
        if(!key)return 18;
        if(!strcmp(key,"GL_ARB_texture_gather"))hasExtension=true;
        if(!strcmp(key,"GL_ARB_seamless_cube_map"))canToggle=true;
    }
    printf("renderer=%s version=%s gather=%d toggle=%d\n",glGetString(GL_RENDERER),glGetString(GL_VERSION),supported||hasExtension,canToggle);
    const auto *name=reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    if(!glXIsDirect(d,ctx)||!name||strncmp(name,strcmp(argv[1],"v3d")?"llvmpipe":"V3D ",strcmp(argv[1],"v3d")?8:4))return 17;
    if(!supported&&!hasExtension)return 19;
    if((canToggle&&glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS))||glGetError())return 20;
    GLuint cube=0,vao=0,target=0,color=0;
    glGenTextures(1,&cube);glBindTexture(GL_TEXTURE_CUBE_MAP,cube);
    int channel=0;
    auto value=[&](int face,int x,int y){
        int index=std::clamp(y,0,7)*8+std::clamp(x,0,7);
        return static_cast<unsigned char>(channel?17+face*37:5+3*index);
    };
    for(auto p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_CLAMP_TO_EDGE);
    for(auto p:{GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER})glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_LINEAR);
    glGenFramebuffers(1,&target);glBindFramebuffer(GL_FRAMEBUFFER,target);
    glGenRenderbuffers(1,&color);glBindRenderbuffer(GL_RENDERBUFFER,color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,1,1);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return 13;
    GLuint p=glCreateProgram();
    char vsrc[384],fsrc[384];
    const char *version=major>=4?"#version 400 core\n":"#version 140\n#extension GL_ARB_texture_gather : require\n";
    snprintf(vsrc,sizeof vsrc,"%svoid main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}",version);
    snprintf(fsrc,sizeof fsrc,"%suniform samplerCube s;uniform vec3 dir;out vec4 c;void main(){c=textureGather(s,dir);}",version);
    auto vs=compile(GL_VERTEX_SHADER,vsrc);
    auto fs=compile(GL_FRAGMENT_SHADER,fsrc);
    if(!vs||!fs)return 14;
    glAttachShader(p,vs);glAttachShader(p,fs);glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 15;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(p);
    auto loc=glGetUniformLocation(p,"dir");if(loc<0)return 16;
    glUniform1i(glGetUniformLocation(p,"s"),0);
    glViewport(0,0,1,1);glDisable(GL_DITHER);
    int failures=0,ran=0,edges=0,edgeFailed=0;
    constexpr float texels[]={.25f,1.25f,3.75f,6.75f,7.75f};
    // Two R8 passes give a unique (face,texel) pair on GLSL 1.40.
    for(channel=0;channel<2;channel++){
        for(int f=0;f<6;f++){
            unsigned char data[64];
            for(int y=0;y<8;y++)for(int x=0;x<8;x++)data[8*y+x]=value(f,x,y);
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+f,0,GL_R8,8,8,0,GL_RED,GL_UNSIGNED_BYTE,data);
        }
        for(float scale:{.25f,1.f,4.f})for(int f=0;f<6;f++)for(auto u:texels)for(auto v:texels) {
            const float a=(u/4-1)*scale,b=(v/4-1)*scale;
            const GLfloat xyz[6][3]={{scale,-b,-a},{-scale,-b,a},{a,scale,b},{a,-scale,-b},{a,-b,scale},{-a,-b,-scale}};
            glUniform3fv(loc,1,xyz[f]);glDrawArrays(GL_TRIANGLES,0,3);
            unsigned char pix[4]{};glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pix);
            if(auto error=glGetError()){printf("gl_error=%u\n",error);return 21;}
            int x=int(std::floor(u-.5f)),y=int(std::floor(v-.5f));
            const unsigned char want[4]={value(f,x,y+1),value(f,x+1,y+1),value(f,x+1,y),value(f,x,y)};
            bool edge=x<0||x>=7||y<0||y>=7;
            ++ran;edges+=edge;
            if(memcmp(pix,want,sizeof want)){
                ++failures;edgeFailed+=edge;
                printf("channel=%d face=%d u=%g v=%g scale=%g recv=%u,%u,%u,%u expected=%u,%u,%u,%u\n",channel,f,u,v,scale,pix[0],pix[1],pix[2],pix[3],want[0],want[1],want[2],want[3]);
            }
        }
    }
    glUseProgram(0);glDeleteProgram(p);glDeleteShader(vs);glDeleteShader(fs);
    glDeleteVertexArrays(1,&vao);glDeleteFramebuffers(1,&target);
    glDeleteTextures(1,&cube);glDeleteRenderbuffers(1,&color);
    auto finalError=glGetError();
    glXMakeContextCurrent(d,None,None,nullptr);glXDestroyContext(d,ctx);
    glXDestroyPbuffer(d,surface);XFree(fb);XCloseDisplay(d);
    printf("gather=%d failed=%d edges=%d edge_fail=%d\n",ran,failures,edges,edgeFailed);
    return failures||ran!=900||edges!=576||finalError?1:0;
}
