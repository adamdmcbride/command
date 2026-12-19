// SPDX-License-Identifier: MIT
// Experimental single-queue CPU Vulkan front end and physical GPU traversal.
// Events delimit device access to the bounded, host-coherent scratch arena.
#include "relay_cache.h"
struct QueryRelay {
    using U=uint32_t;
    using Layout=QuerySnapshot;
    relay_io::Socket link;
    std::atomic<bool> stop{false};
    std::thread thread;
    VkEvent pending{},done{};
    std::unordered_map<VkShaderModule,VkShaderModule> gathers;
    std::unordered_map<VkPipeline,VkPipeline> passes;
    uint64_t sent=0,batches=0;
    bool broken=false;
    void answer(QuerySnapshot &snapshot,U *p){
        U first=p[1],count=p[0];
        if(count>Layout::limit)throw std::runtime_error("ray limit");
        if(first>=count)return;
        auto data=snapshot.pack(p,first);
        U size=U(data.size());
        link.sendAll(&size,sizeof(size));
        link.sendAll(data.data(),size*4ull);
        std::vector<U> hits(8ull*(count-first));
        U countEvents=0;
        link.receive(&countEvents,sizeof(countEvents));
        if(countEvents>Layout::eventLimit)throw std::runtime_error("excessive candidate count");
        std::vector<U> trail(16ull*countEvents);
        link.receive(hits.data(),hits.size()*4);
        if(countEvents)link.receive(trail.data(),trail.size()*4);
        RelayCache::publish(snapshot,p,data,hits,trail);
        U unsupported=0;
        for(size_t i=7;i<hits.size();i+=8)unsupported+=hits[i]&1u;
        if(unsupported)record("uncached_batch group=%u count=%u",p[2],unsupported);
        if(countEvents)record("candidate_batch group=%u count=%u",p[2],countEvents);
        sent+=count-first;
        ++batches;
    }
    void run(DeviceState *owner){
        DeviceScope scope(owner);
        auto d=owner->device;
        auto status=DEV(GetEventStatus);
        auto clear=DEV(ResetEvent);
        auto signal=DEV(SetEvent);
        auto p=owner->counts;
        while(!stop.load()){
            if(status(d,pending)!=VK_EVENT_SET){usleep(250);continue;}
            clear(d,pending);
            if(!broken){
                try {answer(owner->snapshot,p);}
                catch(const std::exception &e){
                    record("relay_error=%s",e.what());
                    ++failures;broken=true;link.closeNow();
                }
            }
            signal(d,done);
        }
    }
    void start(DeviceState *owner,const char *path) {
        link.openPath(path,false);
        const U magic=relay_layout::magic;
        link.sendAll(&magic,sizeof(magic));
        VkEventCreateInfo ci{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(DEV(CreateEvent)(owner->device,&ci,nullptr,&pending)!=VK_SUCCESS||
           DEV(CreateEvent)(owner->device,&ci,nullptr,&done)!=VK_SUCCESS)
            throw std::runtime_error("create event");
        thread=std::thread([this,owner]{run(owner);});
    }
    void finish(DeviceState *owner){
        stop=true;
        if(thread.joinable())thread.join();
        link.closeNow();
        auto d=owner->device;
        if(done)DEV(DestroyEvent)(d,done,nullptr);
        if(pending)DEV(DestroyEvent)(d,pending,nullptr);
        if(owner->counts){
            U *s=owner->counts+Layout::stats;
            record("relay batches=%llu sent=%llu requested=%u reused=%u triangle_hits=%u fallback=%u",
                (unsigned long long)batches,(unsigned long long)sent,s[0],s[1],s[2],s[3]);
            for(U group=0;group<32;group++){
                auto t=s+4+group*4;
                if(t[0])record("relay_group=%u requested=%u reused=%u triangle_hits=%u fallback=%u",
                    group,t[0],t[1],t[2],t[3]);
            }
        }
    }
    void dispatch(VkCommandBuffer cb,VkPipeline app,VkPipeline gather,U group,U x,U y,U z){
        auto barrier=[&]{
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            b.srcAccessMask=b.dstAccessMask=VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT;
            DEV(CmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&b,0,nullptr,0,nullptr);
        };
        barrier();
        U init[4]={0,0,group,1};
        DEV(CmdUpdateBuffer)(cb,active->counter,0,sizeof(init),init);
        DEV(CmdFillBuffer)(cb,active->counter,4ull*Layout::table,8ull*Layout::limit,0);
        barrier();
        DEV(CmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,gather);
        // Re-evaluate twice with cached events to collect dependent rays.
        for(U round=0;round<3;round++){
            DEV(CmdDispatch)(cb,x,y,z);
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            b.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_HOST_READ_BIT|VK_ACCESS_HOST_WRITE_BIT;
            DEV(CmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                0,1,&b,0,nullptr,0,nullptr);
            DEV(CmdSetEvent)(cb,pending,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            b.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
            DEV(CmdWaitEvents)(cb,1,&done,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                1,&b,0,nullptr,0,nullptr);
            DEV(CmdResetEvent)(cb,done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            barrier();
        }
        DEV(CmdFillBuffer)(cb,active->counter,12,4,0);
        barrier();
        DEV(CmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,app);
    }
};
