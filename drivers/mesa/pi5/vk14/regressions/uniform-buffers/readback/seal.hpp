// SPDX-License-Identifier: MIT
#pragma once
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <fstream>
#include <sstream>
namespace stage40 {
constexpr char dir[]="/run/command-clear40";
inline bool metadata(const struct stat &s,unsigned long flags,uid_t uid,bool executable){
    return uid==1000 && s.st_uid==uid && S_ISREG(s.st_mode) &&
           !(s.st_mode&(0222|S_ISUID|S_ISGID)) && (s.st_mode&0400) &&
           bool(s.st_mode&0100)==executable && (executable||!(s.st_mode&0111)) &&
           (flags&ST_RDONLY) && !(flags&ST_NOEXEC);
}
inline bool mounted(const std::string &target){
    std::ifstream file("/proc/self/mountinfo");
    std::string row;
    unsigned exact=0,parent=0;
    while(std::getline(file,row)){
        std::istringstream f(row);
        std::string x,m,opts;
        if(!(f>>x>>x>>x>>x>>m>>opts))return false;
        if(m!=dir&&m!=target)continue;
        if(m==target)++exact;
        else if(opts.rfind("ro,",0)==0||opts=="ro")++parent;
    }
    return file.eof()&&!file.bad()&&exact<=1&&parent<=1&&(exact||parent);
}
inline bool sealed(const char*path,bool exec,struct stat &s){
    struct statvfs v{};
    return !lstat(path,&s)&&!statvfs(path,&v)&&metadata(s,v.f_flag,geteuid(),exec)&&mounted(path);
}
inline bool same(const struct stat &a,const struct stat &b){
    return a.st_dev==b.st_dev && a.st_ino==b.st_ino && a.st_size==b.st_size;
}
inline bool verify(){
    constexpr const char *names[]={"/run/command-clear40/device","/run/command-clear40/icd.json","/run/command-clear40/driver.so"};
    static struct stat recorded[3]{};
    static bool pinned=false;
    struct stat st{};
    if(geteuid()!=1000||getegid()!=1000||getgid()!=getegid())return false;
    for(auto d:{"/run",dir}) if(lstat(d,&st)||!S_ISDIR(st.st_mode))return false;
    for(unsigned i=0;i<3;i++){
        if(!sealed(names[i],!i,st)||(pinned&&!same(st,recorded[i])))return false;
        recorded[i]=st;
    }
    pinned=true;
    return !stat("/proc/self/exe",&st)&&same(st,recorded[0]);
}
}
