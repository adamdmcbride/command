// SPDX-License-Identifier: MIT
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace headless_v3d {
inline void require(bool ok,const char *label) {
    if(!ok){std::fprintf(stderr,"DEVICE_REFUSED %s egl=0x%x\n",label,eglGetError());std::exit(2);}
}
inline bool has(const char *extensions,const char *name) {
    if(!extensions || !name || !*name || std::strchr(name,' ')) return false;
    const size_t n=std::strlen(name);
    for(const char *s=extensions; (s=std::strstr(s,name)); s+=n)
        if((s==extensions || s[-1]==' ') && (!s[n] || s[n]==' ')) return true;
    return false;
}
template<class T> inline T proc(const char *name) {
    auto f=reinterpret_cast<T>(eglGetProcAddress(name));
    require(f!=nullptr,name);
    return f;
}
inline EGLDisplay initialize() {
    for(const char *s: {"DISPLAY","WAYLAND_DISPLAY","EGL_PLATFORM","MESA_LOADER_DRIVER_OVERRIDE",
         "GALLIUM_DRIVER","MESA_GL_VERSION_OVERRIDE","MESA_GLES_VERSION_OVERRIDE",
         "MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","LIBGL_ALWAYS_SOFTWARE",
         "DRI_PRIME","V3D_DEBUG","LD_AUDIT","LIBGL_DRIVERS_PATH","GBM_BACKEND"})
        require(!std::getenv(s),s);
#ifdef COMMAND_EGL_TRACE_ONLY
    const char *shim=std::getenv("LD_PRELOAD");
    require(shim && std::strstr(shim,"libv3d_noop_drm_shim.so") && access("/sys/class/drm/card0",F_OK)!=0,"offline only");
#else
    require(!std::getenv("LD_PRELOAD") && geteuid()!=0,"unprivileged");
#endif
    const char *ext=eglQueryString(EGL_NO_DISPLAY,EGL_EXTENSIONS);
    require(has(ext,"EGL_EXT_platform_device") && has(ext,"EGL_EXT_platform_base"),"platform");
    require(has(ext,"EGL_EXT_device_base") ||
            (has(ext,"EGL_EXT_device_enumeration") && has(ext,"EGL_EXT_device_query")),"enumeration");
    auto list=proc<PFNEGLQUERYDEVICESEXTPROC>("eglQueryDevicesEXT");
    auto query=proc<PFNEGLQUERYDEVICESTRINGEXTPROC>("eglQueryDeviceStringEXT");
    auto open=proc<PFNEGLGETPLATFORMDISPLAYEXTPROC>("eglGetPlatformDisplayEXT");
    auto attr=proc<PFNEGLQUERYDISPLAYATTRIBEXTPROC>("eglQueryDisplayAttribEXT");
    std::array<EGLDeviceEXT,16> devices{};
    EGLint count=0,n=0;
    require(list(0,nullptr,&count) && count>0 && count<=int(devices.size()),"count");
    require(list(int(devices.size()),devices.data(),&n) && n==count,"list");
    EGLDeviceEXT chosen=EGL_NO_DEVICE_EXT;
    for(int i=0;i<n;i++){
        auto d=devices[i];
        auto tags=query(d,EGL_EXTENSIONS);
        if(!has(tags,"EGL_EXT_device_drm_render_node") || has(tags,"EGL_MESA_device_software"))continue;
        auto node=query(d,EGL_DRM_RENDER_NODE_FILE_EXT);
        if(!node || std::strcmp(node,"/dev/dri/renderD128"))continue;
#ifndef COMMAND_EGL_TRACE_ONLY
        struct stat st{};
        require(!lstat(node,&st)&&S_ISCHR(st.st_mode)&&major(st.st_rdev)==226&&minor(st.st_rdev)==128,"render node");
#endif
        require(chosen==EGL_NO_DEVICE_EXT,"duplicate");
        chosen=d;
    }
    require(chosen!=EGL_NO_DEVICE_EXT,"renderD128");
    auto dpy=open(EGL_PLATFORM_DEVICE_EXT,chosen,nullptr);
    require(dpy!=EGL_NO_DISPLAY && eglInitialize(dpy,nullptr,nullptr),"initialize");
    EGLAttrib identity=0;
    require(attr(dpy,EGL_DEVICE_EXT,&identity) && reinterpret_cast<EGLDeviceEXT>(identity)==chosen,"display association");
    const char *display=eglQueryString(dpy,EGL_EXTENSIONS);
    require(has(display,"EGL_KHR_no_config_context") && has(display,"EGL_KHR_surfaceless_context"),"surfaceless");
    return dpy;
}
}
