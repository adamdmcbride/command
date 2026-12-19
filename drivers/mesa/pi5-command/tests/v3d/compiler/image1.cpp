// SPDX-License-Identifier: MIT
// Bounded specialization for a fixed 2D write-only image. No cap changes.
#include "compiler/nir/nir_builder.h"
#include "pipe/p_state.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
extern "C" {
#include "compiler/v3d_compiler.h"
}
#define CHECK(x) do { if(!(x)){fprintf(stderr,"line %d %s\n",__LINE__,#x);std::exit(1);} }while(0)
static void message(const char *msg, void*) { fprintf(stderr,"%s\n",msg); }
static nir_alu_type type_for(pipe_format f) {
    switch(f){
        case PIPE_FORMAT_R8_UNORM:
        case PIPE_FORMAT_R8G8B8A8_UNORM:
        case PIPE_FORMAT_R16G16B16A16_FLOAT:
        case PIPE_FORMAT_R32_FLOAT:
        case PIPE_FORMAT_R32G32B32A32_FLOAT:
        case PIPE_FORMAT_R10G10B10A2_UNORM:
        case PIPE_FORMAT_R11G11B10_FLOAT: return nir_type_float32;
        case PIPE_FORMAT_R8G8B8A8_SINT:
        case PIPE_FORMAT_R32_SINT:return nir_type_int32;
        case PIPE_FORMAT_R8G8B8A8_UINT:
        case PIPE_FORMAT_R10G10B10A2_UINT:
        case PIPE_FORMAT_R32_UINT:return nir_type_uint32;
        default:return nir_type_invalid;
    }
}
struct Bindings {pipe_image_view v[PIPE_MAX_SHADER_IMAGES]{};};
struct FormatKey {pipe_format v[PIPE_MAX_SHADER_IMAGES]{};};
static nir_shader* specialize(nir_shader* base,const Bindings& bindings,FormatKey& key) {
    auto shader=nir_shader_clone(nullptr,base);
    FormatKey out{};
    auto reject=[&]()->nir_shader* {ralloc_free(shader);return nullptr;};
    bool found=false;
    nir_foreach_function_impl(impl,shader)nir_foreach_block(block,impl)nir_foreach_instr(ins,block){
        if(ins->type!=nir_instr_type_intrinsic)continue;
        auto store=nir_instr_as_intrinsic(ins);
        if(store->intrinsic!=nir_intrinsic_image_store||nir_intrinsic_format(store)!=PIPE_FORMAT_NONE)continue;
        if(!nir_src_is_const(store->src[0])||nir_intrinsic_image_dim(store)!=GLSL_SAMPLER_DIM_2D||
            nir_intrinsic_image_array(store)||!(nir_intrinsic_access(store)&ACCESS_NON_READABLE))return reject();
        unsigned slot=nir_src_as_uint(store->src[0]);
        if(slot>=PIPE_MAX_SHADER_IMAGES)return reject();
        auto& image=bindings.v[slot];
        if(!image.resource||image.resource->target!=PIPE_TEXTURE_2D||image.resource->nr_samples>1||
           !(image.access&PIPE_IMAGE_ACCESS_WRITE)||type_for(image.format)==nir_type_invalid||
           type_for(image.format)!=nir_intrinsic_src_type(store))return reject();
        out.v[slot]=image.format;nir_intrinsic_set_format(store,image.format);found=true;
    }
    if(!found)return reject();
    key=out;
    return shader;
}
static nir_shader* sample(const nir_shader_compiler_options& options,pipe_format fmt,nir_alu_type t,int slot) {
    auto b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&options,"store");auto s=b.shader;
    s->info.num_images=4;s->info.workgroup_size[0]=8;s->info.num_ssbos=1;
    auto i=nir_load_local_invocation_index(&b),zero=nir_imm_int(&b,0);
    auto color=nir_load_ssbo(&b,4,32,zero,nir_imul_imm(&b,i,16),.align_mul=16);
    auto coord=nir_vec4(&b,i,zero,zero,zero);
    nir_image_store(&b,slot<0?i:nir_imm_int(&b,slot),coord,zero,color,zero,
        .image_dim=GLSL_SAMPLER_DIM_2D,.format=fmt,.access=ACCESS_NON_READABLE,.src_type=t);
    nir_shader_gather_info(s,nir_shader_get_entrypoint(s));
    return s;
}
struct Code {uint64_t *data;uint32_t bytes;};
static Code compile(const v3d_compiler* compiler,nir_shader* s) {
    v3d_key key{};v3d_prog_data *data=nullptr;uint32_t len=0;
    auto code=v3d_compile(compiler,&key,&data,s,message,nullptr,1,1,&len);
    CHECK(code&&data&&len);ralloc_free(data);return {code,len};
}
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);glsl_type_singleton_init_or_ref();
    nir_shader_compiler_options options{};
