// SPDX-License-Identifier: MIT
// Offline layout test. Real V3DV image creation and command-private objects,
// with recording callbacks in place of the GPU blit and texel-buffer draws.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "v3dv_device.h"
#include "v3dv_cmd_buffer.h"
#include "v3dv_image.h"
#include "v3dv_bo.h"
#include "vk_alloc.h"
#include "v3dv_entrypoints.h"
#define MUST(e) do{ if(!(e)){fprintf(stderr,"failed %d: %s\n",__LINE__,#e);exit(1);} }while(0)
#define CABI(fn) extern decltype(fn) fn asm(#fn)
CABI(v3dv_cmd_buffer_add_private_obj);
CABI(v3dv_layer_offset);
static v3dv_device dev;
static v3dv_cmd_buffer cb;
static unsigned trackCalls;
static unsigned seen, allocs, rejectCreate, rejectTrack, rejectRecord, destroyed;
static VkResult make(VkDevice d, const VkImageCreateInfo *i, const VkAllocationCallbacks *p, VkImage *h) {
    if(++allocs==rejectCreate) return VK_ERROR_OUT_OF_HOST_MEMORY;
    return v3dv_CreateImage(d,i,p,h);
}
static void track(v3dv_cmd_buffer *c,uint64_t id,v3dv_cmd_buffer_private_obj_destroy_cb f) {
    ++trackCalls;
    if(allocs==rejectTrack) { v3dv_flag_oom(c,nullptr); return; }
    v3dv_cmd_buffer_add_private_obj(c,id,f);
}
static void release(VkDevice d, VkImage h, const VkAllocationCallbacks *p){
    ++destroyed; v3dv_DestroyImage(d,h,p);
}
static v3dv_image *original;
static VkImageCopy2 request;
static unsigned plane;
static std::vector<unsigned> bytes, expected;
static unsigned long long written;
static unsigned peak;
static unsigned address(v3dv_image *im,unsigned pl, unsigned x,unsigned y) {
    auto &a=im->planes[pl];
    MUST(x < a.width && y < a.height);
    auto &s=a.slices[0];
    unsigned offset = v3dv_layer_offset(im,0,0,pl);
    if(s.tiling==V3D_TILING_RASTER) return offset+y*s.stride+x;
    MUST(s.tiling==V3D_TILING_LINEARTILE);
    return offset+64*((y/8)*((a.width+7)/8)+x/8)+(y%8)*8+x%8;
}
static bool record(v3dv_image *dst,v3dv_image *src,const VkImageCopy2 *r) {
    if(allocs==rejectRecord){v3dv_flag_oom(&cb,nullptr);return true;}
    MUST(dst!=original && dst->planes[0].mem==original->planes[plane].mem);
    MUST(r->dstSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT);
    MUST(r->srcSubresource.aspectMask==request.srcSubresource.aspectMask);
    auto sp=v3dv_plane_from_aspect(r->srcSubresource.aspectMask);
    unsigned w=r->dstOffset.x+r->extent.width, h=r->dstOffset.y+r->extent.height;
    MUST(w<=4096 && h<=4096 && w>0 && h>0);
    peak=std::max({peak,w,h});
    for(unsigned y=0;y<r->extent.height;y++) for(unsigned x=0;x<r->extent.width;x++) {
        unsigned at=address(dst,0,r->dstOffset.x+x,r->dstOffset.y+y);
        MUST(at<bytes.size() && bytes[at]==0);
        bytes[at]=1+address(src,sp,r->srcOffset.x+x,r->srcOffset.y+y);
        ++written;
    }
    ++seen;
    return true;
}
static bool copy_image_blit(v3dv_cmd_buffer*,v3dv_image *d,v3dv_image *s,const VkImageCopy2 *r){
    MUST(s->tiled); return record(d,s,r);
}
static bool copy_image_linear_texel_buffer(v3dv_cmd_buffer*,v3dv_image *d,v3dv_image *s,const VkImageCopy2 *r){
    MUST(!s->tiled); return record(d,s,r);
}
#define v3dv_CreateImage make
#define v3dv_DestroyImage release
#define v3dv_cmd_buffer_add_private_obj track
#include "window.inc"
#undef v3dv_CreateImage
#undef v3dv_DestroyImage
#undef v3dv_cmd_buffer_add_private_obj
struct Image {
    VkImage h{};
    v3dv_device_memory mem{};
    v3dv_bo bo{};
    v3dv_image *im;
    Image(unsigned w,unsigned height,bool tiled,bool disjoint,bool yuv) {
        VkImageCreateInfo i{};
        i.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        i.format=yuv ? VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM : VK_FORMAT_R8_UNORM;
        i.flags=disjoint ? VK_IMAGE_CREATE_DISJOINT_BIT:0;
        i.imageType=VK_IMAGE_TYPE_2D;
        i.extent={w,height,1};
        i.samples=VK_SAMPLE_COUNT_1_BIT;
        i.arrayLayers=i.mipLevels=1;
        i.tiling=tiled?VK_IMAGE_TILING_OPTIMAL:VK_IMAGE_TILING_LINEAR;
        i.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        MUST(v3dv_CreateImage(v3dv_device_to_handle(&dev),&i,&dev.vk.alloc,&h)==VK_SUCCESS);
        im=v3dv_image_from_handle(h); mem.bo=&bo;
        bo.offset=0x100000;
        bo.size=196608;
        for(unsigned j=0;j<im->plane_count;j++) {
            im->planes[j].mem=&mem; im->planes[j].mem_offset=4096u*(disjoint?j+1:1);
        }
    }
    ~Image() { v3dv_DestroyImage(v3dv_device_to_handle(&dev),h,&dev.vk.alloc); }
};
static unsigned cases,over,omitted,errors;
static void replay(Image &src,Image &dst,unsigned sp,unsigned dp,int sx,int sy,int dx,int dy,
                   unsigned w,unsigned h,unsigned fail=0){
    ++cases;
    original=dst.im; plane=dp;request={};
    request.sType=VK_STRUCTURE_TYPE_IMAGE_COPY_2;
    request.srcSubresource={src.im->plane_count>1 ? VK_IMAGE_ASPECT_PLANE_0_BIT<<sp:VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    request.dstSubresource={dst.im->plane_count>1 ? VK_IMAGE_ASPECT_PLANE_0_BIT<<dp:VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    request.srcOffset={sx,sy,0};request.dstOffset={dx,dy,0};request.extent={w,h,1};
    auto copy=request;
    cb.state.oom=false;
    seen=allocs=destroyed=0; rejectCreate=fail<=2 ? fail:0; rejectTrack=fail>2 && fail<=4 ? fail-2:0; rejectRecord=fail>4 ? fail-4:0;
    const bool big=dx+w>7680 || dy+h>7680;
    if(big){ bytes.assign(dst.bo.size,0);expected=bytes; }
    const bool handled=copy_image_r8_windows(&cb,dst.im,src.im,&request);
    MUST(std::memcmp(&copy,&request,sizeof(copy))==0);
    MUST(handled==big);
    MUST(v3dv_EndCommandBuffer(v3dv_cmd_buffer_to_handle(&cb))==(fail?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS));
    if(fail) {
        MUST(cb.state.oom && allocs==(fail-1)%2+1 && seen==allocs-1);
        ++errors;
    } else if(big){
        MUST(!cb.state.oom && seen==((dx>=4096 || dy>=4096)?1:2));
        for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++)
            expected.at(address(dst.im,dp,dx+x,dy+y))=1+address(src.im,sp,sx+x,sy+y);
        MUST(bytes==expected);
        ++over;
    } else { MUST(allocs==0 && seen==0); ++omitted; }
    list_for_each_entry_safe(struct v3dv_cmd_buffer_private_obj, o, &cb.private_objs,list_link) {
        list_del(&o->list_link);
        release(v3dv_device_to_handle(&dev),(VkImage)(uintptr_t)o->obj,&dev.vk.alloc);
        vk_free(&dev.vk.alloc,o);
    }
    MUST(destroyed+(rejectCreate!=0)==allocs);
}
static unsigned releases[33];
static void drop(VkDevice, uint64_t id, VkAllocationCallbacks*) {
    MUST(id>=1 && id<=32 && ++releases[id]==1);
}
static void failures(){
    unsigned checks=0;
    // A single failing registration, followed by available storage.
    // An outstanding error must prevent all later transfers of ownership.
    for(unsigned n=1;n<=32;++n){
        for(unsigned fail=0;fail<=n;++fail){
            memset(releases,0,sizeof releases);
            cb.state.oom=false;rejectTrack=fail;trackCalls=0;
            for(allocs=1;allocs<=n;++allocs){
                bool ok=track_copy_object(&cb,allocs,drop);
                MUST(ok==(!fail || allocs<fail));
                MUST(releases[allocs]==unsigned(!ok));
            }
            MUST(trackCalls==(fail?fail:n));
            MUST(v3dv_EndCommandBuffer(v3dv_cmd_buffer_to_handle(&cb))==(fail?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS));
            list_for_each_entry_safe(struct v3dv_cmd_buffer_private_obj, o, &cb.private_objs,list_link) {
                list_del(&o->list_link);
                o->destroy_cb(v3dv_device_to_handle(&dev),o->obj,&dev.vk.alloc);
                vk_free(&dev.vk.alloc,o);
            }
            for(unsigned a=1;a<=n;++a)MUST(releases[a]==1);
            MUST(list_is_empty(&cb.private_objs));
            ++checks;
        }
    }
    printf("object tracking %u schedules, released exactly once\n",checks);
}

static unsigned releasedMask;
static void pass(VkDevice, VkRenderPass h, const VkAllocationCallbacks*) {
    auto n=uintptr_t(h);
    MUST((n==1 || n==2) && (releasedMask & n)==0);
    releasedMask|=n;
}
static void program(VkDevice,VkPipeline h,const VkAllocationCallbacks*) {
    MUST(uintptr_t(h)==4 && (releasedMask&4)==0);
    releasedMask|=4;
}
static unsigned unwind(unsigned n){
    auto *device=&dev;
    using T=v3dv_meta_texel_buffer_copy_pipeline;
    auto *ptr=(T*)vk_zalloc(&device->vk.alloc,sizeof(T),8,VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
    MUST(ptr);
    auto **pipeline=&ptr;
    releasedMask=0;
    if(n&1)ptr->pass=(VkRenderPass)uintptr_t(1);
    if(n&2)ptr->pass_no_load=(VkRenderPass)uintptr_t(2);
    if(n&4)ptr->pipeline=(VkPipeline)uintptr_t(4);
    VkDevice _device=v3dv_device_to_handle(device);
    #define v3dv_DestroyRenderPass pass
    #define v3dv_DestroyPipeline program
    #include "failure.inc"
    #undef v3dv_DestroyRenderPass
    #undef v3dv_DestroyPipeline
    MUST(!ptr);
    return releasedMask;
}
int main(int argc,char **argv) {
    MUST(argc==2);
    dev.devinfo.ver=71;dev.devinfo.rev=10;dev.devinfo.max_framebuffer_size=7680;dev.devinfo.page_size=4096;
    dev.vk.alloc=*vk_default_allocator();
    cb.device=&dev;list_inithead(&cb.private_objs);
    for(unsigned n:{0,1,3,7}) MUST(unwind(n)==n);
    puts("both render-pass lifetimes checked");
    failures();
    std::ifstream f(argv[1]);std::string row;MUST(std::getline(f,row));
    while(std::getline(f,row)){
        std::istringstream is(row);unsigned ord,seed,id,sp,dp,w,h,ex,ey,flag;int sx,sy,dx,dy;std::string name;
        MUST(is>>ord>>name>>seed>>id>>sp>>dp>>sx>>sy>>dx>>dy>>w>>h>>ex>>ey>>flag);
        auto tiling=name.substr(name.rfind('.')+1);
        bool st=tiling.find("optimal")==0;
        auto rest=tiling.substr(st?8:7);
        bool sd=rest.find("disjoint_")==0;
        if(sd)rest.erase(0,9);
        bool dt=rest.find("optimal")==0, dd=rest.find("_disjoint")!=std::string::npos;
        MUST(rest==std::string(dt?"optimal":"linear")+(dd?"_disjoint":""));
        Image s(4,8192,st,sd,true),d(4,8192,dt,dd,true);
        MUST(flag==(ey>7680) && ex==dx+w && ey==dy+h);
        replay(s,d,sp,dp,sx,sy,dx,dy,w,h);
        if(flag) std::printf("%u[%u] %ux%u -> %u\n",ord,id,ex,ey,seen);
    }
    MUST(over==10 && omitted==150);
    std::printf("replay %u, affected %u, untouched %u, texels %llu\n",cases,over,omitted,written);
    for(bool vertical:{false,true})for(bool src:{false,true})for(bool dst:{false,true})
    for(unsigned edge:{2,3,4,6,8}) for(unsigned end:{7680,7681,7742,8121,8158,8160,8161,8192}){
        Image s(vertical?edge:8192,vertical?8192:edge,src,false,false);
        Image d(vertical?edge:8192,vertical?8192:edge,dst,false,false);
        for(unsigned start:{0u,117u,4095u,4096u,4097u,end-1}){
            replay(s,d,0,0,0,0,vertical?0:start,vertical?start:0,
                   vertical?edge:end-start,vertical?end-start:edge);
        }
        if(end==8192) for(unsigned i=1;i<=6;++i)
            replay(s,d,0,0,0,0,0,0,vertical?edge:end,vertical?end:edge,i);
    }
    std::printf("total %u over %u unmodified %u injected %u recorded %llu max %u\n",cases,over,omitted,errors,written,peak);
    MUST(peak==4096 && errors==240 && over==1690 && omitted==390);
}
