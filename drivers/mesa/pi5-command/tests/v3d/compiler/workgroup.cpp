// Fixed workgroups only. Exercise the actual NIR pass used by V3DV,
// before the Gallium V3D system-value pass. No public limit changes.
#include "compiler/nir/nir_builder.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
extern "C" {
#include "compiler/v3d_compiler.h"
#include "common/v3d_limits.h"
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line=%d failed=%s\n",__LINE__,#x);std::exit(1);}}while(0)
static void message(const char* s,void*){fprintf(stderr,"%s\n",s);}
static bool lower(nir_shader* s){
    if(s->info.stage!=MESA_SHADER_COMPUTE||s->info.workgroup_size_variable)return false;
    auto d=s->info.workgroup_size;
    uint64_t total=uint64_t(d[0])*d[1]*d[2];
    if(total<=V3D_MAX_CSD_WG_SIZE||total>1024)return false;
    if(!nir_lower_workgroup_size(s,V3D_MAX_CSD_WG_SIZE))return false;
    v3d_optimize_nir(nullptr,s);
    nir_shader_gather_info(s,nir_shader_get_entrypoint(s));
    return true;
}
struct Case {unsigned x,y,z;};
constexpr Case cases[]={{16,1,1},{8,8,4},{256,1,1},{257,1,1},{17,17,1},{16,8,4},{32,24,1},{1023,1,1},{1024,1,1},{32,32,1},{8,8,16}};
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);
    glsl_type_singleton_init_or_ref();nir_shader_compiler_options options{};
#include "screen_opts.inc"
    v3d_device_info info{};
    info.ver=71;info.rev=10;info.compat_rev=2;info.vpm_size=16384;
    static_assert(V3D_MAX_CSD_WG_SIZE==256);
    auto compiler=v3d_compiler_init(&info,0);CHECK(compiler);
    int built=0,changed=0,barriers=0;
    for(bool exchange:{false,true})for(auto dims:cases){
        unsigned size=dims.x*dims.y*dims.z,phys=size>256?256:size;
        auto b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&options,"wg");
        auto s=b.shader;
        auto local=s->info.workgroup_size;
        local[0]=dims.x;local[1]=dims.y;local[2]=dims.z;
        s->info.num_ssbos=1;
        auto id=nir_load_local_invocation_id(&b);
        auto i=nir_load_local_invocation_index(&b);
        auto offset=nir_imul_imm(&b,i,4);
        auto value=nir_iadd(&b,nir_channel(&b,id,0),nir_iadd(&b,
            nir_imul_imm(&b,nir_channel(&b,id,1),1024),
            nir_imul_imm(&b,nir_channel(&b,id,2),1024*1024)));
        if(exchange){
            s->info.shared_size=size*4;
            nir_store_shared(&b,value,offset,.write_mask=1,.align_mul=4);
            nir_barrier(&b,.execution_scope=SCOPE_WORKGROUP,.memory_scope=SCOPE_WORKGROUP,
                        .memory_semantics=NIR_MEMORY_ACQ_REL,.memory_modes=nir_var_mem_shared);
            auto other=nir_isub(&b,nir_imm_int(&b,size-1),i);
            value=nir_load_shared(&b,1,32,nir_imul_imm(&b,other,4),.align_mul=4);
        }
        nir_store_ssbo(&b,value,nir_imm_int(&b,0),offset,.write_mask=1,.align_mul=4);
        nir_shader_gather_info(s,nir_shader_get_entrypoint(s));
        CHECK(lower(s)==(size>256));
        if(size>256)CHECK(local[0]==256&&local[1]==1&&local[2]==1);
        else CHECK(local[0]==dims.x&&local[1]==dims.y&&local[2]==dims.z);
        CHECK(!lower(s));
        nir_lower_compute_system_values_options cs{};
        nir_lower_compute_system_values(s,&cs);
        v3d_optimize_nir(nullptr,s);
        nir_shader_gather_info(s,nir_shader_get_entrypoint(s));
        unsigned stores=0,syncs=0;
        nir_foreach_function_impl(impl,s)nir_foreach_block(block,impl)nir_foreach_instr(instr,block){
            if(instr->type!=nir_instr_type_intrinsic)continue;
            auto intr=nir_instr_as_intrinsic(instr);
            stores+=intr->intrinsic==nir_intrinsic_store_ssbo;
            if(intr->intrinsic==nir_intrinsic_barrier){
                CHECK(nir_intrinsic_execution_scope(intr)==SCOPE_WORKGROUP);
                CHECK(nir_intrinsic_memory_modes(intr)&nir_var_mem_shared);
                ++syncs;
            }
        }
        CHECK(stores==(size+255)/256&&syncs==unsigned(exchange));
        v3d_key key{};v3d_prog_data *data=nullptr;uint32_t len=0;
        auto bytes=v3d_compile(compiler,&key,&data,s,message,nullptr,1,exchange,&len);
        CHECK(bytes&&data&&len);
        auto prog=reinterpret_cast<v3d_compute_prog_data*>(data);
        auto work=prog->local_size;
        printf("logical=%ux%ux%u physical=%ux%ux%u stores=%u shared=%u barrier=%d bytes=%u\n",
             dims.x,dims.y,dims.z,work[0],work[1],work[2],stores,prog->shared_size,data->has_control_barrier,len);
        CHECK(work[0]*work[1]*work[2]==phys&&data->has_control_barrier==exchange);
        CHECK(exchange?prog->shared_size>=size*4:prog->shared_size==0);
        free(bytes);ralloc_free(data);ralloc_free(s);
        ++built;changed+=size>256;barriers+=exchange;
    }
    auto b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&options,"reject");
    b.shader->info.workgroup_size[0]=1025;CHECK(!lower(b.shader));
    b.shader->info.workgroup_size[0]=512;b.shader->info.workgroup_size_variable=true;
    CHECK(!lower(b.shader));ralloc_free(b.shader);
    v3d_compiler_free(compiler);glsl_type_singleton_decref();
    printf("WG_COMPILE_PASS built=%d lowered=%d barriers=%d refused=2\n",built,changed,barriers);
}
