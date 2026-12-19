// Native unprivileged X11 window. No driver or context version overrides.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glx.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <unistd.h>
static int error_count;
static int note(Display*,XErrorEvent* e){
    ++error_count;
    fprintf(stderr,"XERROR code=%d major=%d minor=%d serial=%lu\n",e->error_code,e->request_code,e->minor_code,e->serial);
    return 0;
}
static bool vk() {
    VkInstanceCreateInfo i{}; i.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    VkInstance instance{};
    if (vkCreateInstance(&i,nullptr,&instance)!=VK_SUCCESS) return false;
    uint32_t n=8;
    VkPhysicalDevice devices[8]{};
    bool seen=false;
    if(vkEnumeratePhysicalDevices(instance,&n,devices)==VK_SUCCESS)for(uint32_t k=0;k<n;k++){
        VkPhysicalDeviceProperties p; VkPhysicalDeviceFeatures f;
        vkGetPhysicalDeviceProperties(devices[k],&p); vkGetPhysicalDeviceFeatures(devices[k],&f);
        printf("VK name=%s vendor=%04x tessellation=%u geometry=%u fp64=%u int64=%u multiViewport=%u max2D=%u cube=%u viewports=%u\n",
            p.deviceName,p.vendorID,f.tessellationShader,f.geometryShader,f.shaderFloat64,f.shaderInt64,f.multiViewport,
            p.limits.maxImageDimension2D,p.limits.maxImageDimensionCube,p.limits.maxViewports);
        if(p.vendorID==0x14e4 && !strncmp(p.deviceName,"V3D 7.1",7) && p.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) seen=true;
    }
    vkDestroyInstance(instance,nullptr);
    return seen;
}
static bool has(const char* name) {
    GLint n=0;glGetIntegerv(GL_NUM_EXTENSIONS,&n);
    for (int i=0;i<n;i++) {
        auto* extension=glGetStringi(GL_EXTENSIONS,i);
        if (extension && !strcmp((const char*)extension,name)) return true;
    }
    return false;
}
static GLuint shader(GLenum type,const char* s){
    GLuint id=glCreateShader(type);glShaderSource(id,1,&s,nullptr);glCompileShader(id);
    GLint good{};glGetShaderiv(id,GL_COMPILE_STATUS,&good);
    if(!good){char msg[1024]{};glGetShaderInfoLog(id,sizeof msg,nullptr,msg);fprintf(stderr,"%s\n",msg);return 0;}
    return id;
}
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);
    for(const char* s:{"MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LIBGL_ALWAYS_SOFTWARE","GALLIUM_DRIVER","LD_PRELOAD","MESA_LOADER_DRIVER_OVERRIDE"})
        if(getenv(s)){fprintf(stderr,"Refusing override %s\n",s);return 64;}
    if(getuid()==0||geteuid()!=getuid())return 77;
    bool broadcom=vk();
    auto* d=XOpenDisplay(nullptr); if(!d)return 10;
    XSetErrorHandler(note);
    int n{}, screen=DefaultScreen(d);
    int attrs[]={GLX_X_RENDERABLE,True,GLX_DRAWABLE_TYPE,GLX_WINDOW_BIT,GLX_RENDER_TYPE,GLX_RGBA_BIT,GLX_DOUBLEBUFFER,True,
                 GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_DEPTH_SIZE,24,GLX_STENCIL_SIZE,8,None};
    auto configs=glXChooseFBConfig(d,screen,attrs,&n);if(!configs||!n)return 11;
    auto vis=glXGetVisualFromFBConfig(d,configs[0]); if(!vis)return 12;
    Window root=RootWindow(d,screen);
    XSetWindowAttributes wa{};wa.colormap=XCreateColormap(d,root,vis->visual,AllocNone);wa.event_mask=StructureNotifyMask;
    Window w=XCreateWindow(d,root,0,0,1280,720,0,vis->depth,InputOutput,vis->visual,CWColormap|CWEventMask,&wa);
    XStoreName(d,w,"Command native V3D test");XMapRaised(d,w);XSync(d,False);
    if(error_count)return 13;
    auto create=(PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddressARB((const GLubyte*)"glXCreateContextAttribsARB");
    if(!create)return 14;
    int wanted[]={GLX_CONTEXT_MAJOR_VERSION_ARB,4,GLX_CONTEXT_MINOR_VERSION_ARB,6,GLX_CONTEXT_PROFILE_MASK_ARB,GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
    auto ctx=create(d,configs[0],nullptr,True,wanted); XSync(d,False);
    bool core46=ctx&&!error_count;
    printf("REQUEST_46 accepted=%d errors=%d\n",core46,error_count);
    if(!ctx){
        int native[]={GLX_CONTEXT_MAJOR_VERSION_ARB,3,GLX_CONTEXT_MINOR_VERSION_ARB,1,None};
        ctx=create(d,configs[0],nullptr,True,native);
    }
    int rejected=error_count;
    XSync(d,False); if(!ctx||!glXMakeCurrent(d,w,ctx)||error_count!=rejected)return 15;
    auto* r=(const char*)glGetString(GL_RENDERER);
    GLint max2d=0,cube=0;glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max2d);glGetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE,&cube);
    printf("GL renderer=%s version=%s glsl=%s direct=%d max2D=%d cube=%d\n",r,glGetString(GL_VERSION),glGetString(GL_SHADING_LANGUAGE_VERSION),glXIsDirect(d,ctx),max2d,cube);
    for(auto s:{"GL_ARB_seamless_cube_map","GL_ARB_gpu_shader_fp64","GL_ARB_tessellation_shader","GL_ARB_viewport_array","GL_ARB_compute_shader","GL_ARB_gl_spirv"})printf("%s=%d\n",s,has(s));
    if(!broadcom||!r||strncmp(r,"V3D 7.1",7)||!glXIsDirect(d,ctx)){puts("REFUSE_NON_V3D");return 16;}
    const char* vs=core46?"#version 460 core\nvoid main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}":
                            "#version 140\nvoid main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}";
    const char* fs=core46?"#version 460 core\nuniform vec3 c;out vec4 o;void main(){o=vec4(c,1);}":
                            "#version 140\nuniform vec3 c;out vec4 o;void main(){o=vec4(c,1);}";
    GLuint p=glCreateProgram(),v=shader(GL_VERTEX_SHADER,vs),f=shader(GL_FRAGMENT_SHADER,fs);
    if(!v||!f)return 17;
    glAttachShader(p,v);glAttachShader(p,f);glLinkProgram(p);
    GLint linked=0;glGetProgramiv(p,GL_LINK_STATUS,&linked);if(!linked)return 18;
    GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glUseProgram(p);
    int c=glGetUniformLocation(p,"c");if(c<0)return 19;
    glViewport(0,0,1280,720);
    unsigned matches=0;
    for(int i=0;i<120;i++){
        int side=(i/60)%2;
        glUniform3f(c,0.f,side?1.f:0.f,side?0.f:1.f);
        glDrawArrays(GL_TRIANGLES,0,3);
        if(i%20==0){
            unsigned char pix[16][4]{};
            glReadPixels(638,358,4,4,GL_RGBA,GL_UNSIGNED_BYTE,pix);
            for(auto& x:pix) matches+=x[0]==0&&x[1]==255*side&&x[2]==255*(1-side);
        }
        glXSwapBuffers(d,w);
        timespec ts{0,14000000}; nanosleep(&ts,nullptr);
    }
    glFinish();auto err=glGetError(); XSync(d,False);
    glUseProgram(0);glDeleteProgram(p);glDeleteShader(v);glDeleteShader(f);glDeleteVertexArrays(1,&vao);
    glXMakeCurrent(d,None,nullptr);glXDestroyContext(d,ctx);XDestroyWindow(d,w);XFreeColormap(d,wa.colormap);
    XFree(vis);XFree(configs);XCloseDisplay(d);
    printf("V3D_CONTENT core46=%d swaps=120 pixels=%u/96 gl_error=%u runtime_x_errors=%d\n",core46,matches,err,error_count-rejected);
    return matches==96&&!err&&error_count==rejected?0:20;
}
