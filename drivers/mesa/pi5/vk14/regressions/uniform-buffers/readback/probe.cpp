// SPDX-License-Identifier: MIT
#if defined(COMMAND_EGL_TRACE_ONLY) || defined(REFERENCE)
#error Hardware checks require the protected client
#endif
#include "pin.hpp"
namespace {
using namespace clear_gate;
Roles roles;
Guard guard;
std::optional<U> ticks(const Client &c){
    std::ifstream file("/proc/thread-self/fdinfo/"+std::to_string(c.fd));
    return clear_observer::read_compute(file,c.number);
}
bool observe(unsigned index,unsigned stamp,unsigned phase){
    if(roles.step!=index)return false;
    Kernel k;
    auto s=sample(k);
    if(!s || !k.before || !live(*k.before,k.why) || (physical&&!live(*physical,k.why)))return false;
    auto ns=ticks(*k.before);
    auto prior=physical?ticks(*physical):ns;
    if(!ns || !prior || !roles.bind(*s,*k.before,*ns,*prior))return false;
    if(index<2)return true;
    return checkpoint(guard,stamp,static_cast<Stage>(phase),s) && (index!=32||guard.complete());
}
}
bool bind_physical(){return observe(0,0,0);}
bool bind_logical(){return observe(1,0,0);}
bool stage_checkpoint(unsigned stamp,unsigned phase){
    if(!stamp||stamp>10||phase>3||(phase==3&&stamp!=10))return false;
    return observe(2+(stamp-1)*3+phase,stamp,phase);
}
