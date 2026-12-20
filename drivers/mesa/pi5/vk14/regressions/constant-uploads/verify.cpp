// SPDX-License-Identifier: MIT
#include <array>
#include <fstream>
#include <iostream>
#include <string>
#include <sstream>
#include <stdexcept>

using std::string;
static string read(const string& file) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error(file);
    std::ostringstream text;
    for(string row; std::getline(in,row);)
        if (row.rfind("PC_",0)==0) text << row << '\n';
    return text.str();
}
static void exact(const string& path, const string& expected) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Missing "+path);
    std::ostringstream contents;
    contents << in.rdbuf();
    if (in.bad() || contents.str()!=expected) throw std::runtime_error("Invalid "+path);
}
static void result(const string& stem, const string& mode, int count, bool stopped=false) {
    exact(stem+".rc", stopped ? "86\n" : "0\n");
    exact(stem+".out", stopped ? "" : "RECORDED mode="+mode+" count="+std::to_string(count)+
                                      " resets=2 submissions=0\n");
}
static void check(const string& path, const string& mode, bool fixed, int count,
                  bool direct=false, bool stop=false) {
    std::ostringstream expected;
    int copies=0,uses=0,missing=0;
    for(int round=0;round<(stop?1:2);++round) {
        std::array<unsigned,32> data{};
        int pos=0;
        for(int i=0;i<count && !direct;++i) {
            if (mode=="split") {
                if (!i) data[0]=31;
                else data[i%32]=1000+i;
            } else if (mode=="change") data.fill(1000+i);
            if (stop && i==32) {
                expected<<"PC_STOP 4096 128 4096\n";
                break;
            }
            if (!i || !fixed || mode=="change" || mode=="split") {
                pos=(i%32)*128;
                expected<<"PC_UPLOAD "<<pos<<" 128 4096\n";
                ++copies;
            }
            bool resident=fixed || i==0;
            missing+=!resident;
            expected<<"PC_USE "<<pos<<' '<<resident;
            for(auto v:data) expected<<' '<<v;
            expected<<'\n';
            ++uses;
        }
    }
    result(path.substr(0,path.size()-4),mode,count,stop);
    const string actual=read(path);
    if (expected.str()!=actual) {
        string want=expected.str();
        size_t i=0;
        while (i<actual.size() && i<want.size() && want[i]==actual[i]) ++i;
        std::cerr<<"Mismatch "<<path<<" byte="<<i<<" expected="<<want.substr(i,56)
                 <<" got="<<actual.substr(i,56)<<'\n';
        throw std::runtime_error(path);
    }
    std::cout<<path<<" copies="<<copies<<" reads="<<uses<<" missing="<<missing<<" stopped="<<stop<<'\n';
}
static void growing(const string& stem, bool fixed) {
    // The original driver advanced by the new size. Its guarded arm only
    // records five dispatches. The corrected arm must span multiple BOs.
    const unsigned count=fixed ? 97 : 5;
    result(stem,"grow",count);
    std::ostringstream expected;
    for (int round=0; round<2; ++round) {
        unsigned pos=0;
        for (unsigned i=0; i<count; ++i) {
            constexpr unsigned lengths[] = {8,9,17,25};
            const unsigned words=i<4 ? lengths[i] : 32;
            const unsigned bytes=words*4;
            if (!fixed && i) pos+=bytes;
            if (pos+bytes>4096) pos=0;
            expected<<"PC_UPLOAD "<<pos<<' '<<bytes<<" 4096\n";
            expected<<"PC_USE "<<pos<<' '<<(fixed || i==0);
            for (unsigned j=0; j<words; ++j) expected<<' '<<1000+i;
            expected<<'\n';
            if (fixed) pos+=bytes;
        }
    }
    if (read(stem+".err")!=expected.str()) throw std::runtime_error(stem+".err");
    std::cout<<stem<<" growing="<<count*2<<"\n";
}
int main(int argc,char**argv) try {
    if (argc!=2) return 2;
    const string dir=argv[1];
    for (const string arm:{"prior","fixed","reverted"}) {
        bool fixed=arm=="fixed";
        for (const string rep:{"1","2"}) {
            string stem=dir+"/"+arm+"."+rep+".";
            for (const string mode:{"repeat","equal","change","split"})
                check(stem+mode+".err",mode,fixed,32);
            growing(stem+"grow",fixed);
            check(stem+"direct.err","repeat",fixed,32,true);
            check(stem+"boundary.err","change",fixed,97,false,!fixed);
        }
    }
    result(dir+"/plain","change",97);
    for (const string name:{"PC_ALLOC_FAIL","PC_MAP_FAIL","PC_RETIRE_FAIL"})
        result(dir+"/"+name,"failure",33);
    std::cout<<"PUSH_REPLAY_PASS\n";
} catch (const std::exception& e) {
    std::cerr<<"FAIL "<<e.what()<<'\n';
    return 1;
}
