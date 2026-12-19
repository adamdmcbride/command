// SPDX-License-Identifier: MIT
// Optional proof-build diagnostic. Capture one presented frame with stable
// acceleration structures. Rebuilds within a frame need separate captures.
// Store only initialized traversal fields. Replace addresses by tree indices.
#ifdef COMMAND_QUERY_RELAY
#include "relay_layout.h"
#endif
struct QuerySnapshot {
#ifdef COMMAND_QUERY_RELAY
    static constexpr uint32_t limit=1u<<19, table=4+20*limit, stats=table+2*limit;
    static constexpr uint32_t events=stats+4+4*32, eventLimit=relay_layout::eventLimit;
    static constexpr uint32_t treeStart=events+eventLimit*16;
    uint32_t eventCount=0;
#else
    static constexpr uint32_t limit=1u<<22;
    static constexpr uint32_t treeStart=4+20*limit;
#endif
    static constexpr uint32_t words=treeStart+(1u<<25);
    struct Slot { uint32_t offset,size; };
    std::map<VkDeviceAddress,Slot> slots;
    std::mutex lock;
    uint32_t used=treeStart,frame=0,target=0;
    bool overflow=false;
    const char *path=nullptr;
    void configure() {
        const char *n=std::getenv("COMMAND_CAPTURE_FRAME");
        path=std::getenv("COMMAND_CAPTURE_PATH");
        if(n&&path&&*path) {
            char *end=nullptr;
            auto v=std::strtoul(n,&end,10);
            if(v&&!*end&&v<=10000)target=uint32_t(v);
        }
    }
    // Offsets refer to the build's destination address, never an application
    // handle. Reuse the same slot for updates that fit the reservation.
    VkDeviceSize reserve(VkDeviceAddress address,VkDeviceSize bytes) {
        std::lock_guard<std::mutex> guard(lock);
        auto &s=slots[address];
        if(bytes>4ull*s.size){
            if(bytes%4||bytes>4ull*(words-used)) { overflow=true;return 0; }
            s={used,uint32_t(bytes/4)};
            used+=s.size;
        }
        return 4ull*s.offset;
    }
    using Data=std::vector<uint32_t>;
    static uint64_t addr(const uint32_t *p) {return p[0]|(uint64_t(p[1])<<32);}
    Data pack(const uint32_t *p, uint32_t first=0) {
        std::lock_guard<std::mutex> guard(lock);
        if(overflow||first>=p[0]||p[0]>limit)throw std::runtime_error("empty or oversized capture");
        Data out{0x31525143,p[0]-first,0,0};
        out.insert(out.end(),p+4+20*first,p+4+20*p[0]);
        std::vector<std::pair<uint64_t,bool>> order;
        std::map<uint64_t,uint32_t> ids;
        auto index=[&](uint64_t a,bool top){
            if(!a)throw std::runtime_error("null tree");
            auto [it,fresh]=ids.emplace(a,uint32_t(order.size()));
            if(fresh)order.emplace_back(a,top);
            if(order[it->second].second!=top)throw std::runtime_error("conflicting level");
            return it->second;
        };
        for(uint32_t i=4;i<out.size();i+=20){
            out[i+10]=index(addr(&out[i+10]),true);
            out[i+11]=0;
        }
        for(size_t t=0;t<order.size();t++){
            auto [key,top]=order[t];
            auto s=slots.at(key);
            auto b=p+s.offset;
            if(s.size<32||addr(b+6)!=key||b[9]%64||b[9]<128||b[9]>s.size*4)
                throw std::runtime_error("tree header");
            uint32_t leaves=b[9]/4;
            Data tree(leaves,0);
            std::copy_n(b,6,tree.begin());
            tree[8]=b[8];tree[9]=b[9];
            std::copy(b+16,b+leaves,tree.begin()+16);
            for(uint32_t i=leaves/2;i<leaves;i+=16)for(int side=0;side<2;side++){
                uint32_t link=b[i+12+side];
                if(link==UINT32_MAX)continue;
                uint32_t off=link>>2,kind=link&3;
                uint32_t stride=top?32:kind==0?12:8;
                if((top?kind!=2:kind!=0&&kind!=3)||off<leaves||off>s.size-stride||(off-leaves)%stride)
                    throw std::runtime_error("invalid leaf");
                if(tree.size()<off+stride)tree.resize(off+stride);
                auto d=tree.data()+off;
                if(top){
                    d[0]=index(addr(b+off),false);
                    std::copy_n(b+off+2,14,d+2);
                    std::copy_n(b+off+17,13,d+17);
                }else{
                    std::copy_n(b+off,stride,d);
                    if(kind==0)d[9]=0;
                }
            }
            out.insert(out.end(),{uint32_t(tree.size()),uint32_t(top),0,0});
            out.insert(out.end(),tree.begin(),tree.end());
        }
        out[2]=uint32_t(order.size());out[3]=uint32_t(out.size());
        return out;
    }
    void save(uint32_t *p) {
        auto out=pack(p);
        FILE *f=std::fopen(path,"wbx");
        if(!f)throw std::runtime_error("open snapshot");
        bool ok=std::fwrite(out.data(),4,out.size(),f)==out.size();
        if(std::fclose(f)||!ok)throw std::runtime_error("write snapshot");
        record("snapshot frame=%u rays=%u trees=%u bytes=%zu",target,p[0],out[2],out.size()*4);
    }
};
