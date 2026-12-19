// SPDX-License-Identifier: MIT
// Offline broad-phase experiment. Full ray intervals, no closest-hit pruning.
// Compare the multiset of candidate leaves, not the number of rendered hits.
#include "compact_reference.h"
#include <limits>
#include <random>
using namespace cq;
using namespace std;
using namespace cq::compact_reference;
struct Ray {
    float o[3],d[3]; double near,far; U mask;
    bool test(const Box &b)const{
        if(!(mask & b.mask)) return false;
        double l=near,h=far;
        for(int a=0;a<3;a++){
            if(!d[a]){if(o[a]<b.lo[a]||o[a]>b.hi[a])return false;continue;}
            double a0=(double(b.lo[a])-o[a])/d[a],a1=(double(b.hi[a])-o[a])/d[a];
            l=max(l,min(a0,a1));h=min(h,max(a0,a1));if(l>h)return false;
        }
        return true;
    }
    Ray local(const U *instance)const{
        Ray r=*this;
        if(instance[3]&0x01000000u)return r;
        for(int i=0;i<3;i++){
            const U *m=instance+4+i*4;
            auto dot=[&](const float *v,float t){
                return fma(fp(m[0]),v[0],t)+fma(fp(m[1]),v[1],fp(m[2])*v[2]);
            };
            r.o[i]=dot(o,fp(m[3]));r.d[i]=dot(d,0);
        }
        return r;
    }
};
struct Tree {
    const U *p;
    bool top;
    vector<Pair> nodes;
    U lineBase=0;
    U prefix=16;
    Box child(U word,U i)const{
        Box b{};
        for(int a=0;a<3;a++){
            b.lo[a]=fp(p[word+6*i+a]);b.hi[a]=fp(p[word+6*i+a+3]);
        }
        b.link=p[word+12+i];b.mask=p[word+14+i];
        return b;
    }

    explicit Tree(Stream::Tree t):p(t.p),top(t.top){
        for(U word=16;word<p[9]/16;word+=16){
            Pair node;
            // Retain only complete compact levels. A shortcut, unrepresentable
            // bound or non-standard mask falls back to the original nodes.
            if(!node.pack(word,child(word,0),child(word,1))){
                while(prefix&(prefix-1))prefix&=prefix-1;
                nodes.resize(prefix/16-1);
                break;
            }
            nodes.push_back(node);
            prefix+=16;
        }
    }
};
// Sensitivity check only. Simulate one serial stream and a node-only cache.
// Keep bases identical between layouts. One unused half-line before the root
// keeps compact siblings together and the full-precision suffix aligned.
template<U SetCount> struct Cache {
    array<array<U,8>,SetCount> sets{};
    uint64_t fills=0;
    void touch(U tag) {
        auto &s=sets[tag%SetCount];
        U i=0;
        while(i<s.size() && s[i]!=tag)++i;
        if(i==s.size()){++fills;--i;}
        while(i){s[i]=s[i-1];--i;}
        s[0]=tag;
    }
};
struct Stats {
    uint64_t bytes=0,boxes=0,leaves=0;
    Cache<64> small;
    Cache<512> large;
    void record(const Tree& t,U index,bool compact){
        U slot=index/16,limit=t.prefix/16;
        bool packed=compact&&slot<limit;
        bytes+=packed?32:64;
        U line=packed?slot/2:compact?slot-limit/2:slot;
        small.touch(t.lineBase+line);
        large.touch(t.lineBase+line);
    }
};
using Hits=vector<uint64_t>;
struct Forest {
    vector<Tree> trees;
    template<bool compact>void visit(const Tree& t,U index,Ray r,U instance,Stats& count,Hits& h)const{
        bool packed=compact&&index<t.prefix;
        count.record(t,index,compact);
        for(U i=0;i<2;i++){
            auto b=packed?t.nodes[index/16-1].decode(index,i):t.child(index,i);
            if(!b.mask||b.link==UINT32_MAX)continue;
            ++count.boxes;
            if(!r.test(b))continue;
            U offset=b.link>>2;
            if((b.link&3)==1)visit<compact>(t,offset,r,instance,count,h);
            else if(t.top){
                const U *p=t.p+offset;
                visit<compact>(trees.at(*p),16,r.local(p),p[17],count,h);
            }else{
                ++count.leaves;
                h.push_back((uint64_t(instance)<<32)|b.link);
            }
        }
    }
};

