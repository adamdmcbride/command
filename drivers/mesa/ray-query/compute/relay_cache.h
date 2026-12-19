// SPDX-License-Identifier: MIT
// Publish only answers for the requested batch. A candidate that needs
// application code is never interchangeable with a miss.
struct RelayCache {
    using U=uint32_t;
    using Layout=QuerySnapshot;
    static U hash(const U *p){
        U h=2166136261u;
        for(U k=0;k<12;k++)h=(h^p[k])*16777619u;
        return h^(h>>16);
    }
    static void publish(QuerySnapshot &snapshot,U *p,const std::vector<U> &data,const std::vector<U> &hits,const std::vector<U> &trail={}){
        const U first=p[1],count=p[0];
        if(first>=count||count>Layout::limit||hits.size()!=8ull*(count-first)||
           data.size()<4+20ull*(count-first)||data[1]!=count-first)
            throw std::runtime_error("invalid reply count");
        std::lock_guard<std::mutex> guard(snapshot.lock);
        const U base=first?snapshot.eventCount:0;
        if(trail.size()%16||trail.size()/16>Layout::eventLimit-base)
            throw std::runtime_error("invalid candidate count");
        U read=0;
        for(U n=first;n<count;n++){
            U i=4+20*n;
            auto result=hits.data()+8*(n-first);
            U countEvents=result[7]>>2;
            if(countEvents>relay_layout::maxEvents||read+16*countEvents>trail.size())throw std::runtime_error("invalid event range");
            if(result[0]>1||(!result[0]&&(result[7]&2u)))throw std::runtime_error("invalid reply");
            if(result[7]&1u){
                if(countEvents)throw std::runtime_error("incomplete events");
                continue;
            }
            auto validate=[&](const U* h,bool required){
                if(h[0]>1||(!h[0]&&((h[7]&2u)||required)))throw std::runtime_error("invalid reply");
                if(!h[0])return;
                for(U k=4;k<=6;k++)if((h[k]&0x7f800000u)==0x7f800000u)
                    throw std::runtime_error("nonfinite triangle");
                U tree=data[4+20*(n-first)+10];
                auto it=snapshot.slots.find(Layout::addr(p+i+10));
                if(tree>=data[2]||it==snapshot.slots.end())throw std::runtime_error("unknown tree");
                auto top=p+it->second.offset;
                if(top[9]/4+32ull*(h[1]+1ull)>it->second.size)throw std::runtime_error("bad instance");
            };
            validate(result,false);
            for(U k=0;k<countEvents;++k,read+=16){
                auto event=trail.data()+read;
                if(event[7]&~2u||event[15]&~2u)throw std::runtime_error("bad candidate flags");
                validate(event,false);
                validate(event+8,true);
            }
        }
        // Keep the last published batch intact if any reply is malformed.
        if(read!=trail.size())throw std::runtime_error("unmatched candidate");
        std::copy(trail.begin(),trail.end(),p+Layout::events+16*base);
        snapshot.eventCount=base;
        for(U n=first;n<count;n++){
            U i=4+20*n;
            auto result=hits.data()+8*(n-first);
            if(result[7]&1u)continue;
            std::copy_n(result,8,p+i+12);
            U countEvents=result[7]>>2;
            if(countEvents){
                p[i+19]|=snapshot.eventCount<<6;
                snapshot.eventCount+=countEvents;
            }
            U h=hash(p+i);
            for(U j=0;j<32;j++){
                auto &slot=p[Layout::table+((h+j)&(2*Layout::limit-1))];
                if(!slot){slot=i;break;}
                if(std::equal(p+i,p+i+12,p+slot))break;
            }
        }
        p[1]=count;
    }
};
