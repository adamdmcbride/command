// SPDX-License-Identifier: MIT
// Exact fixture BO identities in the isolated no-device shim only.
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
using Lines=std::vector<std::string>;
static Lines read(const char *path) {
    std::ifstream f(path);
    Lines out;
    for(std::string line; std::getline(f,line);) out.push_back(line);
    return (f.eof()&&!f.bad())?out:Lines{};
}
static bool valid(const Lines& lines) {
    if (lines.size()<325 || lines.front()!="DEVICE name=V3D 7.1.10.2 vendor=14e4 api=1.4.370 driver=109457507" ||
        lines.back()!="SHIM_RECORD_ONLY" || (lines.size()-165)%160)return false;
    for(unsigned i=0;i<3;++i)
        if(lines[i+1]!="RES_ALLOC "+std::to_string(i+8)+" address=0")return false;
    size_t at=4;
    for(int run=0;run<10;++run){
        for(size_t k=0;k<(lines.size()-165)/10;k++)if(lines.at(at++)!="TABLE 1")return false;
        for(int i=0;i<16;++i){
            std::istringstream fields(lines.at(at++));
            std::string tag,extra;
            std::array<int,6> ids{};
            if(!(fields>>tag) || tag!="RES_CSD")return false;
            for(auto& id:ids) if(!(fields>>id))return false;
            if(fields>>extra)return false;
            std::sort(ids.begin(),ids.end());
            if(ids!=std::array<int,6>{8,9,10,11,12,13+i})return false;
        }
    }
    return at+1==lines.size();
}
int main(int n,char** v){
    if(n!=3)return 2;
    auto a=read(v[1]),b=read(v[2]);
    if(a.size()!=b.size()||!valid(a)||!valid(b))return 3;
    unsigned order=0,refused=0;
    for(size_t i=4;i+1<a.size();++i){
        if(a[i]=="TABLE 1")continue;
        order+=(a[i]!=b[i]);
        const auto saved=a[i];
        for(auto bad:{"RES_CSD 9 10 11 12 13 999","RES_CSD 8 10 11 12 13 999",
                      "RES_CSD 8 9 11 12 13 999","RES_CSD 8 9 10 12 13 999",
                      "RES_CSD 8 9 10 11 12 999","RES_CSD 8 9 10 11 12 12",
                      "TABLE 1","RES_CSD 8 9 10 11 12 13 14"}){
            a[i]=bad;
            if(valid(a))return 4;
            ++refused;
        }
        a[i]=saved;
    }
    std::printf("SET_PASS runs=2 jobs_each=160 exact_ids_per_job=6 order_changes=%u mutations_refused=%u\n",order,refused);
}
