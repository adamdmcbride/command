// SPDX-License-Identifier: MIT
#pragma once
#include "reset.hpp"
#include <dirent.h>
#include <algorithm>
#include <fstream>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <ctime>
#include <cerrno>
#include <pthread.h>
#include <sched.h>
#include <vector>
#include <cstdlib>
#include "uapi/v3d_drm.h"

namespace reset78 {
// Retain the first failing operation only. Never report paths, contents or a guessed ID.
struct Failure {
    const char *operation = nullptr;
    int fd = -1, error = 0;
    unsigned read = 0;
    U client = 0, counters[3] = {};
    unsigned completed = 0;
    void record(const char *why, int f=-1, int code=0) {
        if(!operation){operation=why; fd=f; error=code;}
    }
};
inline void note(Failure *why,const char *op,int fd=-1,int code=0) {
    if(why) why->record(op,fd,code);
}
static_assert(sizeof(drm_v3d_get_param)==16 && DRM_V3D_PARAM_GLOBAL_RESET_COUNTER==15 &&
              DRM_V3D_PARAM_CONTEXT_RESET_COUNTER==16);
inline std::optional<U> identity(std::istream &in) {
    std::string row;
    U client = 0;
    bool v3d = false;
    while(std::getline(in,row)) {
        std::string_view key(row);
        auto pos=key.find(':');
        if(pos==key.npos) continue;
        auto val=key.substr(pos+1);
        key=key.substr(0,pos);
        val.remove_prefix(std::min(val.size(),val.find_first_not_of(" \t")));
        if(key=="drm-driver") {
            if(v3d || val!="v3d") return {};
            v3d=true;
        } else if(key=="drm-client-id") {
            if(client || val.empty())return {};
            auto r=std::from_chars(val.data(),val.data()+val.size(),client);
            if(r.ec!=std::errc{} || r.ptr!=val.data()+val.size() || !client)return {};
        }
    }
    if(in.bad() || !in.eof() || !v3d || !client)return {};
    return client;
}
inline std::optional<U> id(int fd,Failure *why=nullptr) {
    struct stat st{};
    if(fstat(fd,&st)){note(why,"device_stat",fd,errno);return {};}
    if(!S_ISCHR(st.st_mode) || major(st.st_rdev)!=226 || minor(st.st_rdev)!=128){
        note(why,"wrong_node",fd);return {};
    }
    errno=0;
    std::ifstream in("/proc/thread-self/fdinfo/"+std::to_string(fd));
    if(!in){note(why,"fdinfo_open",fd,errno);return {};}
    auto result=identity(in);
    if(!result) note(why,in.bad()?"fdinfo_read":"fdinfo_fields",fd);
    return result;
}
// Alias fds from EGL, GL and the loader are allowed only on the same DRM file.
struct Client {
    int fd=-1;
    U number=0;
    std::vector<int> aliases{};
    bool add(int f,std::optional<U> n) {
        if(!n || !*n || (number && *n!=number))return false;
        if(fd<0 || f<fd)fd=f;
        aliases.push_back(f);
        number=*n;
        return true;
    }
};
// Snapshot the V3DV instance first. vkCreateDevice opens one new render
// client for the logical device. Retain and require the complete original
// alias set. More than one new DRM identity is ambiguous and refused.
inline std::optional<Client> physical;
struct Selection {
    Client original, selected;
    bool add(int fd, std::optional<U> n) {
        if (physical && n==physical->number) return original.add(fd,n);
        return selected.add(fd,n);
    }
    bool complete() {
        if (!physical) return original.aliases.empty();
        std::sort(original.aliases.begin(),original.aliases.end());
        return original.number==physical->number &&
               original.aliases==physical->aliases &&
               selected.fd>=0 && selected.number!=original.number &&
               std::none_of(selected.aliases.begin(),selected.aliases.end(),[&](int f) {
                   return std::binary_search(original.aliases.begin(),original.aliases.end(),f);
               });
    }
};
inline std::optional<Client> discover(Failure *why=nullptr) {
    DIR *dir=opendir("/proc/thread-self/fd");
    if(!dir){note(why,"directory_open",-1,errno);return {};}
    Selection roles;
    auto &selected=roles.selected;
    bool ok=false;
    for(;;) {
        errno=0;
        auto ent=readdir(dir);
        if(!ent){ ok=errno==0; if(!ok)note(why,"directory_read",-1,errno); break; }
        std::string_view field(ent->d_name);
        if(field=="." || field=="..")continue;
        int fd;
        auto r=std::from_chars(field.data(),field.data()+field.size(),fd);
        if(r.ec!=std::errc{} || r.ptr!=field.data()+field.size() || fd<0){
            note(why,"invalid_number");break;
        }
        struct stat st{};
        if(fstat(fd,&st)){note(why,"scan_stat",fd,errno);break;}
        if(!S_ISCHR(st.st_mode) || major(st.st_rdev)!=226)continue;
        if(!roles.add(fd,id(fd,why))){note(why,"client_conflict",fd);break;}
    }
    if(closedir(dir)){note(why,"directory_close",-1,errno);return {};}
    if(!ok || !roles.complete() || selected.fd<0){note(why,"no_client");return {};}
    std::sort(selected.aliases.begin(),selected.aliases.end());
    if(std::adjacent_find(selected.aliases.begin(),selected.aliases.end())!=selected.aliases.end()){
        note(why,"duplicate_fd");return {};
    }
    return selected;
}
inline U now_us() {
    timespec t{};
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return U(t.tv_sec)*1000000+U(t.tv_nsec)/1000;
}
template<class Read> std::optional<Sample> sample(Read &reader) {
    auto c=reader.find();
    if(!c)return {};
    Sample s{c->number,0,0,0,now_us(),0};
    if(!reader.get(c->fd,DRM_V3D_PARAM_GLOBAL_RESET_COUNTER,s.global_before) ||
       !reader.get(c->fd,DRM_V3D_PARAM_CONTEXT_RESET_COUNTER,s.attributed) ||
       !reader.get(c->fd,DRM_V3D_PARAM_GLOBAL_RESET_COUNTER,s.global_after))return {};
    s.end_us=now_us();
    if(reader.verify(c->fd)!=c->number)return {};
    return s;
}
// Take a fresh table per boundary. Only this joined worker detaches its
// file table. EGL and all GET_PARAM operations stay on the calling thread.
inline std::optional<Client> snapshot(Failure &why) {
    struct Work {
        Failure &why;
        std::optional<Client> result;
    } work{why,{}};
    pthread_t thread;
    auto scan=[](void *arg) -> void * {
        auto &w=*static_cast<Work *>(arg);
        if(unshare(CLONE_FILES)!=0) w.why.record("table_snapshot",-1,errno);
        else w.result=discover(&w.why);
        return nullptr;
    };
    if(int rc=pthread_create(&thread,nullptr,scan,&work)){
        why.record("worker_start",-1,rc);return {};
    }
    if(int rc=pthread_join(thread,nullptr)){
        // Stack-borrowing worker may still be running. Never resume the client.
        std::fprintf(stderr,"RESET_FATAL operation=worker_join errno=%d\n",rc);
        std::_Exit(2);
    }
    if(!work.result) why.record("worker_empty");
    return std::move(work.result);
}
inline bool live(const Client &c,Failure &why) {
    for(int f:c.aliases){
        if(id(f,&why)!=c.number){why.record("live_changed",f);return false;}
    }
    return true;
}
struct Kernel {
    Failure why;
    std::optional<Client> before;
    const Client *find() {
        before=snapshot(why);
        if(!before)return nullptr;
        why.client=before->number;
        return live(*before,why) ? &*before : nullptr;
    }
    std::optional<U> verify(int fd) {
        if(!before || before->fd!=fd){why.record("selection_changed",fd);return {};}
        auto after=snapshot(why);
        if(!after)return {};
        if(after->number!=before->number || after->aliases!=before->aliases){
            why.record("table_changed",fd);return {};
        }
        if(!live(*after,why))return {};
        return after->number;
    }
    bool get(int fd,drm_v3d_param p,U &out) {
        ++why.read;
        drm_v3d_get_param arg{};
        arg.param=p;
        int rc=ioctl(fd,DRM_IOCTL_V3D_GET_PARAM,&arg);
        if(rc!=0){why.record("reset_read",fd,rc<0?errno:0);return false;}
        if(arg.param!=unsigned(p) || arg.pad){why.record("reset_reply",fd);return false;}
        if(why.completed<3)why.counters[why.completed++]=arg.value;
        out=arg.value;
        return true;
    }
};
inline bool check(Guard &g,unsigned draw,Stage stage) {
    Kernel k;
    auto result=sample(k);
    if(!result){
        const Failure &w=k.why;
        auto n=[](U x){return static_cast<unsigned long long>(x);};
        std::fprintf(stderr,"RESET_REASON operation=%s fd=%d errno=%d read=%u "
                     "observed_id=%llu completed=%u values=%llu,%llu,%llu mono_us=%llu\n",
                     w.operation?w.operation:"client_changed",w.fd,w.error,w.read,
                     n(w.client),w.completed,n(w.counters[0]),n(w.counters[1]),
                     n(w.counters[2]),n(now_us()));
    }
    return checkpoint(g,draw,stage,result);
}
}
