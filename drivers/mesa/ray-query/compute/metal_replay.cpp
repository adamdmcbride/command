// SPDX-License-Identifier: MIT
// Private M5 test of the translated builder and path tracer. Only the common
// vertex, index and instance inputs are imported. No device address is imported.
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#include <Metal/Metal.hpp>
#include <fstream>
#include <iostream>
#include <vector>
#include <cstring>
#include <stdexcept>
#include <cmath>
#include <iomanip>
using namespace std;
using Bytes=vector<unsigned char>;
static void check(bool ok,const char *msg){if(!ok)throw runtime_error(msg);}
static Bytes readFile(const char *path,size_t expected){
    ifstream f(path,ios::binary|ios::ate);
    auto end=f.tellg();
    check(end>0&&end<8*1024*1024&&(!expected||size_t(end)==expected),"Unexpected file size");
    Bytes b(static_cast<size_t>(end));
    f.seekg(0);check(bool(f.read((char*)b.data(),end)),"Read failed");
    return b;
}
template<class T>static T at(const Bytes& b,size_t n){
    check(n+sizeof(T)<=b.size(),"Truncated input");T t;memcpy(&t,b.data()+n,sizeof(T));return t;
}
static NS::String *str(const char* s){return NS::String::string(s,NS::UTF8StringEncoding);}
struct BuildArgs {
    uint64_t target,data,indices,transform;
    uint32_t count,capacity,leafWord,stride,tempWord,kind,geometry,first,size;
    uint32_t vertexStride,vertexBase,indexBits,level,start,addrHeader,vertexEncoding;
};
static_assert(sizeof(BuildArgs)==96&&offsetof(BuildArgs,addrHeader)==88);
int main(int argc,char **argv)try{
    check(argc==4,"metal-replay mini|pilot|wide|rays batches output.rgba");
    bool rays=string(argv[1])=="rays";
    bool pilot=string(argv[1])=="pilot",wide=string(argv[1])=="wide";
    int batches=stoi(argv[2]);
    check((rays&&batches==1)||(!rays&&(string(argv[1])=="mini"||pilot||wide)&&batches>0&&batches<=32),"Replay options");
    auto pool=NS::AutoreleasePool::alloc()->init();
    auto dev=MTL::CreateSystemDefaultDevice();
    check(dev&&string(dev->name()->utf8String()).find("Apple M5")!=string::npos,"Expected M5 GPU");
    auto queue=dev->newCommandQueue();
    auto code=readFile(rays?"export.metal":"mini.metal",0);code.push_back(0);
    auto options=MTL::CompileOptions::alloc()->init();
    options->setLanguageVersion(MTL::LanguageVersion3_0);
    options->setMathMode(MTL::MathModeSafe);
    options->setMathFloatingPointFunctions(MTL::MathFloatingPointFunctionsPrecise);
    NS::Error *error=nullptr;
    auto lib=dev->newLibrary(str((char*)code.data()),options,&error);
    if(!lib)throw runtime_error(error->localizedDescription()->utf8String());
    auto kernel=lib->newFunction(str("main0"));
    check(kernel,"Missing kernel");
    auto pipe=dev->newComputePipelineState(kernel,&error);
    if(!pipe)throw runtime_error(error->localizedDescription()->utf8String());
    auto scene=readFile("scene.bin",29376);
    auto buffer=[&](const void *data,size_t size){
        auto r=data?dev->newBuffer(data,size,MTL::ResourceStorageModeShared):
                    dev->newBuffer(size,MTL::ResourceStorageModeShared);
        check(r&&r->gpuAddress(),"Buffer creation");return r;
    };
    for(int i=0;i<96;i++)check(at<uint32_t>(scene,768+i*4)<64,"Index outside vertex buffer");
    auto vertices=buffer(scene.data(),768);
    auto indices=buffer(scene.data()+768,384);
    auto bottom=buffer(nullptr,5120),top=buffer(nullptr,113792);
    auto instances=buffer(scene.data()+1152,441*64);
    auto child=bottom->gpuAddress();
    for(int i=0;i<441;i++){
        check(!at<uint64_t>(scene,1152+64*i+56),"Expected unbound instance");
        memcpy((char*)instances->contents()+64*i+56,&child,8);
    }
    auto source=readFile("builder.metal",0);source.push_back(0);
    auto buildLib=dev->newLibrary(str((char*)source.data()),options,&error);
    if(!buildLib)throw runtime_error(error->localizedDescription()->utf8String());
    auto buildKernel=buildLib->newFunction(str("main0"));
    check(buildKernel&&queue,"Missing builder or queue");
    auto buildPipe=dev->newComputePipelineState(buildKernel,&error);
    if(!buildPipe)throw runtime_error(error->localizedDescription()->utf8String());
    auto build=queue->commandBuffer();
    auto encoder=build->computeCommandEncoder();
    encoder->setComputePipelineState(buildPipe);
    for(auto input:{vertices,indices,instances})encoder->useResource(input,MTL::ResourceUsageRead);
    for(auto tree:{bottom,top})encoder->useResource(tree,MTL::ResourceUsageRead|MTL::ResourceUsageWrite);
    auto emit=[&](bool upper){
        // Same Args ABI, leaf types, heap layout and dispatch order as command_bvh.cpp.
        const uint32_t type=upper?2:0;
        auto target=upper?top:bottom;
        BuildArgs args{};
        args.target=target->gpuAddress();
        args.data=(upper?instances:vertices)->gpuAddress();
        args.indices=upper?0:indices->gpuAddress();
        args.count=upper?441:32;
        args.capacity=upper?512:32;
        args.leafWord=16*args.capacity;
        args.stride=upper?32:12;
        args.tempWord=args.leafWord+args.stride*args.count;
        check((args.tempWord+12*args.capacity)*4==target->length(),"Allocation size");
        args.kind=type;args.geometry=upper?0:0x80000000u;
        args.size=args.count;args.vertexStride=upper?0:12;
        args.indexBits=upper?0:32;args.addrHeader=1;
        auto dispatch=[&]{
            encoder->setBytes(&args,sizeof(args),0);
            encoder->dispatchThreads(MTL::Size(args.size,1,1),MTL::Size(64,1,1));
            encoder->memoryBarrier(MTL::BarrierScopeBuffers);
        };
        dispatch();
        args.kind=1;args.geometry=type;
        for(args.level=args.capacity/2;args.level;args.level>>=1){
            args.size=args.level;
            dispatch();
        }
    };
    emit(false);emit(true);
    encoder->endEncoding();
    build->commit();build->waitUntilCompleted();
    check(build->status()==MTL::CommandBufferStatusCompleted,"GPU build failed");
    auto root=(const uint32_t*)top->contents();
    check(root[8]==441&&root[9]==32768,"Incorrect root");
    for(unsigned i=0;i<441;i++){
        auto entry=root+8192+i*32;
        check(entry[17]==i&&memcmp(entry,&child,8)==0,"Wrong instance link");
    }
    cout<<"gpu_build_ms="<<1000.*(build->GPUEndTime()-build->GPUStartTime())<<" instances=441"<<endl;
    instances->release();buildPipe->release();buildKernel->release();buildLib->release();
    unsigned w=rays?768:pilot?320:wide?960:128,h=wide?540:w*3/4;
    auto desc=MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatRGBA32Float,w,h,false);
    desc->setUsage(MTL::TextureUsageShaderWrite|MTL::TextureUsageShaderRead);
    desc->setStorageMode(MTL::StorageModeShared);
    auto image=dev->newTexture(desc);
    check(queue&&image,"Missing queue or texture");
    cout<<dev->name()->utf8String()<<" size="<<w<<"x"<<h<<" threads="<<pipe->threadExecutionWidth()<<" slots=441"<<endl;
    double total=0;
    for(int i=-1;i<batches;i++){
        auto cb=queue->commandBuffer();
        auto enc=cb->computeCommandEncoder();
        enc->setComputePipelineState(pipe);
        unsigned batch=i<0?0:i;
        if(!rays){
            enc->setBuffer(indices,0,0);enc->setBuffer(vertices,0,1);
            enc->setBytes(&batch,4,2);
        }
        enc->setBuffer(top,0,rays?0:3);
        enc->useResource(bottom,MTL::ResourceUsageRead);
        enc->setTexture(image,0);
        enc->dispatchThreads(MTL::Size(w,h,1),MTL::Size(16,8,1));enc->endEncoding();
        cb->commit();cb->waitUntilCompleted();
        if(cb->status()!=MTL::CommandBufferStatusCompleted)
            throw runtime_error(cb->error()?cb->error()->localizedDescription()->utf8String():"Metal dispatch");
        double ms=1000.*(cb->GPUEndTime()-cb->GPUStartTime());
        check(isfinite(ms)&&ms>0,"No GPU timestamps");
        if(i>=0)total+=ms;
        cout<<"batch="<<i<<" ms="<<setprecision(10)<<ms<<endl;
    }
    Bytes pixels(w*h*16);
    image->getBytes(pixels.data(),w*16,MTL::Region(0,0,w,h),0);
    ofstream out(argv[3],ios::binary);out.write((char*)pixels.data(),pixels.size());out.close();
    check(bool(out),"Write failed");cout<<"total_ms="<<total<<endl;
    image->release();pipe->release();bottom->release();top->release();vertices->release();indices->release();
    kernel->release();lib->release();options->release();queue->release();dev->release();pool->release();
    return 0;
}catch(const exception& e){cerr<<e.what()<<endl;return 2;}
