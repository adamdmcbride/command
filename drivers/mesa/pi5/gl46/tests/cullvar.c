// Compile-only: VS->GS->FS cull-distance variants, for V3D_DEBUG=nir,vs,gs dumps under the shim.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
static const char *fs = "#version 450\nout vec4 c;\nvoid main(){c=vec4(1);}\n";
static const char *gs_t =
 "#version 450\nlayout(triangles) in; layout(triangle_strip, max_vertices=3) out;\n"
 "in gl_PerVertex { vec4 gl_Position; %s float gl_CullDistance[2]; } gl_in[];\n"
 "out gl_PerVertex { vec4 gl_Position; %s float gl_CullDistance[2]; };\n"
 "void main(){ for(int i=0;i<3;i++){ gl_Position=gl_in[i].gl_Position; %s\n"
 " gl_CullDistance[0]=gl_in[i].gl_CullDistance[0]; gl_CullDistance[1]=gl_in[i].gl_CullDistance[1]; EmitVertex(); } }\n";
static const char *vs_t =
 "#version 450\nlayout(location=0) in vec4 pos_d;\n"
 "out gl_PerVertex { vec4 gl_Position; %s float gl_CullDistance[2]; };\n"
 "void main(){ gl_Position=vec4(pos_d.xy,0,1); %s gl_CullDistance[0]=pos_d.z; gl_CullDistance[1]=pos_d.w; }\n";
static GLuint sh(GLenum t, const char *s){GLuint x=glCreateShader(t);glShaderSource(x,1,&s,0);glCompileShader(x);GLint ok;glGetShaderiv(x,GL_COMPILE_STATUS,&ok);if(!ok){char l[2000];glGetShaderInfoLog(x,2000,0,l);fprintf(stderr,"COMPILE FAIL %s\n",l);}return x;}
int main(int argc,char**argv){
 PFNEGLGETPLATFORMDISPLAYEXTPROC gpd=(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
 EGLDisplay d=gpd(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,0);eglInitialize(d,0,0);eglBindAPI(EGL_OPENGL_API);
 EGLint a[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,5,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
 EGLContext c=eglCreateContext(d,EGL_NO_CONFIG_KHR,EGL_NO_CONTEXT,a);eglMakeCurrent(d,0,0,c);
 int v=atoi(argv[1]); char vs[2000],gs[2000];
 const char *decl = v==2 ? "" : "float gl_ClipDistance[1];";
 const char *vclip = v==1 ? "gl_ClipDistance[0]=1.0;" : v==3 ? "gl_ClipDistance[0]=pos_d.x;" : "";
 const char *gclip = v==2 ? "" : "gl_ClipDistance[0]=gl_in[i].gl_ClipDistance[0];";
 if(v==1) gclip="gl_ClipDistance[0]=1.0;";
 snprintf(vs,sizeof vs,vs_t,decl,vclip); snprintf(gs,sizeof gs,gs_t,decl,decl,gclip);
 GLuint p=glCreateProgram();glAttachShader(p,sh(GL_VERTEX_SHADER,vs));glAttachShader(p,sh(GL_GEOMETRY_SHADER,gs));glAttachShader(p,sh(GL_FRAGMENT_SHADER,fs));
 glLinkProgram(p);GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);fprintf(stderr,"VARIANT %d link=%d\n",v,ok);
 glUseProgram(p);GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glEnable(GL_CLIP_DISTANCE0);
 GLuint fb,tx;glGenTextures(1,&tx);glBindTexture(GL_TEXTURE_2D,tx);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,4,4);glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tx,0);
 glDrawArrays(GL_TRIANGLES,0,3);glFinish();return 0;}
