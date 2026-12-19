// Compare depth filtering on both sides of each cube edge. Mip levels
// reverse the depth pattern. Changing the scale of direction and its
// gradient together must leave the selected level unchanged.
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
    GLuint cube=0,vao=0,target=0,color=0;
    glGenTextures(1,&cube);glBindTexture(GL_TEXTURE_CUBE_MAP,cube);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAX_LEVEL,3);
    for(auto p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_CLAMP_TO_EDGE);
    for(auto p:{GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER})glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_LINEAR);
    glGenFramebuffers(1,&target);glBindFramebuffer(GL_FRAMEBUFFER,target);
    glGenRenderbuffers(1,&color);glBindRenderbuffer(GL_RENDERBUFFER,color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,1,1);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return 13;
    GLuint p=glCreateProgram();
    auto vs=compile(GL_VERTEX_SHADER,"#version 140\nvoid main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}");
    auto fs=compile(GL_FRAGMENT_SHADER,"#version 140\nuniform samplerCubeShadow s;uniform vec3 dir,dx;uniform int explicitGrad;out vec4 c;void main(){vec4 v=vec4(dir,0.5);float r=explicitGrad>0?textureGrad(s,v,dx,vec3(0)):texture(s,v);c=vec4(r,0,0,1);}");
    if(!vs||!fs)return 14;
    glAttachShader(p,vs);glAttachShader(p,fs);glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 15;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(p);
    auto loc=glGetUniformLocation(p,"dir");if(loc<0)return 16;
    glUniform1i(glGetUniformLocation(p,"s"),0);
    glViewport(0,0,1,1);glDisable(GL_DITHER);
    int gradient=glGetUniformLocation(p,"dx");
    int enable=glGetUniformLocation(p,"explicitGrad");
    if(gradient<0||enable<0)return 18;
    int failures=0;
    for(int pass=0;pass<(supported?3:1);++pass){
        if(pass==1)glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        if(pass==2)glDisable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        for(int explicitGrad:{0,1}){
            glUniform1i(enable,explicitGrad);
            for(int level=0;level<=(explicitGrad?1:0);++level){
                int clamped=0,blended=0;
                for(int axis=0;axis<3;axis++){
                    for(int mip=0;mip<=3;++mip)for(int f=0;f<6;++f){
                        float depth[64];
                        for(auto& x:depth)x=((f/2==axis)^(mip%2!=0))?0.75f:0.25f;
                        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+f,mip,GL_DEPTH_COMPONENT24,
                                     8>>mip,8>>mip,0,GL_DEPTH_COMPONENT,GL_FLOAT,depth);
                    }
                    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_NEAREST);
                    for(int sign:{-1,1})for(int side=0;side<6;++side)if(side/2!=axis)
                        for(float scale:{0.25f,1.f,4.f}){
                            GLfloat v[3]{},dv[3]{};
                            v[axis]=sign*scale;
                            v[side/2]=(side%2?-1.f:1.f)*scale*(1.f-0.5f/(8>>level));
                            dv[3-axis-side/2]=scale*float(1<<level)/4.f;
                            glUniform3fv(loc,1,v);glUniform3fv(gradient,1,dv);
                            glDrawArrays(GL_TRIANGLES,0,3);
                            unsigned char pix[4]{};
                            glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pix);
                            clamped+=std::abs(int(pix[0])-(level?0:255))<=1;
                            blended+=std::abs(int(pix[0])-(level?64:191))<=2;
                            failures+=pix[3]!=255;
                        }
                }
                auto error=glGetError();
                printf("pass=%d gradient=%d lod=%d n=72 clamped=%d blended=%d error=%u\n",
                       pass,explicitGrad,level,clamped,blended,error);
                failures+=error!=0;
                failures+=(pass==1?blended:clamped)!=72;
            }
        }
    }
    glUseProgram(0);glDeleteProgram(p);glDeleteShader(vs);glDeleteShader(fs);
    glDeleteVertexArrays(1,&vao);glDeleteFramebuffers(1,&target);
    glDeleteTextures(1,&cube);glDeleteRenderbuffers(1,&color);
    glXMakeContextCurrent(d,None,None,nullptr);glXDestroyContext(d,ctx);
    glXDestroyPbuffer(d,surface);XFree(fb);XCloseDisplay(d);
    printf("measurement=%s toggle_test=%s\n",failures?"failed":"complete",supported?"run":"unavailable");
    return failures?1:0;
}
