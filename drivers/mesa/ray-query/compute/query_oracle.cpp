// SPDX-License-Identifier: MIT
// Independent double-precision world-space check of opaque triangle queries.
// Rebuild a median tree from positions. Ignore all captured bounds, inverse
// transforms, traversal order and distance calculations. Reject unsupported
// inputs instead of guessing at the application's any-hit behavior.
#include "query_stream.h"
#include <thread>
#include <iomanip>
using namespace cq;
struct Vec {double x[3];};
static Vec vec(const U* p){return {fp(p[0]),fp(p[1]),fp(p[2])};}
static Vec sub(Vec a,Vec b){for(int k=0;k<3;k++)a.x[k]-=b.x[k];return a;}
static double dot(Vec a,Vec b){return a.x[0]*b.x[0]+a.x[1]*b.x[1]+a.x[2]*b.x[2];}
static Vec cross(Vec a,Vec b){
    Vec c{};
    for(int k=0;k<3;k++){int i=(k+1)%3,j=(k+2)%3;c.x[k]=a.x[i]*b.x[j]-a.x[j]*b.x[i];}
    return c;
}
static Vec transform(const U* m,Vec a){
    Vec b{};
    for(int k=0;k<3;k++,m+=4)b.x[k]=dot(vec(m),a)+fp(m[3]);
    return b;
}
struct Tri {
    Vec a,b,c;
    U mask,flags,inst,geom,prim;
    double centroid(int k)const{return a.x[k]+b.x[k]+c.x[k];}
};
struct Ray {
    Vec o,d;
    double lo,hi;
    U flags,mask;
    const Tri *best=nullptr;
    double u=0,v=0;
    bool needsShader=false;
};
struct Node {
    Vec lo{1e300,1e300,1e300},hi{-1e300,-1e300,-1e300};
    U mask=0,left=0,right=0,first=0,count=0;
    void grow(Vec p){
        for(int k=0;k<3;k++){
            lo.x[k]=std::min(lo.x[k],p.x[k]);hi.x[k]=std::max(hi.x[k],p.x[k]);
        }
    }
    bool test(const Ray& r)const{
        if(!(mask&r.mask))return false;
        double a=r.lo,b=r.hi;
        for(int k=0;k<3;k++){
            double d=r.d.x[k],o=r.o.x[k];
            if(!d){if(lo.x[k]>o||hi.x[k]<o)return false;continue;}
            double x=(lo.x[k]-o)/d,y=(hi.x[k]-o)/d;
            a=std::max(a,std::min(x,y));b=std::min(b,std::max(x,y));
            if(a>b)return false;
        }
        return true;
    }
};
struct Scene {
    std::vector<Tri> tri;
    std::vector<Node> nodes;
    U procedural=0;
    U build(U first,U end){
        U index=U(nodes.size());
        nodes.emplace_back();
        Node n;
        for(U i=first;i<end;i++){
            auto &t=tri[i];n.mask|=t.mask;n.grow(t.a);n.grow(t.b);n.grow(t.c);
        }
        if(end-first<=6){n.first=first;n.count=end-first;}
        else{
            Vec extent=sub(n.hi,n.lo);
            int k=int(std::max_element(extent.x,extent.x+3)-extent.x);
            U mid=(first+end)/2;
            std::nth_element(tri.begin()+first,tri.begin()+mid,tri.begin()+end,
                [k](auto&a,auto&b){return a.centroid(k)<b.centroid(k);});
            n.left=build(first,mid);n.right=build(mid,end);
        }
        nodes[index]=n;return index;
    }
    void load(const Stream &s,const Stream::Tree &tree){
        const U *top=tree.p;
        for(U j=top[9]/4;j<tree.size;j+=32){
            const U *inst=top+j;
            U mask=inst[2]>>24;
            if(!mask)continue;
            auto [p,size,upper]=s.trees[inst[0]];
            const U *m=inst+18;
            bool flip=dot(vec(m),cross(vec(m+4),vec(m+8)))<0;
            U flags=inst[3]^(flip?0x10000000u:0);
            for(U l=p[9]/8;l<p[9]/4;l+=16)for(U k=0;k<2;k++){
                U ref=p[l+12+k];
                if(ref==UINT32_MAX)continue;
                if((ref&3)!=0){procedural|=mask;continue;}
                const U *q=p+(ref>>2);
                tri.push_back({transform(m,vec(q)),transform(m,vec(q+3)),transform(m,vec(q+6)),
                    mask,flags,inst[17],q[11],q[10]});
            }
        }
        if(!tri.empty())build(0,U(tri.size()));
    }
    void visit(U idx,Ray &r)const{
        auto &n=nodes[idx];
        if(!n.test(r))return;
        if(!n.count){visit(n.left,r);visit(n.right,r);return;}
        for(U j=n.first;j<n.first+n.count;j++){
            auto &t=tri[j];
            if(!(t.mask&r.mask))continue;
            Vec e=sub(t.b,t.a),f=sub(t.c,t.a),p=cross(r.d,f);
            double det=dot(e,p);
            if(det==0)continue;
            bool front=(det>0)!=bool(t.flags&0x10000000u);
            if(!(t.flags&0x20000000u)&&(r.flags&(front?32:16)))continue;
            Vec a=sub(r.o,t.a),q=cross(a,e);
            double u=dot(a,p)/det,v=dot(r.d,q)/det;
            if(u<0||v<0||u+v>1)continue;
            double hit=dot(f,q)/det;
            if(!(hit>=r.lo&&hit<=r.hi))continue;
            bool opaque=(t.geom>>31)||(t.flags>>31);
            if(!(t.flags&0x40000000u))opaque=false;
            if(r.flags&1)opaque=true;
            if(r.flags&2)opaque=false;
            if(r.flags&(opaque?64:128))continue;
            if(!opaque){r.needsShader=true;continue;}
            r.best=&t;r.hi=hit;r.u=u;r.v=v;
        }
    }
    void trace(const U *p,U *out)const{
        Ray r{vec(p),vec(p+4),fp(p[3]),fp(p[7]),p[8],p[9]};
        if((!(r.flags&512)&&(procedural&r.mask))||p[19]||(r.flags&~767u)){out[7]=1;return;}
        if(!nodes.empty())visit(0,r);
        out[7]=r.needsShader;
        if(!r.best)return;
        auto &t=*r.best;
        out[0]=1;out[1]=t.inst;out[2]=t.geom&0x7fffffff;out[3]=t.prim;
        float detail[3]={float(r.hi),float(r.u),float(r.v)};
        std::memcpy(out+4,detail,12);
    }
};
int main(int argc,char **argv)try{
    bool check=argc==4&&std::string(argv[3])=="--check";
    require(argc==2||argc==3||check,"query-oracle file.cqr [replay.bin [--check]]");
    Stream s(argv[1]);Data results(8*s.n);
    std::vector<Scene> scene(s.trees.size());
    for(U i=0;i<s.trees.size();i++)if(s.trees[i].top){
        scene[i].load(s,s.trees[i]);
        std::cout<<"tree="<<i<<" triangles="<<scene[i].tri.size()<<" procedural_mask="<<scene[i].procedural<<"\n";
    }
    std::vector<std::thread> workers;
    for(U j=0;j<6;j++)workers.emplace_back([&,j]{
        for(U i=s.n*j/6;i<s.n*(j+1)/6;i++){
            auto p=s.ray(i);
            scene[p[10]].trace(p,results.data()+8*i);
        }
    });
    for(auto &w:workers)w.join();
    Data alt;
    if(argc>=3){alt=read(argv[2]);require(alt.size()==results.size(),"Replay size");}
    std::cout<<std::setprecision(10);
    compare(s,results.data(),alt.empty()?nullptr:alt.data());
    U printed=0;
    for(U i=0;i<s.n&&printed<10;i++){
        auto p=s.ray(i),a=alt.empty()?p+12:alt.data()+i*8;
        auto b=results.data()+8*i;
        if(!a[7]&&!b[7]&&*a!=*b){
            std::cout<<"ray="<<i<<" interval";
            for(int k=0;k<8;k++)std::cout<<" "<<fp(p[k]);
            std::cout<<" mask="<<p[9]<<" uv="<<fp(a[5])<<","<<fp(a[6])<<" double_uv="<<fp(b[5])<<","<<fp(b[6])<<"\n";
            ++printed;
        }
    }
    if(check){
        U compared=0,skipped=0,shadows=0,wrong=0;
        for(U i=0;i<s.n;i++){
            auto r=s.ray(i);
            auto h=alt.data()+8*i,b=results.data()+8*i;
            require(h[0]<=1&&h[7]<=1&&r[19]==h[7],"Invalid or changed candidate handling");
            if(h[7]||b[7]){++skipped;continue;}
            bool shadow=(r[8]&4)!=0;
            shadows+=shadow;++compared;
            // A terminating query may return any blocker. Nearest-hit
            // queries must return the same instance, geometry and primitive.
            if(*h!=*b||(!shadow&&*b&&std::memcmp(h,b,16)))++wrong;
            if(*h)require(std::isfinite(fp(h[4]))&&fp(h[4])>=fp(r[3])&&fp(h[4])<=fp(r[7])&&
                          std::isfinite(fp(h[5]))&&std::isfinite(fp(h[6])),"Invalid hit");
        }
        std::cout<<"checked="<<compared<<" shadows="<<shadows<<" excluded="<<skipped<<" wrong="<<wrong<<"\n";
        require(compared&&wrong==0,"Ray disagreement");
    }
    return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
