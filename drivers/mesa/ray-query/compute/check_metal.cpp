// SPDX-License-Identifier: MIT
// Audit a balanced A B B A B A A B run. Check raw GPU samples instead
// of trusting throughput summaries or pooling all dispatches together.
#include "query_stream.h"
#include <iomanip>
#include <numeric>
#include <sstream>
using namespace cq;
using std::string;
double median(std::vector<double> samples){
    std::sort(samples.begin(),samples.end());
    auto n=samples.size();require(n!=0,"Empty sample");
    return (samples[n/2]+samples[(n-1)/2])/2;
}
string hash(const string &file,const string &name){
    std::ifstream f(file);string h,path;
    while(f>>h>>path)if(path==name){
        require(h.size()==64&&h.find_first_not_of("0123456789abcdef")==string::npos,"Bad digest");
        return h;
    }
    throw std::runtime_error("Missing output digest for "+name);
}
double timing(const string &path,bool wide,string &header){
    std::ifstream file(path);string line;
    require(bool(getline(file,line)),"Missing receipt");
    if(wide){
        require(line.rfind("gpu_build_ms=",0)==0&&line.find("instances=441")!=string::npos,"Missing build");
        require(bool(getline(file,line)),"Missing device");
    }
    require(line.rfind("Apple M5 Max ",0)==0,"Wrong GPU");
    require(wide?line=="Apple M5 Max size=960x540 threads=32 slots=441":
            line.find("rays=")!=string::npos&&line.find("group=64")!=string::npos,"Wrong workload");
    if(header.empty())header=line;
    require(line==header,"Mismatched jobs");
    int next=wide?-1:-3;
    std::vector<double> times;
    double summary=0;
    while(getline(file,line)){
        if(line.rfind(wide?"batch=":"dispatch=",0)==0){
            auto mid=line.find(" ms=");require(mid!=string::npos,"Missing timestamp");
            int i=std::stoi(line.substr(line.find('=')+1));
            double t=std::stod(line.substr(mid+4));
            require(i==next++&&t>0&&std::isfinite(t),"Invalid sample");
            if(i>=0)times.push_back(t);
        }
        if(line.rfind(wide?"total_ms=":"median_ms=",0)==0)summary=std::stod(line.substr(line.find('=')+1));
    }
    require(next==(wide?4:31),"Incomplete timings");
    double t=wide?std::accumulate(times.begin(),times.end(),0.):median(times);
    require(std::abs(summary-t)<0.00001,"Summary does not match raw samples");
    return t;
}
int main(int argc,char **argv)try{
    require(argc==7,"check-metal m5-directory series baseline candidate capture1 capture2");
    string root=argv[1],dir=argv[2];
    std::cout<<std::fixed<<std::setprecision(6)<<"job\tbaseline_ms\tcandidate_ms\ttime_saved_pct\tthroughput_gain_pct\tpairs_faster\n";
    for(string job:{string(argv[5]),string(argv[6]),string("wide")}){
        bool wide=job=="wide";
        std::vector<double> runs[2];string header;
        for(int i=0;i<8;i++){
            int b="01101001"[i]-'0';
            string v=argv[b+3],prefix=std::to_string(i+1)+"-"+v+"-"+job;
            string path=root+"/"+dir+"/"+prefix;
            string out=prefix+(wide?".rgba":".bin");
            string expected=hash(root+"/"+v+"/results.sha256",job+(wide?".rgba":".test.bin"));
            require(hash(path+".sha256","../"+dir+"/"+out)==expected,"Output digest changed within series");
            runs[b].push_back(timing(path+".log",wide,header));
        }
        double a=median(runs[0]),b=median(runs[1]);
        int faster=0;for(size_t i=0;i<4;i++)faster+=runs[1][i]<runs[0][i];
        std::cout<<job<<"\t"<<a<<"\t"<<b<<"\t"<<100*(1-b/a)<<"\t"<<100*(a/b-1)<<"\t"<<faster<<"\n";
    }
    return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
