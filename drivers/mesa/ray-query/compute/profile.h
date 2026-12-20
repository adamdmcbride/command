// SPDX-License-Identifier: MIT
#pragma once
// Diagnostic timestamps in the application's command stream. Use on primary
// command buffers submitted once. No sampling, waits or allocations when off.
namespace gpu_time {
constexpr uint32_t capacity=16384;
struct Sample { uint32_t group; uint32_t present; };
// The Metal counter heap holds at most 4096 timestamps. Keep each
// interval in a single pool, including at a page boundary.
constexpr uint32_t intervalsPerPool=2048;
static_assert(capacity%intervalsPerPool==0);
static std::array<VkQueryPool,capacity/intervalsPerPool> pools{};
static VkQueryPool &pool=pools.front();
static void releasePools() {
    for(auto &p:pools)if(p){
        DEV(DestroyQueryPool)(active->device,p,nullptr);
        p=VK_NULL_HANDLE;
    }
}
static std::vector<Sample> samples;
static std::mutex mutex;
static double period;
static uint64_t mask;
static bool overflow,split,detail;
constexpr uint32_t auxiliary=0x80000000u;
constexpr uint32_t stride=16;
static bool sampleCompute(){
    return pool && detail && presents.load()>=64 && presents.load()%stride==0;
}
static PFN_vkCmdWriteTimestamp stamp;
static PFN_vkCmdResetQueryPool reset;
enum : uint32_t { bottom=0, top=1, mixed=2, query=3 };
void start(const VkDeviceCreateInfo &ci, const VkPhysicalDeviceProperties &props) {
    if(!want("COMMAND_QUERY_PROFILE"))return;
    uint32_t n=0;
    auto families=INST(GetPhysicalDeviceQueueFamilyProperties);
    families(active->card,&n,nullptr);
    std::vector<VkQueueFamilyProperties> q(n);
    families(active->card,&n,q.data());
    uint32_t bits=64;
    for(uint32_t i=0;i<ci.queueCreateInfoCount;++i) {
        const auto &family=q[ci.pQueueCreateInfos[i].queueFamilyIndex];
        if(family.queueFlags&VK_QUEUE_COMPUTE_BIT)
            bits=std::min(bits,family.timestampValidBits);
    }
    if(!bits){record("profile_error=no_timestamps");++failures;return;}
    split=want("COMMAND_QUERY_SPLIT_TIMESTAMPS");
    detail=want("COMMAND_QUERY_PROFILE_DETAIL");
    mask=~uint64_t(0)>>(64-bits);
    period=props.limits.timestampPeriod;
    VkQueryPoolCreateInfo p{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    p.queryType=VK_QUERY_TYPE_TIMESTAMP;
    p.queryCount=2*intervalsPerPool;
    for(auto &page:pools){
        VkQueryPool handle{};
        if(DEV(CreateQueryPool)(active->device,&p,nullptr,&handle)!=VK_SUCCESS){
            releasePools();record("profile_error=create");++failures;return;
        }
        page=handle;
    }
    stamp=DEV(CmdWriteTimestamp);
    reset=DEV(CmdResetQueryPool);
    samples.clear();samples.reserve(capacity);overflow=false;
    record("profile period_ns=%.6f bits=%u",period,bits);
}
struct Scope {
    VkCommandBuffer cb;
    uint32_t slot=capacity;
    Scope(VkCommandBuffer buffer,uint32_t group):cb(buffer) {
        if(!pool)return;
        {
            std::lock_guard<std::mutex> guard(mutex);
            if(samples.size()==capacity){overflow=true;return;}
            slot=uint32_t(samples.size());
            samples.push_back({group,uint32_t(presents.load())});
        }
        auto page=pools[slot/intervalsPerPool];
        auto first=(slot%intervalsPerPool)*2;
        reset(cb,page,first,split?1:2);
        stamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,page,first);
        // On Metal a reset flushes the pending resolve. Force distinct
        // encoder boundaries for the two marks in diagnostic runs only.
        if(split)reset(cb,page,first+1,1);
    }
    ~Scope() {
        if(slot!=capacity)stamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                pools[slot/intervalsPerPool],(slot%intervalsPerPool)*2+1);
    }
};
void finish(){
    if(!pool)return;
    struct Tick {uint64_t t,valid;};
    std::vector<Tick> ticks(2*samples.size());
    auto r=DEV(DeviceWaitIdle)(active->device);
    for(size_t i=0;r==VK_SUCCESS&&i<samples.size();i+=intervalsPerPool) {
        uint32_t count=2*std::min(intervalsPerPool,uint32_t(samples.size()-i));
        r=DEV(GetQueryPoolResults)(active->device,pools[i/intervalsPerPool],0,count,
              count*sizeof(Tick),ticks.data()+2*i,sizeof(Tick),
              VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    }
    releasePools();
    uint32_t missing=0,skip=0;
    std::map<uint32_t,std::vector<double>> groups,extra;
    std::map<uint32_t,double> frameCost;
    unsigned extras=0;
    const bool series = want("COMMAND_QUERY_PROFILE_SERIES");
    for(size_t i=0;i<samples.size();++i){
        auto a=ticks[2*i],b=ticks[2*i+1];
        if(!a.valid||!b.valid){++missing;continue;}
        if(samples[i].present<64){++skip;continue;}
        double ms=double((b.t-a.t)&mask)*period/1e6;
        if(series && samples[i].group>=query && samples[i].group<auxiliary)
            record("query_sample present=%u id=%u ms=%.6f",
                   samples[i].present, samples[i].group-query, ms);
        if(samples[i].group>=auxiliary){
            extra[samples[i].group-auxiliary].push_back(ms);
            frameCost[samples[i].present]+=ms;
            ++extras;
        }else groups[samples[i].group].push_back(ms);
    }
    record("profile samples=%u skip=%u missing=%u overflow=%d result=%d",
           unsigned(samples.size()-extras),skip,missing,int(overflow),int(r));
    // Keep ordinary timing groups and diagnostic passes disjoint. A
    // single pipeline can be dispatched multiple times in a sampled frame.
    if(detail){
        double total=0;
        for(auto &p:frameCost)total+=p.second;
        record("detail dispatches=%u frames=%u stride=%u slots=%u total_ms=%.5f mean_ms=%.5f",
               extras,unsigned(frameCost.size()),stride,unsigned(samples.size()),total,
               frameCost.empty()?0:total/frameCost.size());
        for(auto &p:extra){
            auto &v=p.second;
            double sum=0;
            for(double t:v)sum+=t;
            std::sort(v.begin(),v.end());
            record("detail_pipeline id=%u n=%u sum_ms=%.5f per_frame_ms=%.5f p50_ms=%.5f p95_ms=%.5f",
                   p.first,unsigned(v.size()),sum,sum/frameCost.size(),v[v.size()/2],v[(v.size()*95-1)/100]);
        }
    }
    if(!ticks.empty())record("profile first=%llu second=%llu last=%llu split=%d",
        (unsigned long long)ticks.front().t,(unsigned long long)ticks[1].t,
        (unsigned long long)ticks.back().t,int(split));
    if(r!=VK_SUCCESS||missing||overflow||groups.empty()){record("profile_error=incomplete");++failures;}
    for(auto &pair:groups){
        auto &v=pair.second;
        std::sort(v.begin(),v.end());
        double sum=0;
        for(double t:v)sum+=t;
        if(v.size()>=16&&v[v.size()/2]==0){record("profile_error=zero_median");++failures;}
        unsigned g=pair.first;
        record("profile type=%s id=%u n=%u sum_ms=%.4f mean_ms=%.5f p50_ms=%.5f p95_ms=%.5f",
               g==bottom?"blas":g==top?"tlas":g==mixed?"mixed":"query",g<query?0:g-query,
               unsigned(v.size()),sum,sum/v.size(),v[v.size()/2],v[(v.size()*95-1)/100]);
    }
}
}
