// SPDX-License-Identifier: MIT
// Reference encoder for offline tests on trusted CQR captures.
#pragma once
#include "query_stream.h"
#include <limits>
namespace cq::compact_reference {
using namespace std;
struct Box { float lo[3],hi[3]; U link,mask; };

// Upper levels of the binary heap. Each axis stores the lower endpoint of
// the parent, a scale, and three offsets. The fourth offset is always 0.
// The child indices are implicit. Leave the final two levels uncompressed.
struct Pair {
    float base[3]{};
    int8_t exponent[3]{};
    uint8_t reserved{};
    U bits[3]{};
    uint8_t mask[2]{};
    uint8_t pad[2]{};
    float at(int a, U x) const {return base[a]+ldexp(float(x),exponent[a]);}
    Box decode(U word, U i) const {
        Box b{};
        b.mask=mask[i];
        b.link=((word*2+i*16)<<2)|1;
        for(int a=0;a<3;++a){
            U v=bits[a];
            b.lo[a]=at(a,(v>>30)==i?0:(v&1023));
            b.hi[a]=at(a,(v>>(10+10*i))&1023);
        }
        return b;
    }
    bool pack(U word,Box left,Box right){
        Box b[]={left,right};
        for(U i=0;i<2;i++){
            if(b[i].mask>255)return false;
            mask[i]=uint8_t(b[i].mask);
            if(mask[i] && b[i].link!=(((word*2+16*i)<<2)|1))return false;
        }
        if(!mask[0]&&!mask[1])return true;
        for(U i=0;i<2;i++)if(!mask[i])b[i]=b[1-i];
        for(int a=0;a<3;a++){
            for(auto &v:b)if(!isfinite(v.lo[a])||!isfinite(v.hi[a])||v.lo[a]>v.hi[a])return false;
            U anchor=b[0].lo[a]>b[1].lo[a];
            base[a]=b[anchor].lo[a];
            float hi=max(b[0].hi[a],b[1].hi[a]);
            double span=double(hi)-base[a];
            int e=span==0?-126:max(-126,ilogb(span)-9);
            if(ldexp(1023.,e)<span)++e;
            // When a small positive upper endpoint is lost in the difference,
            // leave room for one extra step past zero.
            if(e<=117 && base[a]+ldexp(1023.f,e)<hi)++e;
            if(e>117)return false;
            exponent[a]=int8_t(e);
            auto grid=[&](float x){return ldexp(double(x)-base[a],-e);};
            float other=b[1-anchor].lo[a];
            U lo=U(min(1023.,floor(grid(other))));
            while(lo&&at(a,lo)>other)--lo;
            bits[a]=(anchor<<30)|lo;
            for(U i=0;i<2;i++){
                U h=U(min(1023.,ceil(grid(b[i].hi[a]))));
                while(h<1023 && at(a,h)<b[i].hi[a])++h;
                bits[a]|=h<<(10+10*i);
            }
        }
        for(U i=0;i<2;i++){
            Box v=decode(word,i);
            for(int a=0;a<3;a++)if(!isfinite(v.hi[a])||!isfinite(v.lo[a])||
                v.lo[a]>b[i].lo[a]||v.hi[a]<b[i].hi[a])return false;
        }
        return true;
    }
};
static_assert(sizeof(Pair)==32);

// Recreate the driver's sidecar independently of the GPU construction
// kernel. Full precision pairs stay in place, including any leaf shortcuts.
inline size_t words(const Stream::Tree& tree) {
    return !tree.top && tree.p[9]/64u>=512u ? size_t(tree.p[9]/64u)*2 : 0;
}
inline U append(const Stream::Tree& tree,U* dst) {
    dst[10]=dst[11]=0;
    if(!words(tree))return 0;
    const U start=(tree.size+3u)&~3u;
    dst[10]=start/4;
    dst[11]=tree.p[9]/256;
    U used=0;
    for(U i=1;i<dst[11];++i){
        U *out=dst+start+8*i;
        std::fill_n(out,8,0u);
        const U *src=tree.p+16*i;
        Box b[2]{};
        for(U k=0;k<2;++k){
            std::memcpy(b[k].lo,src+6*k,12);
            std::memcpy(b[k].hi,src+6*k+3,12);
            b[k].link=src[12+k];b[k].mask=src[14+k];
        }
        Pair pair{};
        if((!b[0].mask&&!b[1].mask)|| (b[0].mask&&b[0].mask!=255)||
           (b[1].mask&&b[1].mask!=255)||!pair.pack(16*i,b[0],b[1]))continue;
        std::memcpy(out,pair.base,12);
        for(U j=0;j<3;++j){
            out[3]|=U(pair.exponent[j]+127)<<(8*j);
            out[4+j]=pair.bits[j];
        }
        out[3]|=U(b[0].mask!=0)<<24|U(b[1].mask!=0)<<25;
        ++used;
    }
    return used;
}
} // namespace cq::compact_reference
