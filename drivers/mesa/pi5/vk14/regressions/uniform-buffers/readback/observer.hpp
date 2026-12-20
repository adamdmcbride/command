// SPDX-License-Identifier: MIT
#pragma once
#define VOTE_STAMPS 10
#include "roles.hpp"
#include <sstream>

namespace clear_observer {
using namespace reset78;
// Each snapshot is checked against the original thread's fdinfo. Only
// the V3D identity and compute counter are retained.
inline std::optional<U> read_compute(std::istream& file, U client) {
    std::optional<U> ns;
    U seen=0;
    bool v3d=false;
    for (std::string line;std::getline(file,line);) {
        std::istringstream fields(line);
        std::string key, value, units, extra;
        if(!(fields>>key)) continue;
        if(key!="drm-driver:" && key!="drm-client-id:" && key!="drm-engine-csd:") continue;
        if(!(fields>>value)) return {};
        if(key=="drm-driver:") {
            if(v3d || value!="v3d" || (fields>>extra)) return {};
            v3d=true;
            continue;
        }
        U n=0;
        auto r=std::from_chars(value.data(),value.data()+value.size(),n);
        if(r.ec!=std::errc{} || r.ptr!=value.data()+value.size())return {};
        if(key=="drm-client-id:"){
            if(seen || !n || (fields>>extra))return {};
            seen=n;
        } else {
            if(ns || !(fields>>units) || units!="ns" || (fields>>extra))return {};
            ns=n;
        }
    }
    return (file.eof() && !file.bad() && v3d && seen && seen==client) ? ns : std::nullopt;
}
struct Witness {
    std::optional<Client> submitting;
    U previous_end=0, baseline=0, last=0;
    unsigned next=0;
    bool stopped=false;

    bool accept(unsigned step,const Client& c, const Sample& s,U render) {
        if(stopped) return false;
        stopped=true;
        if(step!=next || step>4 || c.fd<0 || c.number!=s.client || !s.client ||
           c.aliases.empty() || c.aliases.front()!=c.fd || !s.begin_us ||
           s.begin_us<=previous_end || s.end_us<s.begin_us ||
           s.global_before || s.attributed || s.global_after) return false;
        if(step==0) {
            if(physical) return false;
            physical=c;
        } else {
            if(!physical || physical->number==s.client) return false;
            if(step==1) {
                submitting=c;
                baseline=render;
            } else if(!submitting || c.number!=submitting->number || c.aliases!=submitting->aliases ||
                      render<last || render<=baseline) return false;
            last=render;
        }
        previous_end=s.end_us;
        next++;
        stopped=false;
        return true;
    }
    bool observe(unsigned step) {
        Kernel k{};
        auto s=sample(k);
        if(!s || !k.before) return false;
        const auto &c=*k.before;
        std::ifstream file("/proc/thread-self/fdinfo/"+std::to_string(c.fd));
        auto ns=read_compute(file,s->client);
        if(!ns || !live(c,k.why) || (physical && !live(*physical,k.why)))return false;
        std::printf("sample=%u fd=%d id=%llu aliases=%zu begin=%llu end=%llu resets=%llu/%llu/%llu render_ns=%llu\n",
            step,c.fd,(unsigned long long)s->client,c.aliases.size(),
            (unsigned long long)s->begin_us,(unsigned long long)s->end_us,
            (unsigned long long)s->global_before,(unsigned long long)s->attributed,
            (unsigned long long)s->global_after,(unsigned long long)*ns);
        if(std::fflush(stdout))return false;
        return accept(step,c,*s,*ns);
    }
};
} // namespace clear_observer
