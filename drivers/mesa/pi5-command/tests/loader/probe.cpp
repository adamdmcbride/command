// ARM64 Linux, diskless lab guest only. No Vulkan instance or device calls.
extern "C" {
int __libc_start_main(int(*)(int,char**,char**), int, char**, void*,void*,void*,void*);
void *dlopen(const char*,int);
void *dlsym(void*, const char*);
char *dlerror();
int puts(const char*);
int printf(const char*,...);
int fflush(void*);
int reboot(int);
int getpid();
int mount(const char*,const char*,const char*,unsigned long,const void*);
int fork();
int execve(const char*,const char*const*,const char*const*);
void _exit(int);
int waitpid(int,int*,int);
int dup2(int,int);
int open(const char*,int,...);
void *memcpy(void*, const void*, unsigned long);
int strcmp(const char*,const char*);
struct DlInfo{ const char* name; void* base; const char *symbol; void* addr; };
int dladdr(void*,DlInfo*);
int main(int,char**,char**);
[[noreturn]] void start_c(unsigned long *stack) {
    __libc_start_main(main,stack[0],(char**)(stack+1),nullptr,nullptr,nullptr,stack);
    __builtin_trap();
}
}
asm(".global _start\n_start:\nmov x0, sp\nb start_c\n");
const char ld[]="/usr/lib/ld-linux-aarch64.so.1";
int run(const char *name, const char *file, const char *path, const char *mode) {
    printf("BEGIN %s %s\n",name,mode); fflush(nullptr);
    const int pid=fork();
    if(pid<0)return -1;
    if(!pid) {
        const char *trace[]={"LC_ALL=C","LD_TRACE_LOADED_OBJECTS=1","LD_WARN=1","LD_BIND_NOW=1",nullptr};
        const char *clean[]={"LC_ALL=C",nullptr};
        const char *list[]={ld,"--inhibit-cache","--library-path",path,file,nullptr};
        const char *probe[]={ld,"--inhibit-cache","--library-path",path,"/init",file,mode,nullptr};
        if(!strcmp(mode,"trace"))execve(ld,list,trace);
        else execve(ld,probe,clean);
        _exit(127);
    }
    int status=-1;
    if(waitpid(pid,&status,0)!=pid)return -2;
    printf("END %s %s status=%d\n",name,mode,status); fflush(nullptr);
    return status;
}
int main(int argc,char **argv,char**) {
    if(argc==3){
        void *handle=dlopen(argv[1], !strcmp(argv[2],"eager")?2:1);
        if(!handle){printf("DLOPEN_REFUSED %s\n",dlerror());return 42;}
        if (!strcmp(argv[1],"/xml.so")) {
            auto check=reinterpret_cast<int(*)()>(dlsym(handle,"check_xml"));
            return check ? check() : 43;
        }
        const char *keys[]={"vk_icdGetInstanceProcAddr","XML_ParserCreate","XML_GetCurrentByteIndex","XML_GetCurrentColumnNumber","XML_GetCurrentLineNumber","XML_GetCurrentByteIndex64","XML_GetCurrentColumnNumber64","XML_GetCurrentLineNumber64"};
        for(auto key:keys){
            auto addr=dlsym(handle,key); DlInfo record{};
            printf("EXPORT %s %s\n",key,addr&&dladdr(addr,&record)?record.name:"ABSENT");
        }
        puts("DLOPEN_OK"); return 0;
    }
    if(getpid()!=1)return 78;
    mount("devtmpfs","/dev","devtmpfs",0,nullptr);
    mount("proc","/proc","proc",0,nullptr);
    int console=open("/dev/console",2);
    if(console>=0){for(int i=0;i<3;++i)dup2(console,i);}
    const char *modes[]={"trace","lazy","eager"};
    for(auto mode:modes) {
        run("stable","/control/lib/libvulkan_broadcom.so","/control/lib:/usr/lib",mode);
        run("command","/opt/command-os/mesa-command/lib/libvulkan_broadcom.so","/opt/command-os/mesa-command/lib:/usr/lib",mode);
    }
    run("xml","/xml.so","/usr/lib","eager");
    puts("LOADER_SERIES_END");fflush(nullptr);reboot(0x4321fedc);return 1;
}
