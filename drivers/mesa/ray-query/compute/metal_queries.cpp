// SPDX-License-Identifier: MIT
// Replay a pointer-free capture through the translated Vulkan query shader.
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#include <Metal/Metal.hpp>
#include "query_stream.h"
#include <iomanip>
using namespace cq;
static NS::String *str(const char* s){return NS::String::string(s,NS::UTF8StringEncoding);}
int main(int argc,char**argv)try{
    require(argc==5,"metal-queries snapshot.cqr query.metal repeat output.bin");
    Stream s(argv[1]);
    int n=std::stoi(argv[3]);require(n>0&&n<=128,"Repeat count");
    auto pool=NS::AutoreleasePool::alloc()->init();
    auto dev=MTL::CreateSystemDefaultDevice();
    require(dev&&std::string(dev->name()->utf8String()).find("Apple M5")!=std::string::npos,"Expected M5");
    auto queue=dev->newCommandQueue();
    std::ifstream f(argv[2]);std::string code((std::istreambuf_iterator<char>(f)),{});
    require(queue&&!code.empty(),"Queue or shader missing");
    auto options=MTL::CompileOptions::alloc()->init();
    options->setLanguageVersion(MTL::LanguageVersion3_0);
    options->setMathMode(MTL::MathModeSafe);
    options->setMathFloatingPointFunctions(MTL::MathFloatingPointFunctionsPrecise);
    NS::Error *error=nullptr;
    auto lib=dev->newLibrary(str(code.c_str()),options,&error);
    if(!lib)throw std::runtime_error(error->localizedDescription()->utf8String());
    auto kernel=lib->newFunction(str("main0"));require(kernel,"Entry");
    auto pipe=dev->newComputePipelineState(kernel,&error);
    if(!pipe)throw std::runtime_error(error->localizedDescription()->utf8String());
    auto buffer=[&](size_t bytes){
        auto b=dev->newBuffer(bytes,MTL::ResourceStorageModeShared);
        require(b&&b->gpuAddress(),"Buffer");return b;
    };
    std::vector<MTL::Buffer*> trees;
    for(auto &t:s.trees)trees.push_back(buffer(t.size*4));
    auto relocate=[&](U *p){auto a=trees.at(*p)->gpuAddress();std::memcpy(p,&a,8);};
    for(U i=0;i<trees.size();++i){
        auto [p,size,top]=s.trees[i];
        auto dest=(U*)trees[i]->contents();
        std::memcpy(dest,p,4*size);
        if(top)for(U j=p[9]/8;j<p[9]/4;j+=16)for(U k=0;k<2;k++){
            U link=p[j+12+k];
            if(link!=UINT32_MAX)relocate(dest+(link>>2));
        }
    }
    auto rays=buffer(48*s.n),hits=buffer(32*s.n);
    for(U i=0;i<s.n;i++){
        auto dest=(U*)rays->contents()+12*i;
        std::memcpy(dest,s.ray(i),48);relocate(dest+10);
    }
    std::cout<<dev->name()->utf8String()<<" rays="<<s.n<<" trees="<<trees.size()<<" group=64\n";
    std::vector<double> times;
    for(int k=-3;k<n;k++){
        auto cb=queue->commandBuffer();auto enc=cb->computeCommandEncoder();
        enc->setComputePipelineState(pipe);
        enc->setBuffer(rays,0,0);enc->setBuffer(hits,0,1);
        for(auto tree:trees)enc->useResource(tree,MTL::ResourceUsageRead);
        enc->dispatchThreads(MTL::Size(s.n,1,1),MTL::Size(64,1,1));
        enc->endEncoding();cb->commit();cb->waitUntilCompleted();
        require(cb->status()==MTL::CommandBufferStatusCompleted,"Dispatch failed");
        double ms=1000.*(cb->GPUEndTime()-cb->GPUStartTime());
        require(std::isfinite(ms)&&ms>0,"Timestamp");
        if(k>=0)times.push_back(ms);
        std::cout<<"dispatch="<<k<<" ms="<<std::setprecision(9)<<ms<<"\n";
    }
    std::sort(times.begin(),times.end());
    double ms=(times[(n-1)/2]+times[n/2])*0.5;
    std::cout<<"median_ms="<<ms<<" mrays_s="<<s.n/(1000.*ms)<<"\n";
    compare(s,(U*)hits->contents());
    std::ofstream out(argv[4],std::ios::binary);out.write((char*)hits->contents(),hits->length());out.close();
    require(bool(out),"Write failed");
    for(auto b:trees)b->release();
    hits->release();rays->release();pipe->release();kernel->release();lib->release();
    options->release();queue->release();dev->release();pool->release();
    return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
