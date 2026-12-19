/* Distinct RGBA8 mip, orientation, corner and wrap checks for legacy cube sampling. */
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
    // One byte per mip, face, S coordinate and T coordinate. Independent CPU
    // oracle at a texel centre or 1/4 texel inside the exact face border.
    GLuint cube,vao,target,color;
    int total=0,failures=0;
    glGenVertexArrays(1,&vao);glBindVertexArray(vao);
    glGenTextures(1,&cube);glBindTexture(GL_TEXTURE_CUBE_MAP,cube);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAX_LEVEL,4);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    for(int mip=0;mip<=4;mip++)for(int face=0;face<6;face++){
        GLubyte pixels[16*16*4];
        int size=16>>mip;
        for(int y=0;y<size;y++)for(int x=0;x<size;x++){
            auto out=pixels+4*(size*y+x);
            out[0]=20+48*mip;out[1]=20+40*face;
            out[2]=16*x+5;out[3]=16*y+7;
        }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,mip,GL_RGBA8,size,size,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    }
    glGenFramebuffers(1,&target);glBindFramebuffer(GL_FRAMEBUFFER,target);
    glGenRenderbuffers(1,&color);glBindRenderbuffer(GL_RENDERBUFFER,color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,2,2);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return 13;
    for(bool vertex:{true,false}){
    printf("stage=%s\n",vertex?"vertex":"fragment");
    GLuint p=glCreateProgram();
    auto vs=compile(GL_VERTEX_SHADER,vertex?R"(#version 140
uniform samplerCube s;
uniform vec3 dir,dx;
uniform float level;
uniform int mode;
flat out vec4 texel;
void main(){
   gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);
   if(mode==0)texel=textureLod(s,dir,level);
   else texel=textureGrad(s,dir,dx,vec3(0));
})":"#version 140\nvoid main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}");
    auto fs=compile(GL_FRAGMENT_SHADER,vertex?R"(#version 140
flat in vec4 texel;
out vec4 c;
void main(){c=texel;}
)":R"(#version 140
uniform samplerCube s;
uniform vec3 dir,dx;
uniform float level;
uniform int mode;
out vec4 c;
void main(){
   vec3 varying_dir=dir+dx*(gl_FragCoord.x-0.5);
   if(mode==0)c=textureLod(s,dir,level);
   else if(mode==1)c=textureGrad(s,dir,dx,vec3(0));
   else c=texture(s,varying_dir);
})");
    if(!vs||!fs)return 14;
    glAttachShader(p,vs);glAttachShader(p,fs);glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 15;
    glUseProgram(p);
    auto loc=glGetUniformLocation(p,"dir"),grad=glGetUniformLocation(p,"dx");
    auto lod=glGetUniformLocation(p,"level"),mode=glGetUniformLocation(p,"mode");
    if(loc<0||grad<0||lod<0||mode<0)return 16;
    glUniform1i(glGetUniformLocation(p,"s"),0);
    glViewport(0,0,2,2);glDisable(GL_DITHER);
    auto direction=[](int face,float s,float t,float scale,GLfloat *v){
        float xyz[][3]={{1,-t,-s},{-1,-t,s},{s,1,t},{s,-1,-t},{s,-t,1},{-s,-t,-1}};
        for(int i=0;i<3;i++)v[i]=scale*xyz[face][i];
    };

    for(int wrap:{GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT}){
        for(auto param:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
            glTexParameteri(GL_TEXTURE_CUBE_MAP,param,wrap);
        for(int method:{0,1,2}){
            if(vertex && method==2)continue;
            int tested=0,bad=0,wrong[4]{};
            glUniform1i(mode,method);
            for(int face=0;face<6;face++)for(int level=0;level<=4;level++){
                int size=16>>level;
                glUniform1f(lod,level);
                // Keep both implicit derivative lanes on the same face.
                // Corner samples are limited to explicit methods.
                if(method==2 && (wrap!=GL_CLAMP_TO_EDGE||size<2))continue;
                for(int corner=-1;corner<(method==2?0:4);corner++){
                    float x=corner<0?0.5f:((corner&1)?size-0.25f:0.25f);
                    float y=corner<0?size-0.5f:((corner&2)?size-0.25f:0.25f);
                    float s=2*x/size-1,t=2*y/size-1;
                    auto expected=[&](float q){
                        if(corner<0)return q-0.5f;
                        float a=(wrap==GL_REPEAT)?0.25f:0.f;
                        return (q>0.5f?1-a:a)*(size-1);
                    };
                    int want[]={20+48*level,20+40*face,5+int(16*expected(x)),7+int(16*expected(y))};
                    for(float scale:{0.25f,1.f,4.f}){
                        GLfloat v[3],dv[3];
                        direction(face,s,t,scale,v);direction(face,s+2.f/size,t,scale,dv);
                        for(int i=0;i<3;i++)dv[i]-=v[i];
                        glUniform3fv(loc,1,v);glUniform3fv(grad,1,dv);
                        glDrawArrays(GL_TRIANGLES,0,3);
                        GLubyte pix[4]{};
                        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pix);
                        bool ok=true;
                        for(int i=0;i<4;i++)if(std::abs(pix[i]-want[i])>1){++wrong[i];ok=false;}
                        if(!ok && bad++<3)printf("mismatch face=%d mip=%d scale=%g corner=%d got=%u,%u,%u,%u want=%d,%d,%d,%d\n",
                            face,level,scale,corner,pix[0],pix[1],pix[2],pix[3],want[0],want[1],want[2],want[3]);
                        tested++;
                    }
                }
            }
            auto error=glGetError();
            if(tested)printf("wrap=%d method=%d samples=%d wrong=%d error=%u mip=%d face=%d s=%d t=%d\n",wrap,method,tested,bad,error,wrong[0],wrong[1],wrong[2],wrong[3]);
            failures+=bad+(error!=0);
            total+=tested;
        }
    }
    glUseProgram(0);glDeleteProgram(p);glDeleteShader(vs);glDeleteShader(fs);
    }
    glDeleteVertexArrays(1,&vao);glDeleteFramebuffers(1,&target);glDeleteTextures(1,&cube);glDeleteRenderbuffers(1,&color);
    glXMakeContextCurrent(d,None,None,nullptr);glXDestroyContext(d,ctx);
    glXDestroyPbuffer(d,surface);XFree(fb);XCloseDisplay(d);
    printf("total=%d failures=%d\n",total,failures);
    return failures||total!=5472?1:0;
}