static void selfTest(){
    Cache<1> test;
    for(U i=1;i<=8;++i)test.touch(i);
    test.touch(1);test.touch(9);test.touch(1);test.touch(2);
    require(test.fills==10,"bad LRU");
    mt19937 gen(7401);
    for(int k=0;k<32768;k++){
        Box b[2]{};
        for(U i=0;i<2;i++){
            b[i].link=((32+i*16)<<2)|1;
            b[i].mask=k&int(1<<i)?0:U(1+gen()%255);
            for(int a=0;a<3;a++){
                float x=ldexp(float(int(gen()%2049)-1024),int(gen()%192)-96);
                float y=k%3==0?x:ldexp(float(int(gen()%2049)-1024),int(gen()%192)-96);
                b[i].lo[a]=min(x,y); b[i].hi[a]=max(x,y);
            }
        }
        Pair node;
        require(node.pack(16,b[0],b[1]),"valid box rejected");
        for(U i=0;i<2;i++){
            auto v=node.decode(16,i);
            require(v.link==b[i].link && v.mask==b[i].mask,"bad child or mask");
            if(v.mask)for(int a=0;a<3;a++)
                require(v.lo[a]<=b[i].lo[a] && v.hi[a]>=b[i].hi[a],"lost containment");
        }
    }
    Box b{}; b.mask=1;b.link=129;
    Pair node;
    require(node.pack(16,b,{}),"zero extent");
    require(!node.pack(16,{},b),"misdirected link");
    b.lo[0]=numeric_limits<float>::quiet_NaN();
    require(!node.pack(16,b,{}),"accepted NaN");
    b.lo[0]=-numeric_limits<float>::max();b.hi[0]=numeric_limits<float>::max();
    require(!node.pack(16,b,{}),"overflow");
    // Old stream padding is arbitrary. Never follow it. Check the GPU
    // sidecar ABI independently of the Pair member layout.
    Data src(512*16+3,0u);
    src[9]=512*64;
    src[10]=src[11]=UINT32_MAX;
    for(U i=1;i<128;++i){
        for(U k=0;k<2;++k){
            src[i*16+12+k]=64*(2*i+k)+1;
            src[i*16+14+k]=255;
        }
    }
    src[32+12]=512*64; // singleton shortcut, never synthesize its link
    Stream::Tree t{src.data(),U(src.size()),false};
    Data dst(src.size()+3+words(t)+1,0xabcdef01u);
    require(append(t,dst.data())==126 && dst[10]==2049 && dst[11]==128,"replay prefix");
    U base=dst[10]*4;
    require(dst[base+8+3]==0x03010101u && !dst[base+16+3],"sidecar scale, mask or shortcut");
    require(dst.back()==0xabcdef01u,"sidecar overrun");
    t.top=true;
    require(!words(t)&&!append(t,dst.data())&&!dst[10]&&!dst[11],"TLAS fallback");
    t.top=false;src[9]=256*64;
    require(!words(t)&&!append(t,dst.data())&&!dst[10]&&!dst[11],"small BLAS fallback");
    cout<<"32768 pairs and compact replay layout checked\n";
}
int main(int argc,char**argv)try{
    if(argc==2&&string(argv[1])=="--self-test"){selfTest();return 0;}
    require(argc==3,"check-compact-nodes capture.cqr sampleCount");
    Stream s(argv[1]);Forest f;Stats a,b;Hits ha,hb;
    uint64_t binary=0,packed=0;
    U lineBase=1;
    for(auto t:s.trees){
        f.trees.emplace_back(t);
        f.trees.back().lineBase=lineBase;
        lineBase+=t.p[9]/64+1;
        binary+=t.p[9]/64-1;
        packed+=f.trees.back().nodes.size();
    }
    size_t used=0;
    auto limit=stoul(argv[2],&used);
    require(used==strlen(argv[2])&&argv[2][0]!='-',"bad sample count");
    require(limit<=UINT32_MAX,"sample count too large");
    U samples=min(s.n,U(limit));
    require(samples>0,"no samples");
    for(U i=0;i<samples;i++){
        auto p=s.ray(uint64_t(i)*s.n/samples);
        Ray r{{fp(p[0]),fp(p[1]),fp(p[2])},{fp(p[4]),fp(p[5]),fp(p[6])},fp(p[3]),fp(p[7]),p[9]};
        const Tree& t=f.trees.at(p[10]);ha.clear();hb.clear();
        f.visit<false>(t,16,r,0,a,ha);f.visit<true>(t,16,r,0,b,hb);
        sort(ha.begin(),ha.end());sort(hb.begin(),hb.end());
        require(ha==hb,"changed leaf candidates");
    }
    cout<<"sampled\tcapture_rays\tbinary_heap_bytes\tcompact_heap_bytes\tbinary_visited_bytes\tcompact_visited_bytes\tbinary_tests\tcompact_tests\tbinary_leaves\tcompact_leaves\tbinary_fills_32k\tcompact_fills_32k\tbinary_fills_256k\tcompact_fills_256k\n";
    cout<<samples<<'\t'<<s.n<<'\t'<<binary*64<<'\t'<<binary*64-packed*32<<'\t'<<a.bytes<<'\t'<<b.bytes<<'\t'<<a.boxes<<'\t'<<b.boxes<<'\t'<<a.leaves<<'\t'<<b.leaves<<'\t'<<a.small.fills<<'\t'<<b.small.fills<<'\t'<<a.large.fills<<'\t'<<b.large.fills<<'\n';
}catch(const exception &e){cerr<<e.what()<<'\n';return 1;}
