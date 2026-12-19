// Exercise real ARM64 relocations against the historical provider set, with no GPU.
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
extern "C" int check_xml();
struct State{unsigned seen=0;bool expat=false;bool foreign=false;};
static int record(dl_phdr_info *object,size_t,void* arg){
    const auto path=object->dlpi_name;
    if(!path || !*path || !strcmp(path,"linux-vdso.so.1"))return 0;
    auto& s=*static_cast<State*>(arg);
    printf("provider=%s\n",path);++s.seen;
    if(!strcmp(path,"/usr/lib/libexpat.so.1"))s.expat=true;
    if(strncmp(path,"/usr/lib/",9)&&strncmp(path,"/pair/",6)&&strcmp(path,"/inspect"))s.foreign=true;
    return 0;
}
int main(int argc,char**argv){
    if(argc!=3)return 64;
    setvbuf(stdout,nullptr,_IOLBF,0);
    const bool vk=!strcmp(argv[2],"vk");
    if(!vk&&strcmp(argv[2],"gl"))return 65;
    void *driver=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if(!driver){fprintf(stderr,"load_failed=%s\n",dlerror());return 11;}
    if(!dlsym(driver,vk?"vk_icdGetInstanceProcAddr":"driDestroyContext"))return 12;
    if(vk){
        auto fn=reinterpret_cast<int(*)(unsigned*)>(dlsym(driver,"vk_icdNegotiateLoaderICDInterfaceVersion"));
        unsigned level=5;
        if(!fn||fn(&level)||!level||level>5)return 13;
        printf("negotiated=%u\n",level);
    }
    State s;
    dl_iterate_phdr(record,&s);
    if(!s.expat||s.foreign)return 14;
    auto xml=dlopen("/pair/xml.so",RTLD_NOW|RTLD_LOCAL);
    if(!xml)return 15;
    auto branch=reinterpret_cast<int(*)()>(dlsym(xml,"check_xml"));
    if(!branch||branch()!=0)return 16;
    if(dlclose(xml)||dlclose(driver))return 17;
    printf("EAGER_PASS file=%s objects=%u\n",argv[1],s.seen);
}
