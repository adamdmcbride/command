// SPDX-License-Identifier: MIT
// Strict replay for t2 d668a21d with this no-device shim and no other clients.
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
    if (lines.size()!=165 || lines.front()!="DEVICE name=V3D 7.1.10.2 vendor=14e4 api=1.4.370 driver=109457507" ||
        lines.back()!="SHIM_RECORD_ONLY") return false;
    for(unsigned i=0;i<3;++i)
        if(lines[i+1]!="RES_ALLOC "+std::to_string(i+8)+" address=0")return false;
    constexpr int ubo[]={8,9,8,9,9,8,8,9,8,9};
    for(int i=0;i<160;++i){
        std::istringstream fields(lines.at(4+i));
        std::string tag, extra;
        std::array<int,4> ids{};
        if(!(fields>>tag) || tag!="RES_CSD")return false;
        for(auto& id:ids) if(!(fields>>id))return false;
        if(fields>>extra)return false;
        std::sort(ids.begin(),ids.end());
        if(ids!=std::array<int,4>{ubo[i/16],10,12,13+i%16})return false;
    }
    return true;
}
int main(int n,char** v){
    if(n!=3)return 2;
    auto a=read(v[1]),b=read(v[2]);
    if(!valid(a)||!valid(b))return 3;
    unsigned order=0,refused=0;
    for(int i=4;i<164;++i){
        order+=(a[i]!=b[i]);
        const auto saved=a[i];
        for(auto bad:{"RES_CSD 8 9 10 12 13","RES_CSD 8 12 13","RES_CSD 10 10 12 13",
                      "RES_CSD 8 10 12 999","TABLE 1","RES_CSD 10 12 13 14"}){
            a[i]=bad;
            if(valid(a))return 4;
            ++refused;
        }
        a[i]=saved;
    }
    std::printf("SET_PASS runs=2 jobs_each=160 exact_ids_per_job=4 order_changes=%u mutations_refused=%u\n",order,refused);
}
