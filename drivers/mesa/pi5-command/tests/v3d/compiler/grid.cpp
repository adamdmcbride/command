// Independent lab reference only. Use Mesa's unchanged C++ tessellator.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>
#include "p_tessellator.h"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line=%d failed=%s\n",__LINE__,#x);std::exit(1);}}while(0)
int main(){
    setvbuf(stdout,nullptr,_IOLBF,0);
    unsigned cases=0,zero=0,quads=0,others=0,grid=0;
    double maxError=0;
    for(auto domain:{MESA_PRIM_QUADS,MESA_PRIM_TRIANGLES,MESA_PRIM_LINES})
    for(auto spacing:{PIPE_TESS_SPACING_EQUAL,PIPE_TESS_SPACING_FRACTIONAL_ODD,PIPE_TESS_SPACING_FRACTIONAL_EVEN})
    for(bool cw:{false,true})for(bool points:{false,true}){
        auto oracle=p_tess_init(domain,spacing,cw,points);CHECK(oracle);
        for(float level:{0.f,1.f,1.25f,3.f,4.f,7.25f,16.f,32.f,64.f,0.f,2.f}){
            pipe_tessellation_factors f{{level,level,level,level},{level,level},{}};
            pipe_tessellator_data out{};
            p_tessellate(oracle,&f,&out);
            ++cases;
            if(!level){CHECK(!out.num_indices&&!out.num_domain_points);++zero;continue;}
            CHECK(out.num_indices&&out.num_domain_points);
            for(unsigned i=0;i<out.num_indices;i++)CHECK(out.indices[i]<out.num_domain_points);
            if(points)CHECK(out.num_indices==out.num_domain_points);
            else if(domain==MESA_PRIM_LINES)CHECK(out.num_indices%2==0);
            else CHECK(out.num_indices%3==0);
            unsigned n=unsigned(std::ceil(level));
            std::vector<unsigned> seen((n+1)*(n+1),0);
            bool compare=domain==MESA_PRIM_QUADS&&spacing==PIPE_TESS_SPACING_EQUAL;
            for(unsigned i=0;i<out.num_domain_points;i++){
                double u=out.domain_points_u[i],v=out.domain_points_v[i];
                CHECK(u>=0&&u<=1&&v>=0&&v<=1);
                if(domain==MESA_PRIM_TRIANGLES)CHECK(u+v<=1.0001);
                if(!compare)continue;
                unsigned x=unsigned(std::round(u*n)),y=unsigned(std::round(v*n));
                CHECK(x<=n&&y<=n);
                ++seen[y*(n+1)+x];
                double err=std::max(std::abs(u-double(x)/n),std::abs(v-double(y)/n));
                maxError=std::max(maxError,err);
                CHECK(err<=1.0/65536.0);
            }
            if(compare){
                CHECK(out.num_domain_points==(n+1)*(n+1));
                for(auto count:seen)CHECK(count==1);
                if(!points)CHECK(out.num_indices==6*n*n);
                ++grid;
            }
            if(domain==MESA_PRIM_QUADS)++quads;else ++others;
        }
        p_tess_destroy(oracle);
    }
    printf("MESA_ORACLE_PASS cases=%u culls=%u quads=%u other=%u uniform_grids=%u max_coordinate_error=%.10g\n",
           cases,zero,quads,others,grid,maxError);
}
