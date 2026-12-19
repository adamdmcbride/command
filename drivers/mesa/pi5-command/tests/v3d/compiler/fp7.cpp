#include "pipe/p_screen.h"
// SPDX-License-Identifier: MIT
// Offline-only. Compile dynamic input shader arithmetic using Mesa's fp64 library.
#include "compiler/nir/nir_builder.h"
#include "mesa/main/mtypes.h"
#include "compiler/glsl/standalone.h"
#include "compiler/glsl/glsl_to_nir.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <array>
#include <vector>
#include <limits>
#include <cstdlib>
#include <cstring>
extern "C" {
#include "compiler/v3d_compiler.h"
}
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d %s\n",__LINE__,#x);exit(1);}}while(0)
static void message(const char *s,void*){fprintf(stderr,"%s\n",s);}
static gl_context context;
int main(int argc, char **argv) {
    CHECK(argc==2);setvbuf(stdout,nullptr,_IOLBF,0);
    standalone_options flags{};flags.glsl_version=450;
    auto program=standalone_compile_shader(&flags,1,argv+1,&context);
    CHECK(program);
    nir_shader_compiler_options options{};
#include "screen_opts.inc"
    options.lower_doubles_options=static_cast<nir_lower_doubles_options>(
        nir_lower_fp64_full_software|nir_lower_ddiv|nir_lower_dsub|nir_lower_dceil|nir_lower_dsqrt|nir_lower_drcp|nir_lower_drsq);
    context.screen->nir_options[MESA_SHADER_VERTEX]=&options;
    auto lib=glsl_float64_funcs_to_nir(&context,&options);
    CHECK(lib);
    unsigned funcs=0;nir_foreach_function(f,lib){funcs+=!!f->impl;}
    printf("soft_fp64_functions=%u\n",funcs);
    v3d_device_info info{};info.ver=71;info.rev=10;info.compat_rev=2;info.vpm_size=16384;
    auto compiler=v3d_compiler_init(&info,0);CHECK(compiler);
    const char* names[]={"neg","abs","add","mul","min","max","sqrt","div"};
    int built=0;
    unsigned exact=0,close=0,miss=0,unable=0;
    for(unsigned op=0;op<8;++op){
        auto b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&options,"fp64");
        auto s=b.shader;
        s->info.workgroup_size[0]=16;s->info.num_ssbos=1;
        auto addr=nir_imul_imm(&b,nir_load_local_invocation_index(&b),24);
        auto load=[&](int n){
           auto pair=nir_load_ssbo(&b,2,32,nir_imm_int(&b,0),nir_iadd_imm(&b,addr,n),.align_mul=8);
           return nir_pack_64_2x32(&b,pair);
        };
        auto a=load(0), c=load(8);
        nir_def* d=nullptr;
        switch(op) {
          case 0:d=nir_fneg(&b,a);break;
          case 1:d=nir_fabs(&b,a);break;
          case 2:d=nir_fadd(&b,a,c);break;
          case 3:d=nir_fmul(&b,a,c);break;
          case 4:d=nir_fmin(&b,a,c);break;
          case 5:d=nir_fmax(&b,a,c);break;
          case 6:d=nir_fsqrt(&b,a);break;
          case 7:d=nir_fdiv(&b,a,c);break;
        }
        nir_store_ssbo(&b,nir_unpack_64_2x32(&b,d),nir_imm_int(&b,0),nir_iadd_imm(&b,addr,16),.write_mask=3,.align_mul=8);
        printf("testing=%s\n",names[op]);
        for(int round=0;round<12;++round) {
            bool progress=nir_lower_doubles(s,lib,options.lower_doubles_options);
            progress|=nir_lower_int64(s);
            progress|=nir_lower_64bit_phis(s);
            v3d_optimize_nir(nullptr,s);
            if(!progress)break;
        }
        unsigned wide=0,alu=0;
        nir_foreach_function_impl(impl,s)nir_foreach_block(block,impl)nir_foreach_instr(instr,block){
            if(instr->type==nir_instr_type_alu)++alu;
            auto def=nir_instr_def(instr);
            if(def&&def->bit_size==64)++wide;
        }
        printf("op=%s alu=%u wide=%u\n",names[op],alu,wide);
        if(!wide){
            nir_shader_gather_info(s,nir_shader_get_entrypoint(s));
            v3d_key key{};v3d_prog_data *data=nullptr;uint32_t len=0;
            auto code=v3d_compile(compiler,&key,&data,s,message,nullptr,1,op,&len);
            CHECK(code&&data&&len);printf("compiled=%s bytes=%u\n",names[op],len);
            free(code);ralloc_free(data);++built;
        }
        std::vector<std::array<double,2>> cases={{0.,1.},{1.,3.},{2.,5.},{3.25,-4.5},{1.0000000000000002,-1.0},
            {0x1.fffffffffffffp+51,0.25},{0x1p-150,0x1p-119},{0x1p+400,0x1p+200},
            {0x1p-600,0x1p-200},{3.141592653589793,2.718281828459045},{81.,9.},{1.,0x1p-53},{1.0,0x1.0000000000001p-53},{1.0,0x1.8p-53},{0x1.0000000000001p0,0x1p-53},
            {0x1.0000000000003p-1022,0.5},{0x1.0000000000001p-1022,0.5}};
        for(int exponent=-1022;exponent<=920;exponent+=53) {
            for(int odd=0;odd<=1;odd++) {
                double a=std::ldexp(odd?0x1.0000000000001p0:1.0,exponent);
                if(exponent>=-968)for(auto ratio:{1.0,1.5,0x1.0000000000001p0,0x1.fffffffffffffp-1})
                    cases.push_back({a,std::ldexp(ratio,exponent-53)});
            }
        }
        for(int i=1;i<=48;i++){
            cases.push_back({std::ldexp(1.0+i*0x1p-52,-1022),0.5});
            cases.push_back({std::ldexp(1.0+i*0x1p-52,-1022),-0.5});
        }
        if(op!=2&&op!=3)cases.resize(17);
        for(auto& pair:cases){
            auto test=nir_shader_clone(nullptr,s);
            unsigned loads=0;
            nir_foreach_function_impl(impl,test)nir_foreach_block(block,impl)nir_foreach_instr_safe(ins,block){
                if(ins->type!=nir_instr_type_intrinsic)continue;
                auto intr=nir_instr_as_intrinsic(ins);
                if(intr->intrinsic!=nir_intrinsic_load_ssbo)continue;
                if(intr->def.num_components!=2 || intr->def.bit_size!=32 || loads>1)break;
                // Inject inputs AFTER FP64 and int64 lowering to exercise the actual expanded IR.
                auto r=nir_builder_at(nir_before_instr(ins));uint64_t bits;
                unsigned which=(op==0||op==1||op==6)?0:loads;
                memcpy(&bits,&pair[which],8);
                auto value=nir_imm_ivec2(&r,uint32_t(bits),uint32_t(bits>>32));
                nir_def_rewrite_uses(&intr->def,value);nir_instr_remove(ins);++loads;
            }
            for(int i=0;i<512;i++){
                bool dirty=nir_opt_constant_folding(test);
                dirty|=nir_opt_dce(test);dirty|=nir_opt_dead_cf(test);dirty|=nir_opt_remove_phis(test);
                if(!dirty)break;
            }
            bool done=false;
            nir_foreach_function_impl(impl,test)nir_foreach_block(block,impl)nir_foreach_instr(ins,block){
               if(ins->type!=nir_instr_type_intrinsic)continue;
               auto intr=nir_instr_as_intrinsic(ins);
               if(intr->intrinsic!=nir_intrinsic_store_ssbo || !loads ||
                  !nir_src_is_const(intr->src[0])||intr->src[0].ssa->num_components!=2)continue;
               auto val=nir_src_as_const_value(intr->src[0]);uint64_t bits=val[0].u32|(uint64_t(val[1].u32)<<32);
               double got;memcpy(&got,&bits,8);
               auto x=pair[0],y=pair[1];double expected[]={-x,std::abs(x),x+y,x*y,std::min(x,y),std::max(x,y),std::sqrt(x),x/y};
               uint64_t ref;memcpy(&ref,&expected[op],8);auto diff=bits>ref?bits-ref:ref-bits;
               if(!diff)++exact;else if(op==6&&diff<=1){++close;printf("close op=%s a=%a b=%a got=%a want=%a\n",names[op],x,y,got,expected[op]);}else{++miss;printf("mismatch op=%s a=%a b=%a got=%a want=%a\n",names[op],x,y,got,expected[op]);}
               done=true;
            }
            CHECK(loads==((op==0||op==1||op==6)?1u:2u));
            if(!done){ ++unable;}
            ralloc_free(test);
        }
        printf("accumulated exact=%u close=%u miss=%u unresolved=%u\n",exact,close,miss,unable);
        ralloc_free(s);
    }
    ralloc_free(lib);v3d_compiler_free(compiler);
    standalone_compiler_cleanup(program,&context);
    printf("FP64_RESULT compiled=%d of=8\n",built);return built==8&&!miss&&!unable&&exact+close>800?0:3;
}
