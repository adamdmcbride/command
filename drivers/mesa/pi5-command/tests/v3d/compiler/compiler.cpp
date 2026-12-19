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
#include "fixed_compute.hpp"
static v3d_device_info info{};
static bool lower(nir_shader *s) { return command_lower_fixed_compute(&info, s); }
struct Case {unsigned x,y,z;};
constexpr Case cases[]={{16,1,1},{63,1,1},{64,1,1},{65,1,1},{9,9,1},{8,8,2},{3,5,17},{8,8,4},{256,1,1},{257,1,1},{17,17,1},{16,8,4},{32,24,1},{1023,1,1},{1024,1,1},{32,32,1},{8,8,16}};
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);
    glsl_type_singleton_init_or_ref();nir_shader_compiler_options options{};
#include "screen_opts.inc"

    info.ver=71;info.rev=10;info.compat_rev=2;info.vpm_size=16384;
    static_assert(V3D_MAX_CSD_WG_SIZE==256);
    auto compiler=v3d_compiler_init(&info,0);CHECK(compiler);
    int built=0,changed=0,barriers=0;
    for(bool exchange:{false,true})for(auto dims:cases){
        unsigned size=dims.x*dims.y*dims.z,phys=size>WIDTH?WIDTH:size;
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
        CHECK(lower(s)==(size>WIDTH));
        if(size>WIDTH)CHECK(local[0]==WIDTH&&local[1]==1&&local[2]==1);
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
        CHECK(stores==(size+WIDTH-1)/WIDTH&&syncs==unsigned(exchange));
        v3d_key key{};v3d_prog_data *data=nullptr;uint32_t len=0;
        auto bytes=v3d_compile(compiler,&key,&data,s,message,nullptr,1,exchange,&len);
        CHECK(bytes&&data&&len);
        auto prog=reinterpret_cast<v3d_compute_prog_data*>(data);
        auto work=prog->local_size;
        printf("logical=%ux%ux%u physical=%ux%ux%u stores=%u shared=%u barrier=%d bytes=%u\n",
             dims.x,dims.y,dims.z,work[0],work[1],work[2],stores,prog->shared_size,data->has_control_barrier,len);
        unsigned logical[]={dims.x,dims.y,dims.z};
        CHECK(command_dispatch_width(logical, work)==phys);
        CHECK(work[0]*work[1]*work[2]==phys&&data->has_control_barrier==exchange);
        CHECK(exchange?prog->shared_size>=size*4:prog->shared_size==0);
        free(bytes);ralloc_free(data);ralloc_free(s);
        ++built;changed+=size>WIDTH;barriers+=exchange;
    }
    CHECK(command_compute_supported(&info));
    unsigned trials = 0;
    for (unsigned n = 0; n <= 1025; ++n) {
        unsigned req[]={n,1,1};
        uint16_t result[]={uint16_t(n>WIDTH?WIDTH:n),1,1};
        CHECK(command_dispatch_width(req,result)==(n==0||n>1024?0:(n>WIDTH?WIDTH:n)));
        ++trials;
    }
    unsigned overflow[]={0x80000000u,2,2}, bigz[]={1,1,257}, legal[]={16,16,1};
    uint16_t var[]={0,0,0}, miss[]={32,1,1}, big[]={WIDTH,1,1};
    CHECK(!command_dispatch_width(overflow,big));
    CHECK(!command_dispatch_width(bigz,big));
    CHECK(!command_dispatch_width(legal,miss));
    CHECK(command_dispatch_width(legal,var)==256);
    auto b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&options,"reject");
    b.shader->info.workgroup_size[0]=1024;
    info.rev=6;CHECK(!lower(b.shader));info.rev=10;
    info.compat_rev=0;CHECK(!lower(b.shader));info.compat_rev=2;
    info.ver=42;CHECK(!lower(b.shader));info.ver=71;
    b.shader->info.workgroup_size[0]=1;
    b.shader->info.workgroup_size[2]=257;CHECK(!lower(b.shader));b.shader->info.workgroup_size[2]=1;
    b.shader->info.workgroup_size[0]=1025;CHECK(!lower(b.shader));
    b.shader->info.workgroup_size[0]=512;b.shader->info.workgroup_size_variable=true;
    CHECK(!lower(b.shader));ralloc_free(b.shader);
    v3d_compiler_free(compiler);glsl_type_singleton_decref();
    printf("WG_COMPILE_PASS built=%d lowered=%d barriers=%d shader_refusals=6 widths=%u threshold=%d\n",built,changed,barriers,trials,WIDTH);
}
