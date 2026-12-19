#include <initializer_list>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    const bool test = argc==2 && !strcmp(argv[1],"--check");
    if(!test && (argc<3 || strcmp(argv[1],"--") || argv[2][0]!='/')) {
        fputs("Usage: command-gl46 --check | -- /absolute/path/to/arm64-app [args...]\nOpenGL 4.6 via Mesa llvmpipe on X11/Xwayland (CPU).\n",stderr);
        return argc==2 && !strcmp(argv[1],"--help") ? 0 : 64;
    }
    if(getuid()==0 || geteuid()!=getuid() || !getenv("DISPLAY") || !*getenv("DISPLAY")) {
        fputs("Run from a regular desktop session with an X11 display.\n",stderr); return 78;
    }
    constexpr auto root="/opt/command-os/gl46/private";
    struct stat st{};
    if(lstat(root,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=0 || (st.st_mode & 022)) {
        fputs("Untrusted or missing Command GL46 directory.\n",stderr); return 78;
    }
    for(const char* key: {"MESA_GL_VERSION_OVERRIDE","MESA_GLSL_VERSION_OVERRIDE","MESA_EXTENSION_OVERRIDE","MESA_LOADER_DRIVER_OVERRIDE","LIBGL_ALWAYS_INDIRECT","LD_AUDIT","LD_PRELOAD","LIBGL_DRIVERS_PATH","DRI_PRIME","GALLIUM_DRIVER","LIBGL_ALWAYS_SOFTWARE"}) unsetenv(key);
    if(setenv("LD_LIBRARY_PATH","/opt/command-os/gl46/private:/usr/lib",1) ||
       setenv("LIBGL_DRIVERS_PATH",root,1) || setenv("__GLX_VENDOR_LIBRARY_NAME","pa",1) ||
       setenv("LIBGL_ALWAYS_SOFTWARE","1",1) || setenv("GALLIUM_DRIVER","llvmpipe",1) ||
       setenv("LP_NUM_THREADS","1",0)) return 78;
    if(test) execl("/opt/command-os/gl46/draw","draw",static_cast<char*>(nullptr));
    else execv(argv[2],argv+2);
    perror("command-gl46"); return 126;
}
