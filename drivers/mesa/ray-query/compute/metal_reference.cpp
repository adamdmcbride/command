// SPDX-License-Identifier: MIT
// Independent diagnostic. Rebuild opaque triangle instances on Metal and
// compare the exact same recorded rays. No game, frame, or pixel handling.
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#include <Metal/Metal.hpp>
#include "query_stream.h"
#include <iomanip>
using namespace cq;
using AS=MTL::AccelerationStructure;
using Instance=MTL::AccelerationStructureInstanceDescriptor;
static NS::String *str(const char *s){return NS::String::string(s,NS::UTF8StringEncoding);}
static const char *kernel=R"metal(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;
kernel void trace(instance_acceleration_structure scene [[buffer(0)]],
                  const device uint4 *rays [[buffer(1)]],device uint4 *results [[buffer(2)]],
                  uint i [[thread_position_in_grid]]) {
    float4 a=as_type<float4>(rays[i*3]), b=as_type<float4>(rays[i*3+1]);
    uint4 c=rays[i*3+2];
    ray r;
    r.origin=a.xyz; r.direction=b.xyz;
    r.min_distance=a.w; r.max_distance=b.w;
    intersection_params params;
    if(c.x&1u)params.force_opacity(forced_opacity::opaque);
    if(c.x&4u)params.accept_any_intersection(true);
    if(c.x&16u)params.set_triangle_cull_mode(triangle_cull_mode::front);
    if(c.x&32u)params.set_triangle_cull_mode(triangle_cull_mode::back);
    if(c.x&512u)params.set_geometry_cull_mode(geometry_cull_mode::bounding_box);
    intersection_query<instancing,triangle_data> q;
    q.reset(r,scene,c.y,params);
    uint4 ids=0,attr=0;
    while(q.next())attr.w=1;
    if(q.get_committed_intersection_type()==intersection_type::triangle) {
        ids=uint4(1,q.get_committed_instance_id(),q.get_committed_geometry_id(),q.get_committed_primitive_id());
        attr.x=as_type<uint>(q.get_committed_distance());
        attr.yz=as_type<uint2>(q.get_committed_triangle_barycentric_coord());
    }
    results[2*i]=ids;results[2*i+1]=attr;
}
)metal";
struct Metal {
    MTL::Device *dev=MTL::CreateSystemDefaultDevice();
    MTL::CommandQueue *queue=nullptr;
    MTL::ComputePipelineState *pipe=nullptr;
    std::vector<AS*> built;
    Metal(){
        require(dev&&dev->supportsRaytracing(),"Need hardware ray queries");
        std::cout<<dev->name()->utf8String()<<" supportsRaytracing=1\n";
        queue=dev->newCommandQueue();
        NS::Error *e=nullptr;
        auto lib=dev->newLibrary(str(kernel),nullptr,&e);
        if(!lib)throw std::runtime_error(e->localizedDescription()->utf8String());
        auto fn=lib->newFunction(str("trace"));
        require(queue&&fn,"Metal kernel unavailable");
        pipe=dev->newComputePipelineState(fn,&e);
        if(!pipe)throw std::runtime_error(e->localizedDescription()->utf8String());
        fn->release();lib->release();
    }
    ~Metal(){for(auto it=built.rbegin();it!=built.rend();++it)(*it)->release();pipe->release();queue->release();dev->release();}
    static void wait(MTL::CommandBuffer* cb){
        cb->commit();cb->waitUntilCompleted();
        if(cb->error())throw std::runtime_error(cb->error()->localizedDescription()->utf8String());
        require(cb->status()==MTL::CommandBufferStatusCompleted,"Metal execution failed");
    }
    AS* build(MTL::AccelerationStructureDescriptor *desc){
        auto size=dev->accelerationStructureSizes(desc);
        auto result=dev->newAccelerationStructure(size.accelerationStructureSize);
        auto scratch=dev->newBuffer(std::max<NS::UInteger>(size.buildScratchBufferSize,256),MTL::ResourceStorageModePrivate);
        require(result&&scratch,"Metal build allocation failed");
        auto cb=queue->commandBuffer();auto enc=cb->accelerationStructureCommandEncoder();
        enc->buildAccelerationStructure(result,desc,scratch,0);enc->endEncoding();
        wait(cb);scratch->release();built.push_back(result);return result;
    }
    AS* bottom(const Stream::Tree& tree){
        auto [p,size,top]=tree;
        U first=p[9]/4;
        require(!top&&first<size&&(size-first)%12==0,"Expected triangle records");
        // Keep original geometry and primitive IDs independent of tree order.
        std::vector<MTL::AccelerationStructureTriangleGeometryDescriptor*> geoms;
        std::vector<float> v;
        for(U k=first;k<size;k+=12){
            U id=p[k+11]&0x7fffffffu;
            if(id==geoms.size()){
                auto g=MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
                g->setVertexBufferOffset(v.size()*4);
                g->setVertexFormat(MTL::AttributeFormatFloat3);
                g->setVertexStride(12);
                g->setOpaque(bool(p[k+11]>>31));
                geoms.push_back(g);
            }
            require(id+1==geoms.size()&&geoms.back()->triangleCount()==p[k+10],"Sparse triangle stream");
            for(U j=0;j<9;j++)v.push_back(fp(p[k+j]));
            geoms.back()->setTriangleCount(p[k+10]+1);
        }
        auto vertices=dev->newBuffer(v.data(),v.size()*4,MTL::ResourceStorageModeShared);
        require(vertices,"Metal vertex buffer");
        for(auto g:geoms)g->setVertexBuffer(vertices);
        auto desc=MTL::PrimitiveAccelerationStructureDescriptor::descriptor();
        desc->setGeometryDescriptors(NS::Array::array((const NS::Object**)geoms.data(),geoms.size()));
        auto out=build(desc);vertices->release();return out;
    }
    AS* top(const Stream::Tree& t,const std::vector<AS*>& bottoms,const std::map<U,U>& index){
        auto p=t.p;std::vector<Instance> objects;
        require(t.top&&p[8]&&(t.size-p[9]/4)==32ull*p[8],"Incomplete instance list");
        for(U j=p[9]/4;j<t.size;j+=32){
            require(p[j+17]==objects.size()&&(p[j+3]>>30)==3,"Require opaque instances");
            Instance item{};
            float m[12];
            for(int r=0;r<3;r++)for(int c=0;c<4;c++)m[3*c+r]=fp(p[j+18+4*r+c]);
            std::memcpy(&item.transformationMatrix,m,sizeof(m));
            U flags=p[j+3];
            // Match KosmicKrisp's VK->Metal instance conversion. The API
            // conventions for front faces are opposite.
            item.options=MTL::AccelerationStructureInstanceOptions(
                MTL::AccelerationStructureInstanceOptionOpaque|((flags>>29)&1)|((~flags>>27)&2));
            item.mask=p[j+2]>>24;item.accelerationStructureIndex=index.at(p[j]);
            objects.push_back(item);
        }
        auto data=dev->newBuffer(objects.data(),objects.size()*sizeof(Instance),MTL::ResourceStorageModeShared);
        require(data,"Metal instance buffer");
        auto desc=MTL::InstanceAccelerationStructureDescriptor::descriptor();
        desc->setInstanceCount(objects.size());desc->setInstanceDescriptorBuffer(data);
        desc->setInstancedAccelerationStructures(NS::Array::array((const NS::Object**)bottoms.data(),bottoms.size()));
        auto out=build(desc);data->release();return out;
    }
    void trace(AS* scene,const std::vector<AS*>& bottoms,const Stream& s,U root,Data& results){
        std::vector<U> ids;
        for(U i=0;i<s.n;i++)if(s.ray(i)[10]==root)ids.push_back(i);
        constexpr U block=131072;
        auto rays=dev->newBuffer(48*block,MTL::ResourceStorageModeShared);
        auto hits=dev->newBuffer(32*block,MTL::ResourceStorageModeShared);
        require(rays&&hits,"Ray batch allocation");
        for(U start=0;start<ids.size();start+=block){
            auto pool=NS::AutoreleasePool::alloc()->init();
            U n=std::min(block,U(ids.size())-start);
            for(U j=0;j<n;j++){
                auto r=s.ray(ids[start+j]);
                require(!r[19]&&!(r[8]&~(1|4|16|32|512)),"Unsupported query flags or candidate");
                std::memcpy((U*)rays->contents()+12*j,r,48);
            }
            auto cb=queue->commandBuffer();auto enc=cb->computeCommandEncoder();
            enc->setComputePipelineState(pipe);enc->setAccelerationStructure(scene,0);
            for(auto b:bottoms)enc->useResource(b,MTL::ResourceUsageRead);
            enc->setBuffer(rays,0,1);enc->setBuffer(hits,0,2);
            enc->dispatchThreads(MTL::Size(n,1,1),MTL::Size(64,1,1));enc->endEncoding();
            wait(cb);
            for(U j=0;j<n;j++)
                std::memcpy(results.data()+8*ids[start+j],(const U*)hits->contents()+8*j,32);
            pool->release();
        }
        rays->release();hits->release();
        std::cout<<"dispatched="<<ids.size()<<" tree="<<root<<"\n";
    }
};
int main(int argc,char **argv)try{
    require(argc==3,"Usage: metal-reference capture.cqr hits.bin");
    auto pool=NS::AutoreleasePool::alloc()->init();
    Stream s(argv[1]);Data results(8*s.n);
    {
        Metal metal;
        std::vector<AS*> bottoms;
        std::map<U,U> index;
        for(U i=0;i<s.trees.size();i++)if(!s.trees[i].top){
            index.emplace(i,U(bottoms.size()));bottoms.push_back(metal.bottom(s.trees[i]));
        }
        for(U i=0;i<s.trees.size();i++)if(s.trees[i].top){
            if(!s.trees[i].p[8]){
                require(s.trees[i].size==s.trees[i].p[9]/4,"Malformed empty tree");
                U n=0;
                for(U j=0;j<s.n;j++)n+=s.ray(j)[10]==i;
                std::cout<<"empty_tree_misses="<<n<<" tree="<<i<<"\n";
            }else metal.trace(metal.top(s.trees[i],bottoms,index),bottoms,s,i,results);
        }
    }
    pool->release();
    std::cout<<std::setprecision(10);
    compare(s,results.data());
    U changed=0,atStart=0,zero=0,zeroHits=0,different=0;
    std::map<std::pair<U,U>,U> boundary;
    for(U i=0;i<s.n;++i){
        auto r=s.ray(i),a=r+12;
        const U *b=results.data()+8*i;
        require(!a[7]&&!b[7],"Unexpected material callback");
        if(a[0]&&fp(a[4])==0)++zeroHits;
        if(a[0]!=b[0]){
            ++changed;
            auto h=a[0]?a:b;
            if(fp(h[4])==fp(r[3]))++atStart;
            if(fp(h[4])==0)++zero;
            ++boundary[{r[8],h[1]}];
        }else if(a[0]&&!(r[8]&4)&&std::memcmp(a,b,16))++different;
    }
    std::cout<<"visibility_changes="<<changed<<" at_lower_bound="<<atStart
             <<" at_zero="<<zero<<" capture_zero_hits="<<zeroHits
             <<" nearest_id_changes="<<different<<"\n";
    for(auto [key,n]:boundary)
        std::cout<<"visibility flags="<<key.first<<" instance="<<key.second<<" count="<<n<<"\n";
    std::ofstream output(argv[2],std::ios::binary);
    output.write((char*)results.data(),results.size()*4);output.close();
    require(output.good(),"Write failed");
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
