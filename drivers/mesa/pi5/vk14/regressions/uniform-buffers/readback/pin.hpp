// SPDX-License-Identifier: MIT
#pragma once
#include "observer.hpp"
namespace clear_gate {
using namespace reset78;
struct Roles {
    std::optional<Client> submit;
    U baseline=0,last=0,physical_ticks=0,last_us=0;
    unsigned step=0;
    bool failed=false;
    bool bind(const Sample &s,const Client &c,U ns,U original_ticks){
        if(failed)return false;
        failed=true;
        if(step>32 || !s.client || !s.begin_us || s.begin_us<last_us || s.end_us<s.begin_us ||
           s.global_before || s.attributed || s.global_after || s.client!=c.number ||
           c.aliases.empty() || c.fd<0 || c.fd!=c.aliases.front() ||
           !std::is_sorted(c.aliases.begin(),c.aliases.end()) ||
           std::adjacent_find(c.aliases.begin(),c.aliases.end())!=c.aliases.end())return false;
        if(!step){
            if(physical || original_ticks!=ns)return false;
            physical=c;
            physical_ticks=ns;
        }else{
            if(!physical || physical->number==c.number || original_ticks!=physical_ticks)return false;
            if(step==1){submit=c;baseline=ns;}
            else if(!submit || submit->number!=c.number || submit->aliases!=c.aliases ||
                    ns<last || (step==32 && ns<=baseline))return false;
            last=ns;
        }
        ++step;last_us=s.end_us;failed=false;
        return true;
    }
};
}
