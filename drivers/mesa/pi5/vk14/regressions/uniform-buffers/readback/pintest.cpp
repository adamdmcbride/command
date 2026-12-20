// SPDX-License-Identifier: MIT
#include "pin.hpp"
#include "seal.hpp"
#include <cassert>
using namespace clear_gate;
static bool sequence(int at,int fault){
    physical.reset();
    Roles g;
    for(int i=0;i<33;i++){
        Client c=i ? Client{7,45,{7,8}} : Client{5,24,{5,6}};
        U tick=i<2?0:100+i;
        U prior=0;
        Sample s{c.number,0,0,0,U(i*2+1),U(i*2+2)};
        if(at==i)switch(fault){
            case 0: s.attributed=1;break;
            case 1: s.global_before=1;break;
            case 2: s.global_after=1;break;
            case 3: s.client++;break;
            case 4: c.aliases.clear();break;
            case 5: prior++;break;
            case 6: c.aliases.push_back(c.aliases.back());break;
            case 7: s.begin_us=0;break;
            case 8: c.number=s.client=24;break;
            case 9: c.aliases.pop_back();break;
            case 10: tick=0;break;
        }
        if(!g.bind(s,c,tick,prior)){
            assert(at==i&&g.failed&&!g.bind(s,c,tick,prior));return false;
        }
    }
    return g.step==33;
}
int main(){
    assert(sequence(-1,0));unsigned n=0;
    for(int i=0;i<33;i++)for(int j=0;j<=10;j++){
        if((j==8&&!i)||(j==9&&i<2)||(j==10&&i<3))continue;
        assert(!sequence(i,j));n++;
    }
    using namespace stage40;
    unsigned checks=0;
    for(bool x:{false,true}){
        struct stat st{};
        st.st_mode=S_IFREG|(x?0555:0444);
        st.st_uid=1000;
        assert(metadata(st,ST_RDONLY,1000,x));
        for(auto uid:{0u,501u,65534u,1001u}){assert(!metadata(st,ST_RDONLY,uid,x));checks++;}
        for(auto mode:{0200,0020,0002,S_ISUID,S_ISGID}){
            auto bad=st;bad.st_mode|=mode;
            assert(!metadata(bad,ST_RDONLY,1000,x));checks++;
        }
        assert(!metadata(st,0,1000,x)&&!metadata(st,ST_RDONLY|ST_NOEXEC,1000,x));
        assert(!metadata(st,ST_RDONLY,1000,!x));checks+=3;
        auto bad=st;bad.st_mode=S_IFLNK|0555;assert(!metadata(bad,ST_RDONLY,1000,x));checks++;
        bad=st;bad.st_ino++;assert(!same(st,bad));checks++;
    }
    printf("PIN_PASS observations=33 faults=%u metadata=%u\n",n,checks);
}
