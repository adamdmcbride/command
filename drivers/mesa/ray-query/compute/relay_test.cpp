// SPDX-License-Identifier: MIT
// Pure host tests for capture, transport layout, exact keys, and candidate handling.
#include "query_stream.h"
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <vulkan/vulkan.h>
static void record(const char*,...) {}
#include "query_snapshot.h"
#include "relay_cache.h"
using namespace cq;
int main() try {
    QuerySnapshot scene;
    // A synthetic two-level tree, one instance and one triangle.
    auto topOffset=scene.reserve(0x1111,4*64)/4;
    auto bottomOffset=scene.reserve(0x2222,4*44)/4;
    Data words(QuerySnapshot::treeStart+128);
    auto p=words.data(),t=p+topOffset,b=p+bottomOffset;
    t[6]=0x1111;b[6]=0x2222;t[9]=b[9]=128;
    t[28]=130;b[28]=128;t[29]=b[29]=UINT32_MAX;
    t[30]=b[30]=255;t[32]=b[6];b[41]=0xfeed;
    p[0]=3;
    auto a=p+4,other=a+20,candidate=other+20;
    a[9]=255;a[10]=t[6];
    std::copy_n(a,12,other);
    std::copy_n(a,12,candidate);
    constexpr U mask=2*QuerySnapshot::limit-1;
    U slot=RelayCache::hash(a)&mask;
    for(U i=1;i<1u<<25;i++){
        other[0]=i;
        if((RelayCache::hash(other)&mask)==slot)break;
    }
    require(other[0]&&(RelayCache::hash(other)&mask)==slot,"collision fixture");
    candidate[8]=4;
    Stream input(scene.pack(p));
    require(input.n==3&&input.trees.size()==2&&!input.ray(0)[10]&&
        input.trees[0].p[32]==1&&!input.trees[1].p[41],"relocation");
    Data reply(24);
    reply[0]=1;reply[7]=2;reply[23]=1;
    RelayCache::publish(scene,p,input.data,reply);
    auto table=p+QuerySnapshot::table;
    require(p[1]==3&&table[slot]==4&&table[(slot+1)&mask]==24&&
        a[12]==1&&a[19]==2&&other[12]==0,"collision or facing");
    require(std::count_if(table,table+mask+1,[](U i){return i!=0;})==2,"cached shader candidate");
    std::copy_n(other,12,candidate+20);
    p[0]++;
    Stream delta(scene.pack(p,p[1]));
    require(delta.n==1&&delta.ray(0)[0]==other[0],"dependent batch");
    auto reject=[&](const Data &bad){
        try{RelayCache::publish(scene,p,delta.data,bad);}
        catch(const std::runtime_error &){return;}
        throw std::runtime_error("invalid reply accepted");
    };
    reject({});reject({1,1,0,0,0,0,0,0});reject({0,0,0,0,0,0,0,2});
    RelayCache::publish(scene,p,delta.data,Data(8));
    require(p[1]==4&&table[(slot+2)&mask]==0,"duplicate key");
    auto row=candidate+40;
    std::copy_n(a,12,row);
    row[8]=16;p[0]=5;
    Stream more(scene.pack(p,4));
    Data answer(8),trail(16);
    answer[7]=4; // one suspended query, no opaque hit at completion
    trail[8]=1;trail[15]=2;
    auto invalid=[&](const Data &bad,const Data &events){
        try{RelayCache::publish(scene,p,more.data,bad,events);}
        catch(const std::runtime_error &){
            require(p[1]==4&&!row[19]&&!scene.eventCount,"partial publication");
            return;
        }
        throw std::runtime_error("bad candidate accepted");
    };
    invalid(answer,{});
    invalid(Data(8),trail);
    Data bad=trail;
    bad[9]=1;invalid(answer,bad);
    bad=trail;bad[8]=0;invalid(answer,bad);
    bad=trail;bad[15]=4;invalid(answer,bad);
    bad=trail;bad[12]=0x7fc00000;invalid(answer,bad);
    bad=answer;bad[7]=5;invalid(bad,trail);
    bad=answer;bad[7]=64;invalid(bad,Data(16*16));
    RelayCache::publish(scene,p,more.data,answer,trail);
    auto stored=p+QuerySnapshot::events;
    require(p[1]==5&&row[19]==4&&scene.eventCount==1&&
        std::equal(trail.begin(),trail.end(),stored),"candidate publication");
    auto second=row+20;
    std::copy_n(a,12,second);
    second[8]=32;p[0]=6;
    Stream next(scene.pack(p,5));
    answer[7]=8;trail.resize(32);trail[24]=1;trail[0]=1;
    RelayCache::publish(scene,p,next.data,answer,trail);
    require(p[1]==6&&second[19]==(64|8)&&scene.eventCount==3&&
        std::equal(trail.begin(),trail.end(),stored+16)&&stored[15]==2,"dependent events");
    // Exercise the largest legal chain and fail the following row. A bad
    // final record must not publish any of the batch or consume arena slots.
    auto third=second+20;
    std::copy_n(a,12,third);
    std::copy_n(a,12,third+20);
    third[8]=64;third[28]=128;p[0]=8;
    Stream pair(scene.pack(p,6));
    const U maximum=relay_layout::maxEvents;
    Data chain(maximum*16);
    for(U j=0;j<maximum;++j)chain[16*j+8]=1;
    Data two(16);two[7]=4*maximum;two[8]=2;
    bool failed=false;
    try{RelayCache::publish(scene,p,pair.data,two,chain);}
    catch(const std::runtime_error &){failed=true;}
    require(failed&&p[1]==6&&scene.eventCount==3&&!third[19],"partial candidate batch");
    two[8]=0;
    RelayCache::publish(scene,p,pair.data,two,chain);
    require(p[1]==8&&third[19]==(3u<<6|maximum<<2)&&scene.eventCount==3+maximum&&
        std::equal(chain.begin(),chain.end(),stored+48),"maximum event chain");
    std::cout<<"relay cache passed\n";
} catch(const std::exception &e) {
    std::cerr<<e.what()<<"\n";return 1;
}
