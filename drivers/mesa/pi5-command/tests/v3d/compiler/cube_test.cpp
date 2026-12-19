#include "cube_fixture.hpp"
#include "cube_variant.hpp"
static void verify(unsigned face,float s,float t,float length){
    const float dirs[6][3]={{1,-t,-s},{-1,-t,s},{s,1,t},{s,-1,-t},{s,-t,1},{-s,-t,-1}};
    const float *v=dirs[face];
    auto b=nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT,&options,"cube");
    auto coord=nir_imm_vec3(&b,length*v[0],length*v[1],length*v[2]);
    auto a=sample(&b,coord);
    auto unchanged=sample(&b,coord);
    unchanged->texture_index=unchanged->sampler_index=2;
    auto lod=nir_get_tex_src(a,nir_tex_src_lod);
    CHECK(!command_v3d_lower_cube_lod(b.shader,0));
    CHECK(command_v3d_lower_cube_lod(b.shader,32));
    CHECK(!command_v3d_lower_cube_lod(b.shader,32));
    CHECK(unchanged->sampler_dim==GLSL_SAMPLER_DIM_CUBE&&!unchanged->is_array);
    CHECK(nir_get_tex_src(unchanged,nir_tex_src_coord)==coord);
    CHECK(a->is_array&&a->sampler_dim==GLSL_SAMPLER_DIM_2D);
    CHECK(nir_get_tex_src(a,nir_tex_src_lod)==lod&&a->sampler_index==5&&a->texture_index==5);
    while(nir_opt_constant_folding(b.shader)){}
    auto p=nir_src_as_const_value(a->src[0].src);
    CHECK(p&&p[2].f32==face);
    CHECK(fabsf(p[0].f32-(1+s)*0.5f)<1e-6f&&fabsf(p[1].f32-(1+t)*0.5f)<1e-6f);
    ralloc_free(b.shader);
}
static float derivative(unsigned face,float scale,float desired,bool normalize_first){
    auto b=nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT,&options,"gradient");
    const int axis=face/2;
    float v[]={0.125f,0.25f,0.5f};
    v[axis]=face%2?-1.f:1.f;
    float delta[3];
    for(int i=0;i<3;++i)delta[i]=0.125f*v[i]*scale;
    delta[(axis+1)%3]+=scale*std::exp2(desired)/32.f;
    auto d=nir_imm_vec3(&b,delta[0],delta[1],delta[2]);
    auto none=nir_imm_vec3(&b,0,0,0);
    auto tex=sample(&b,nir_imm_vec3(&b,v[0]*scale,v[1]*scale,v[2]*scale));
    nir_tex_instr_remove_src(tex,1);
    tex->op=nir_texop_txd;
    nir_tex_instr_add_src(tex,nir_tex_src_ddx,d);
    nir_tex_instr_add_src(tex,nir_tex_src_ddy,none);
    if(normalize_first)nir_normalize_cubemap_coords(b.shader);
    CHECK(command_cube_gradients(b.shader));
    CHECK(tex->op==nir_texop_txl);
    if(!normalize_first)nir_normalize_cubemap_coords(b.shader);
    CHECK(command_v3d_lower_cube_lod(b.shader,32));
    // The mock image has 64x64 faces. Fold only the texture-size query.
    int queries=0;
    nir_foreach_block(block,b.impl){
        nir_foreach_instr_safe(instr,block){
            if(instr->type!=nir_instr_type_tex)continue;
            auto q=nir_instr_as_tex(instr);
            if(q->op!=nir_texop_txs)continue;
            CHECK(q->def.num_components==2);
            b.cursor=nir_before_instr(instr);
            auto size=nir_imm_ivec2(&b,64,64);
            nir_def_rewrite_uses(&q->def,size);
            ++queries;
        }
    }
    CHECK(queries==1);
    while(nir_opt_constant_folding(b.shader)){}
    auto p=nir_src_as_const_value(tex->src[nir_tex_instr_src_index(tex,nir_tex_src_lod)].src);
    CHECK(p);float value=p[0].f32;ralloc_free(b.shader);return value;
}
int main(){
    glsl_type_singleton_init_or_ref();
    pipe_sampler_view view{};
    pipe_sampler_state sampler{};
    view.target=PIPE_TEXTURE_CUBE;
    view.u.tex.first_layer=6;
    view.u.tex.last_layer=11;
    CHECK(command_cube_mask(&view,&sampler,31)==0x80000000u);
    CHECK(!command_cube_mask(&view,&sampler,32));
    CHECK(!command_cube_mask(nullptr,&sampler,1));
    CHECK(!command_cube_mask(&view,nullptr,1));
    sampler.seamless_cube_map=true;
    CHECK(!command_cube_mask(&view,&sampler,1));
    sampler={}; sampler.max_anisotropy=2;
    CHECK(!command_cube_mask(&view,&sampler,1));
    sampler={}; sampler.compare_mode=1;
    CHECK(command_cube_mask(&view,&sampler,1)==2u);
    sampler={}; sampler.lod_bias=1.0f;
    CHECK(!command_cube_mask(&view,&sampler,1));
    sampler={}; view.u.tex.last_layer=10;
    CHECK(!command_cube_mask(&view,&sampler,1));
    view.u.tex.last_layer=11; view.target=PIPE_TEXTURE_2D_ARRAY;
    CHECK(!command_cube_mask(&view,&sampler,1));
    for(int k=0;k<7;++k){
        auto b=nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT,&options,"ignored");
        auto coord=nir_imm_vec3(&b,0,0,1);
        auto a=sample(&b,coord);
        switch(k){
            case 0:a->is_shadow=true;break;
            case 1:a->is_sparse=true;break;
            case 2:a->sampler_index=2;break;
            case 3:a->is_array=true;break;
            case 4:a->op=nir_texop_txd;break;
            case 5:a->op=nir_texop_tg4;break;
            case 6:a->texture_index=a->sampler_index=32;break;
        }
        CHECK(!command_v3d_lower_cube_lod(b.shader,~0u));
        CHECK(nir_get_tex_src(a,nir_tex_src_coord)==coord);
        ralloc_free(b.shader);
    }
    int gradients=0, controls=0;
    for(unsigned f=0;f<6;f++)for(float scale:{0.25f,1.f,4.f})for(float lod:{0.f,0.5f,1.f,1.5f,2.f}){
        CHECK(fabsf(derivative(f,scale,lod,false)-lod)<1e-5f);
        ++gradients;
        if(scale!=1.f){
            CHECK(fabsf(derivative(f,scale,lod,true)-lod)>1.9f);
            ++controls;
        }
    }
    printf("GRADIENT_PASS correct=%d wrong_order_detected=%d\n",gradients,controls);
    int count=0;
    for(unsigned f=0;f<6;f++)for(float scale:{0.25f,1.f,7.f})
        for(int i=-15;i<=15;++i)for(int j=-15;j<=15;++j){
            verify(f,i/16.f,j/16.f,scale);count++;
        }
    glsl_type_singleton_decref();
    printf("NIR_PASS state=10 ignored=7 faces=6 coordinates=%d mask=ok lod=ok second_sampler=unchanged repeat=unchanged\n",count);
}
