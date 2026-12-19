// Exercise GL 3.2 cube state on both shader stages without overrides.
// Refuse unsupported contexts before issuing a state change.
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
    for(auto key:{"MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LD_PRELOAD","LIBGL_ALWAYS_SOFTWARE","MESA_LOADER_DRIVER_OVERRIDE","GALLIUM_DRIVER"})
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
    bool supported=major>3||(major==3&&minor>=2);
    for(int i=0;i<n;i++)
        if(!strcmp((const char*)glGetStringi(GL_EXTENSIONS,i),"GL_ARB_seamless_cube_map"))supported=true;
    printf("renderer=%s version=%s seamless=%d\n",glGetString(GL_RENDERER),glGetString(GL_VERSION),supported);
    const auto *name=reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    if(!glXIsDirect(d,ctx)||!name||strncmp(name,strcmp(argv[1],"v3d")?"llvmpipe":"V3D ",strcmp(argv[1],"v3d")?8:4))return 17;
    if(!supported){puts("seamless=unavailable");return 19;}
    if(glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS))return 20;
    GLuint cube=0,vao=0,target=0,color=0;
    glGenTextures(1,&cube);glBindTexture(GL_TEXTURE_CUBE_MAP,cube);
    const unsigned char values[]={12,56,100,144,188,232};
    for(int f=0;f<6;f++){
        unsigned char data[64];memset(data,values[f],sizeof data);
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+f,0,GL_R8,8,8,0,GL_RED,GL_UNSIGNED_BYTE,data);
    }
    for(auto p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_CLAMP_TO_EDGE);
    for(auto p:{GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER})glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_LINEAR);
    glGenFramebuffers(1,&target);glBindFramebuffer(GL_FRAMEBUFFER,target);
    glGenRenderbuffers(1,&color);glBindRenderbuffer(GL_RENDERBUFFER,color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,1,1);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return 13;
    GLuint p=glCreateProgram();
    auto vs=compile(GL_VERTEX_SHADER,R"(#version 140
uniform samplerCube s;
uniform vec3 dir;
flat out float vertexSample;
void main(){
    vertexSample=textureLod(s,dir,0.).r;
    gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);
})");
    auto fs=compile(GL_FRAGMENT_SHADER,R"(#version 140
uniform samplerCube s;
uniform vec3 dir;
flat in float vertexSample;
out vec4 c;
void main(){
    c=vec4(vertexSample,textureLod(s,dir,0.).r,
           textureGrad(s,dir,vec3(0.03125,0,0),vec3(0,0.03125,0)).r,1.);
})");
    if(!vs||!fs)return 14;
    glAttachShader(p,vs);glAttachShader(p,fs);glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 15;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(p);
    auto loc=glGetUniformLocation(p,"dir");if(loc<0)return 16;
    glUniform1i(glGetUniformLocation(p,"s"),0);
    glViewport(0,0,1,1);glDisable(GL_DITHER);
    int failures=0;
    for(int pass=0;pass<7;pass++) {
        if(pass%2)glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        else if(pass)glDisable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        if(glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS)!=(pass%2))return 18;
        for(auto filter:{GL_NEAREST,GL_LINEAR}){
            for(auto param:{GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER})
                glTexParameteri(GL_TEXTURE_CUBE_MAP,param,filter);
            int wrong[3]{};
            for(int a=0;a<6;a++)for(int b=0;b<6;b++)if(a/2!=b/2){
                for(int w:{1,2,3}){
                    // Distance to edge in texels = 0.5 - w/8. No corner ties.
                    GLfloat v[3]{};
                    v[a/2]=a%2?-1.f:1.f;
                    v[b/2]=(b%2?-1.f:1.f)*(1.f-(4-w)/32.f);
                    glUniform3fv(loc,1,v);glDrawArrays(GL_TRIANGLES,0,3);
                    unsigned char pix[4]{};glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pix);
                    int expected=((8-w)*values[a]+w*values[b]+4)/8;
                    int want=filter==GL_LINEAR && pass%2 ? expected : values[a];
                    for(int i=0;i<3;++i)wrong[i]+=std::abs(int(pix[i])-want)>1;
                    if(pix[3]!=255)++failures;
                }
            }
            auto error=glGetError();
            printf("pass=%d filter=%s n=72 vertex_wrong=%d fragment_wrong=%d gradient_wrong=%d error=%u\n",
                   pass,filter==GL_LINEAR?"linear":"nearest",wrong[0],wrong[1],wrong[2],error);
            failures+=wrong[0]+wrong[1]+wrong[2]+(error!=GL_NO_ERROR);
        }
    }
    glUseProgram(0);glDeleteProgram(p);glDeleteShader(vs);glDeleteShader(fs);
    glDeleteVertexArrays(1,&vao);glDeleteFramebuffers(1,&target);
    glDeleteTextures(1,&cube);glDeleteRenderbuffers(1,&color);
    glXMakeContextCurrent(d,None,None,nullptr);glXDestroyContext(d,ctx);
    glXDestroyPbuffer(d,surface);XFree(fb);XCloseDisplay(d);
    printf("pixels=1008 channels=3024 failures=%d\n",failures);
    return failures?1:0;
}
