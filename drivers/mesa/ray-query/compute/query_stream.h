// SPDX-License-Identifier: MIT
#pragma once
#ifdef COMMAND_SAH_LEVELS
#include "leaf_shortcut.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>
namespace cq {
using U=uint32_t;
using Data=std::vector<U>;
inline void require(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
inline float fp(U x){float f;std::memcpy(&f,&x,4);return f;}
inline Data read(const char *name){
    std::ifstream in(name,std::ios::ate|std::ios::binary);
    auto size=in.tellg();
    require(size>0&&size<=512*1024*1024&&size%4==0,"Invalid stream size");
    Data v(size_t(size)/4);
    in.seekg(0);require(bool(in.read((char*)v.data(),size)),"Truncated stream");
    return v;
}
struct Stream {
    struct Tree {U *p,size;bool top;};
    Data data;
    std::vector<Tree> trees;
    U n;
    const U *ray(U i)const{return data.data()+4+20*i;}
    explicit Stream(const char *file):Stream(read(file)){}
    explicit Stream(Data input):data(std::move(input)){
        require(data.size()>=4&&data[0]==0x31525143&&data[3]==data.size(),"Bad stream header");
        n=data[1];size_t pos=4+20ull*n;
        require(n&&pos<data.size()&&data[2]&&data[2]<=65536,"Bad ray count");
        for(U i=0;i<data[2];++i){
            require(pos+4<=data.size(),"Missing tree");
            U size=data[pos],top=data[pos+1];pos+=4;
            require(size>=32&&size+pos<=data.size()&&top<=1,"Bad tree size");
            trees.push_back({data.data()+pos,size,bool(top)});
            pos+=size;
        }
        require(pos==data.size(),"Unexpected trailer");
        for(auto [p,size,top]:trees){
            U leaves=p[9]/4;
            require(leaves>=32&&leaves<=size&&!(leaves&(leaves-1))&&leaves*4==p[9]&&!p[6]&&!p[7],"Bad heap");
            for(U j=16;j<leaves;j+=16)for(U side=0;side<2;++side){
                U link=p[j+12+side],off=link>>2,k=link&3;
                if(link==UINT32_MAX){require(!p[j+14+side],"Active void leaf");continue;}
#ifdef COMMAND_SAH_LEVELS
                if(j<leaves/2){
                    U child=j*2+16*side;
                    // Every underlying child is checked in heap order below.
                    require((k==1&&off==child)||(!top&&command_order::orderedShortcut(
                        link,p[child+12],p[child+13])),"Bad child");
                    continue;
                }
#else
                if(j<leaves/2){require(k==1&&off==j*2+16*side,"Bad child");continue;}
#endif
                U stride=top?32:k==0?12:8;
                require((top?k==2:k==0||k==3)&&off>=leaves&&off+stride<=size&&(off-leaves)%stride==0,"Bad leaf");
                if(top)require(p[off]<trees.size()&&!trees[p[off]].top&&!p[off+1]&&p[off+17]==(off-leaves)/32,"Bad instance");
            }
        }
        for(U i=0;i<n;i++){
            auto r=ray(i);
            require(r[10]<trees.size()&&trees[r[10]].top&&!r[11]&&r[12]<=1&&r[19]<=1,"Bad ray");
        }
    }
    Stream(const Stream&)=delete;
};
struct Counts {
    U total=0,skipped=0,changed=0,hits=0,extra=0,missing=0,ids=0,exactT=0,exactUV=0;
    double dt=0;
    void add(const U *a,const U *b){
        ++total;
        if(a[7]||b[7]){++skipped;changed+=a[7]!=b[7];return;}
        if(*a!=*b){missing+=*a;extra+=*b;return;}
        if(!*a)return;
        ++hits;
        if(std::memcmp(a,b,16)){++ids;return;}
        exactT+=a[4]==b[4];exactUV+=a[5]==b[5]&&a[6]==b[6];
        dt+=std::abs(double(fp(a[4]))-fp(b[4]));
    }
    void print()const{
        std::cout<<" rays="<<total<<" shader="<<skipped<<" shader_changed="<<changed<<" hit_both="<<hits
                 <<" extra="<<extra<<" missing="<<missing<<" other_id="<<ids<<" exact_t="<<exactT
                 <<" exact_uv="<<exactUV<<" mean_dt="<<dt/std::max(1u,hits-ids)<<"\n";
    }
};
inline void compare(const Stream &s,const U* b,const U *ref=nullptr){
    std::map<std::pair<U,U>,Counts> byPass;
    Counts total,shadow;
    U logged=0;
    for(U i=0;i<s.n;i++){
        auto r=s.ray(i),a=ref?ref+i*8:r+12,h=b+i*8;
        byPass[{r[10],r[8]}].add(a,h);total.add(a,h);
        if(r[8]&4)shadow.add(a,h);
        if(!a[7]&&!h[7]&&(*a!=*h||(!(r[8]&4)&&std::memcmp(a,h,16)))&&logged++<12)
            std::cout<<"diff="<<i<<" flags="<<r[8]<<" from="<<a[0]<<","<<a[1]<<","<<a[2]<<","<<a[3]<<","<<fp(a[4])
                     <<" to="<<h[0]<<","<<h[1]<<","<<h[2]<<","<<h[3]<<","<<fp(h[4])<<"\n";
    }
    for(auto &[k,v]:byPass){std::cout<<"tree="<<k.first<<" flags="<<k.second;v.print();}
    std::cout<<"terminate_first";shadow.print();std::cout<<"all";total.print();
}
}
