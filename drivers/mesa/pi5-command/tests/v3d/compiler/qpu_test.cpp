#include "cube_fixture.hpp"
#include "cube_variant.hpp"
extern "C" {
#include "compiler/v3d_compiler.h"
#include "qpu/qpu_disasm.h"
}
static void message(const char *s,void*){fprintf(stderr,"%s\n",s);}
int main(){
  glsl_type_singleton_init_or_ref();
#include "screen_opts.inc"
  v3d_device_info info{};
  info.ver=71;info.rev=10;info.compat_rev=2;info.vpm_size=16384;
  auto compiler=v3d_compiler_init(&info,0);
  CHECK(compiler);
  for(bool shadow:{false,true})for(int width:{16,32})for(int op:{0,1,2,3,4})for(int mode:{0,1}){
    auto b=nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT,&options,"v3d_cube");
    auto zero=nir_imm_int(&b,0);
    auto dir=nir_load_uniform(&b,3,32,zero,.range=12,.dest_type=nir_type_float32);
    auto dx=nir_imm_vec3(&b,.25,0,0);
    auto dy=nir_imm_vec3(&b,0,.25,0);
    auto tex=sample(&b,dir,shadow);
    if(op==1){nir_tex_instr_remove_src(tex,1);tex->op=nir_texop_tex;}
    if(op==2){tex->src[1].src_type=nir_tex_src_bias;tex->op=nir_texop_txb;}
    if(op==3){
        nir_tex_instr_remove_src(tex,1);
        tex->op=nir_texop_txd;
        nir_tex_instr_add_src(tex,nir_tex_src_ddx,dx);
        nir_tex_instr_add_src(tex,nir_tex_src_ddy,dy);
    }
    if(op==4){
        nir_tex_instr_remove_src(tex,1);
        tex->op=nir_texop_tg4;
        tex->component=shadow?0:2;
        tex->def.num_components=4;
        tex->is_new_style_shadow=false;
        CHECK(nir_tex_instr_dest_size(tex)==tex->def.num_components);
    }
    auto color=nir_variable_create(b.shader,nir_var_shader_out,glsl_vec4_type(),"color");
    color->data.location=FRAG_RESULT_DATA0;
    color->data.driver_location=0;
    nir_io_semantics out{};
    out.location=FRAG_RESULT_DATA0;out.num_slots=1;
    auto result=shadow&&op!=4?nir_replicate(&b,&tex->def,4):&tex->def;
    nir_store_output(&b,result,zero,.write_mask=15,.src_type=nir_type_float32,.io_semantics=out);
    b.shader->info.outputs_written=BITFIELD64_BIT(FRAG_RESULT_DATA0);
    b.shader->info.io_lowered=true;
    b.shader->num_uniforms=3;
    b.shader->num_outputs=1;
    BITSET_SET(b.shader->info.textures_used,5);
    BITSET_SET(b.shader->info.samplers_used,5);
    pipe_sampler_view view{};
    pipe_sampler_state state{};
    view.target=PIPE_TEXTURE_CUBE;
    view.u.tex.last_layer=5;
    state.seamless_cube_map=!mode;state.compare_mode=shadow;
    auto mask=command_cube_mask(&view,&state,5);
    CHECK(mask==unsigned(mode?32:0));
    command_cube_gradients(b.shader);
    CHECK(op!=3||tex->op==nir_texop_txl);
    nir_normalize_cubemap_coords(b.shader);
    auto variant=command_cube_variant(b.shader,mask);
    CHECK(bool(variant)==bool(mode));
    if(mode&&op==4){
        int n=0;
        nir_foreach_function_impl(impl,variant) nir_foreach_block(block,impl) nir_foreach_instr(instr,block){
            if(instr->type!=nir_instr_type_tex)continue;
            auto g=nir_instr_as_tex(instr);++n;
            CHECK(g->op==nir_texop_tg4 && g->component==tex->component);
            CHECK(g->is_array && g->sampler_dim==GLSL_SAMPLER_DIM_2D);
            CHECK(g->is_shadow==shadow && g->def.num_components==4);
        }
        CHECK(n==1);
    }
    CHECK(tex->sampler_dim==GLSL_SAMPLER_DIM_CUBE&&!tex->is_array);
    CHECK(!command_cube_variant(b.shader,0));
    v3d_fs_key key{};key.cbufs=1;key.base.sampler_is_32b=width==32?32:0;key.logicop_func=PIPE_LOGICOP_COPY;
    v3d_prog_data *data=nullptr;
    uint32_t size=0;
    auto bytes=v3d_compile(compiler,&key.base,&data,variant?variant:b.shader,message,nullptr,1,mode,&size);
    CHECK(bytes&&size&&data);
    unsigned compare=0,cube=0,array=0,layer=0;
    for(unsigned i=0;i<size/8;i++){
        auto line=v3d_qpu_disasm(&info,bytes[i]);
        CHECK(line);
        if(strstr(line,"tmu"))fprintf(stderr,"%s\n",line);
        compare+=strstr(line,"tmudref")!=nullptr;
        layer+=strstr(line,"tmui,")!=nullptr;
        cube+=strstr(line,"tmuscm")!=nullptr;
        array+=strstr(line,"tmuslod")!=nullptr;
        ralloc_free(const_cast<char*>(line));
    }
    printf("V3D71 width=%d op=%d mask=%d bytes=%u tmuscm=%u tmuslod=%u tmui=%u shadow=%d dref=%u\n",width,op,mode?32:0,size,cube,array,layer,shadow,compare);
    fflush(stdout);
    CHECK(compare==unsigned(shadow));
    CHECK(mode?(cube==unsigned(op==1||op==2)&&array==unsigned(op!=4)&&layer==1):(cube==1&&array==0&&layer==0));
    if(variant)ralloc_free(variant);
    free(bytes);ralloc_free(data);ralloc_free(b.shader);
  }
  v3d_compiler_free(compiler);
  glsl_type_singleton_decref();
}
