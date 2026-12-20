// SPDX-License-Identifier: MIT
#include "linux_probe.hpp"
#include <cassert>
#include <sstream>
#include <unistd.h>
using namespace reset78;
struct Fake {
    int step=0, fail=-1;
    std::optional<Client> find() const {return Client{8,109};}
    U verify(int f) const {assert(f==8); return fail==3?110:109;}
    bool get(int fd,drm_v3d_param p,U &v){
        assert(fd==8 && step<3);
        assert(p==(step==1?DRM_V3D_PARAM_CONTEXT_RESET_COUNTER:DRM_V3D_PARAM_GLOBAL_RESET_COUNTER));
        v=0;
        return step++!=fail;
    }
};
int main(){
    assert(access("/dev/dri", F_OK)<0 && errno==ENOENT);
    assert(!discover());
    auto parse=[](std::string txt){std::istringstream in(txt);return identity(in);};
    std::string driver="drm-driver:\tv3d\n", idline="drm-client-id:\t109\n";
    assert(parse(driver+"x: 0\n"+idline)==109);
    for(auto line:{"","0","2abc","-1","3 4","18446744073709551616"})
        assert(!parse(driver+"drm-client-id: "+line+"\n"));
    for(auto line:{driver,idline,driver+driver+idline,driver+idline+idline,"drm-driver: vc4\n"+idline})
        assert(!parse(line));
    Client c;
    assert(c.add(8,109) && c.add(4,109) && c.add(5,109) && c.fd==4 && c.number==109);
    assert(!c.add(6,110) && !c.add(7,{}));
    for(int fail=-1;fail<4;++fail){
        Fake f{0,fail};
        assert(bool(sample(f))==(fail<0));
    }
    int refused=0;
    constexpr int end = int(final_index);
    for(int pos=-1;pos<=end;++pos){
        for(int kind=0;kind<10;++kind){
            Guard g;
            for(int i=0;i<=end;++i){
                auto stamp=i==end?draws:1u+i/3;
                auto stage=i==end?Stage::closed:static_cast<Stage>(i%3);
                U t=100+i*10;
                std::optional<Sample> s=Sample{109,0,0,0,t,t+1};
                if(i==pos){
                    switch(kind){
                    case 0:s.reset();break;
                    case 1:s->global_before=1;break;
                    case 2:s->attributed=1;break;
                    case 3:s->global_after=1;break;
                    case 4:s->client=i?110:0;break;
                    case 5:s->begin_us=i?1:0;break;
                    case 6:s->end_us=t-1;break;
                    case 7:stamp++;break;
                    case 8:stage=i==end?Stage::before:Stage::closed;break;
                    case 9:s->global_before=s->global_after=s->attributed=1;break;
                    }
                }
                bool ok=g.accept(stamp,stage,s);
                if(i==pos){
                    assert(!ok && !g.complete());
                    assert(!g.accept(i==end?draws:1u+i/3,i==end?Stage::closed:static_cast<Stage>(i%3),Sample{109,0,0,0,t,t+1}));
                    ++refused;
                    break;
                }
                assert(ok && g.complete()==(i==end));
            }
            if(pos==-1){
                assert(!g.accept(draws,Stage::closed,Sample{109,0,0,0,2000,2001}) && !g.complete());
                break;
            }
        }
    }
    printf("SYNTHETIC_PASS stages=%u rejected=%d fail_latched=1 request=0x%lx no_device=1\n",final_index+1,refused,(unsigned long)DRM_IOCTL_V3D_GET_PARAM);
}
