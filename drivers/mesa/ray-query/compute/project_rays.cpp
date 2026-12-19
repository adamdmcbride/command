// SPDX-License-Identifier: MIT
// Recover a regular pinhole lattice from unordered ray directions. This is
// diagnostic only. Refuse an ambiguous reconstruction instead of assigning
// approximate pixel IDs to the captured rays.
#include "query_stream.h"
#include <iomanip>
using namespace cq;
struct V {double x{},y{},z{};};
static V v(const U *p){return {fp(p[0]),fp(p[1]),fp(p[2])};}
static V operator+(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
static V operator-(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
static V operator*(V a,double k){return {a.x*k,a.y*k,a.z*k};}
static double dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
static V unit(V a){auto n=std::sqrt(dot(a,a));require(n>1e-12,"Degenerate frame");return a*(1/n);}
static V aligned(V a,V ref){return unit(a)*(dot(a,ref)<0?-1:1);}
int main(int argc,char **argv)try{
    require(argc==10,"project-rays stream.cqr hits.bin seed-ray grid-width grid-height minX minY maxX maxY");
    Stream s(argv[1]);Data hits=read(argv[2]);
    require(hits.size()==s.n*8ull,"Wrong result count");
    U seed=std::stoul(argv[3]),w=std::stoul(argv[4]),h=std::stoul(argv[5]);
    int x0=std::stoi(argv[6]),y0=std::stoi(argv[7]),x1=std::stoi(argv[8]),y1=std::stoi(argv[9]);
    require(seed<s.n&&w>1&&h>1&&uint64_t(w)*h<=s.n&&x0>=0&&y0>=0&&x1>=x0&&y1>=y0&&
            U(x1)<w&&U(y1)<h,"Bad range");
    auto p=s.ray(seed);V eye=v(p),forward;
    std::vector<U> primary;
    for(U i=0;i<s.n;i++){
        auto r=s.ray(i);
        if(!std::memcmp(p,r,12)&&!std::memcmp(p+8,r+8,12)){
            primary.push_back(i);forward=forward+v(r+4);
        }
    }
    require(primary.size()==w*h,"Seed origin, flags, mask and tree do not select one complete grid");
    forward=unit(forward);
    V right=unit(cross(forward,{0,0,1})),down=unit(cross(forward,right));
    // Find the four corners and intersect opposite boundary planes.
    V c[4];
    for(U k=0;k<4;k++){
        V dir=right*((k&1)?double(w):-double(w))+down*((k&2)?double(h):-double(h));
        double best=-1e30;
        for(auto i:primary){
            V d=v(s.ray(i)+4);
            if(dot(dir,d)>best){best=dot(dir,d);c[k]=d;}
        }
    }
    right=aligned(cross(cross(c[0],c[1]),cross(c[2],c[3])),right);
    down=aligned(cross(cross(c[0],c[2]),cross(c[1],c[3])),down);
    forward=aligned(cross(right,down),forward);
    auto project=[&](V d,V axis){return dot(d,axis)/dot(d,forward);};
    double left=project(c[0],right),top=project(c[0],down);
    double dx=(w-1)/(project(c[1],right)-left),dy=(h-1)/(project(c[2],down)-top);
    auto x=[&](V d){return dx*(project(d,right)-left);};
    auto y=[&](V d){return dy*(project(d,down)-top);};
    std::vector<bool> used(w*h);U count=0,changed=0,distance=0,uv=0;double worst=0,dt=0,duv=0;
    std::map<U,U> instances;
    for(auto i:primary){
        auto r=s.ray(i),a=r+12;const U *b=hits.data()+8*i;
        V d=v(r+4);
        double u=x(d),t=y(d);
        int col=std::lround(u),row=std::lround(t);
        worst=std::max({worst,std::abs(u-col),std::abs(t-row)});
        require(U(col)<w&&U(row)<h&&!used[row*w+col],"Duplicate or invalid pixel");
        used[row*w+col]=true;
        if(col<x0||col>x1||row<y0||row>y1)continue;
        require(!a[7]&&!b[7],"Shader-dependent candidate");
        ++count;
        if(std::memcmp(a,b,16)){++changed;continue;}
        if(!a[0])continue;
        ++instances[a[1]];
        distance+=a[4]!=b[4];uv+=a[5]!=b[5]||a[6]!=b[6];
        dt=std::max(dt,std::abs(double(fp(a[4]))-fp(b[4])));
        for(int k=5;k<7;k++)duv=std::max(duv,std::abs(double(fp(a[k]))-fp(b[k])));
    }
    std::cout<<std::setprecision(9)<<"samples="<<primary.size()<<" worst_grid_error_pixels="<<worst<<"\n";
    require(worst<0.01,"Not a regular pinhole grid");
    std::cout<<"region_rays="<<count<<" visibility_or_id_changed="<<changed
             <<" t_changed="<<distance<<" max_dt="<<dt<<" uv_changed="<<uv<<" max_duv="<<duv<<"\n";
    for(auto it:instances)std::cout<<"instance="<<it.first<<" hits="<<it.second<<"\n";
    // A blocker at the lower limit in the capture can map to a different
    // blocker, a slightly positive distance on the same triangle or a miss.
    U disagreements=0,near=0,boundary=0,sameDistance=0,laterSame=0,laterOther=0,miss=0;
    double maxDelta=0;
    for(U i=0;i<s.n;++i){
        auto r=s.ray(i),a=r+12;
        const U *b=hits.data()+8*i;
        if(!(r[8]&4))continue;
        require(!a[7]&&!b[7]&&b[0]<=1,"Invalid or shader-dependent terminating ray");
        if(a[0]&&fp(a[4])==fp(r[3])){
            ++boundary;
            if(!b[0])++miss;
            else {
                double delta=double(fp(b[4]))-fp(r[3]);
                require(delta>=0&&fp(b[4])<=fp(r[7]),"Hit outside the ray interval");
                if(delta==0)++sameDistance;
                else if(std::memcmp(a,b,16))++laterOther;
                else {++laterSame;maxDelta=std::max(maxDelta,delta);}
            }
        }
        if(a[0]==b[0])continue;
        ++disagreements;
        V fromEye=v(r)-eye;
        if(dot(fromEye,forward)>0&&x(fromEye)>=x0&&x(fromEye)<=x1&&y(fromEye)>=y0&&y(fromEye)<=y1)++near;
    }
    std::cout<<"terminating_at_lower_bound="<<boundary<<" replay_at_bound="<<sameDistance
             <<" later_same_primitive="<<laterSame<<" max_same_delta="<<maxDelta
             <<" later_other_primitive="<<laterOther<<" replay_miss="<<miss<<"\n";
    // This projection does not identify the source pixel of a secondary ray.
    std::cout<<"changed_terminating_rays="<<disagreements<<" origins_projected_in_region="<<near<<"\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
