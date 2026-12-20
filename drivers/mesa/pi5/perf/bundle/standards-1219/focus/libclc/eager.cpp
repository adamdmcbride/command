// SPDX-License-Identifier: MIT
#include <cstdio>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
int main(int argc,char**argv){
  for(char **p=environ;*p;++p) if(!strncmp("LD_",*p,3)) return 64;
  if(argc!=3)return 65;
  auto h=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
  if(!h){fprintf(stderr,"%s\n",dlerror());return 66;}
  if(!dlsym(h,argv[2])){fprintf(stderr,"%s\n",dlerror());return 67;}
  dl_iterate_phdr([](dl_phdr_info* m,size_t,void*){if(m->dlpi_name[0])puts(m->dlpi_name);return 0;},nullptr);
  return dlclose(h)!=0;
}