#include "screen_opts.inc"
    v3d_device_info info{};info.ver=71;info.rev=10;info.compat_rev=2;info.vpm_size=16384;
    auto compiler=v3d_compiler_init(&info,0);CHECK(compiler);
    pipe_resource backing{};backing.target=PIPE_TEXTURE_2D;
    int passed=0,refused=0;
    for(auto type:{nir_type_float32,nir_type_uint32,nir_type_int32}){
        auto base=sample(options,PIPE_FORMAT_NONE,type,3);
        FormatKey prev{};Bindings bindings;
        for(auto fmt:{PIPE_FORMAT_R8_UNORM,PIPE_FORMAT_R8G8B8A8_UNORM,PIPE_FORMAT_R16G16B16A16_FLOAT,
            PIPE_FORMAT_R32_FLOAT,PIPE_FORMAT_R32G32B32A32_FLOAT,PIPE_FORMAT_R10G10B10A2_UNORM,
            PIPE_FORMAT_R11G11B10_FLOAT,PIPE_FORMAT_R8G8B8A8_SINT,PIPE_FORMAT_R32_SINT,
            PIPE_FORMAT_R8G8B8A8_UINT,PIPE_FORMAT_R10G10B10A2_UINT,PIPE_FORMAT_R32_UINT,
            PIPE_FORMAT_R8G8B8A8_UNORM,PIPE_FORMAT_R8G8B8A8_UINT,PIPE_FORMAT_R8G8B8A8_SINT}){
            auto& img=bindings.v[3];img.resource=&backing;img.format=fmt;img.access=PIPE_IMAGE_ACCESS_WRITE;
            FormatKey key{};auto out=specialize(base,bindings,key);
            if(type!=type_for(fmt)){CHECK(!out&&!key.v[3]);refused++;continue;}
            CHECK(out&&key.v[3]==fmt&&prev.v[3]!=fmt);prev=key;
            auto typed=sample(options,fmt,type,3);
            auto a=compile(compiler,out),b=compile(compiler,typed);
            CHECK(a.bytes==b.bytes&&!memcmp(a.data,b.data,a.bytes));
            printf("format=%u bytes=%u typed_match=1\n",unsigned(fmt),a.bytes);
            free(a.data);free(b.data);ralloc_free(out);ralloc_free(typed);++passed;
        }
        auto& img=bindings.v[3];FormatKey key{};
        img.format=type==nir_type_float32?PIPE_FORMAT_R32_FLOAT:type==nir_type_uint32?PIPE_FORMAT_R32_UINT:PIPE_FORMAT_R32_SINT;
        img.resource=nullptr;CHECK(!specialize(base,bindings,key));img.resource=&backing;
        img.access=PIPE_IMAGE_ACCESS_READ;CHECK(!specialize(base,bindings,key));img.access=PIPE_IMAGE_ACCESS_WRITE;
        backing.nr_samples=4;CHECK(!specialize(base,bindings,key));backing.nr_samples=0;
        for(int slot:{-1,64}){auto invalid=sample(options,PIPE_FORMAT_NONE,type,slot);
            CHECK(!specialize(invalid,bindings,key));ralloc_free(invalid);}
        img.format=PIPE_FORMAT_NONE;CHECK(!specialize(base,bindings,key));refused+=6;
        ralloc_free(base);
    }
    v3d_compiler_free(compiler);glsl_type_singleton_decref();
    CHECK(passed==15&&refused==48);
    printf("STORE_PASS formats=12 comparisons=%d refusals=%d\n",passed,refused);
}
