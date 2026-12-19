#include "compiler/nir/nir_builder.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
extern "C" bool command_v3d_lower_cube_lod(nir_shader*,uint32_t);
#define CHECK(cond) do { if(!(cond)){fprintf(stderr,"failed line %d: %s\n",__LINE__,#cond);std::exit(1);} }while(0)
static nir_shader_compiler_options options{};
static nir_tex_instr *sample(nir_builder *b,nir_def *coord,bool shadow=false){
    auto lod=nir_imm_float(b,2);
    auto t=nir_tex_instr_create(b->shader,shadow?3:2);
    t->op=nir_texop_txl;
    t->dest_type=nir_type_float32;
    t->sampler_dim=GLSL_SAMPLER_DIM_CUBE;
    t->texture_index=t->sampler_index=5;
    t->coord_components=3;
    t->src[0].src_type=nir_tex_src_coord;
    t->src[0].src=nir_src_for_ssa(coord);
    t->src[1].src_type=nir_tex_src_lod;
    t->src[1].src=nir_src_for_ssa(lod);
    if(shadow){
        t->is_shadow=true;
        t->is_new_style_shadow=true;
        t->src[2].src_type=nir_tex_src_comparator;
        t->src[2].src=nir_src_for_ssa(nir_imm_float(b,0.375f));
    }
    nir_def_init(&t->instr,&t->def,shadow?1:4,32);
    nir_builder_instr_insert(b,&t->instr);
    return t;
}
