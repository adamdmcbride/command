// SPDX-License-Identifier: MIT
// Isolated execution and accounting for the pinned Vulkan CTS case list.
// No CTS source or case result is altered.
#include "test_adapter.h"
#include <map>
#include <set>

static std::vector<string> lines(const string &text) {
    std::istringstream in(text);
    std::vector<string> result;
    for(string row;std::getline(in,row);)if(!row.empty())result.push_back(row);
    return result;
}

static bool report(const fs::path &dir,const std::vector<string> &list) {
    std::set<string> requested(list.begin(),list.end());
    std::map<string,string> results;
    string active,status;
    for(const auto &line:lines(read(dir/"results.qpa"))){
        const string start="#beginTestCaseResult ",key="<Result StatusCode=\"";
        if(line.rfind(start,0)==0){
            require(active.empty(),"Truncated result block");
            active=line.substr(start.size());
            require(requested.count(active)&&!results.count(active),"Unexpected or duplicate case "+active);
            status.clear();
        }else if(!active.empty()){
            auto p=line.find(key);
            if(p!=string::npos){
                p+=key.size();
                require(status.empty()&&line.find('"',p)!=string::npos,"Invalid result");
                status=line.substr(p,line.find('"',p)-p);
            }
            if(line=="#endTestCaseResult"){
                require(!status.empty(),"Missing result");
                results.emplace(active,status);
                active.clear();
            }
        }
    }
    std::map<string,unsigned> totals;
    string summary;
    for(const auto &test:list){
        auto &r=results[test];
        if(r.empty())r="Missing";
        summary+=r+"\t"+test+"\n";
        ++totals[r];
    }
    write(dir/"cases.tsv",summary);
    for(const auto &[s,n]:totals)std::cout<<s<<" "<<n<<"\n";
    return totals["Pass"]==list.size();
}

int main(int argc,char **argv) try {
    require(argc>=2&&argc<=4,"Use command-cases.exe compute|native [--47|--120|--167|--235] [one-based index]");
    string mode=argv[1];
    require(mode=="compute"||mode=="native","Unknown provider");
    const auto here=fs::current_path(),base=here.parent_path();
    const auto cts=base/"cts1472",cwd=cts/"out/external/vulkancts/modules/vulkan";
    struct Selection { const char *file,*hash; unsigned count; };
    static const std::map<string,Selection> sets{
        {"--68", {"selected.txt","62D36F9F6F2CAD59EC76FF9BD4278E18C737D49DF3DCF922170FA77687534F16",68}},
        {"--47", {"next-47.txt","331D54FF88CE9B1137A1037DD7B263CCEE57325C50FC44C42B13719F4143C80A",47}},
        {"--120",{"formats-and-position-120.txt","3CA31C3571E367B8D7599E5500E0B6E4DD7D5D632B2E329490E2538FD962FF8D",120}},
        {"--167",{"ordered.txt","8E070EF93B7D2CA9A467652017E6DCD04B59283AC638281C9F5FAE52A3984254",167}},
        {"--235",{"all235.txt","8F8A370870BC2E80F5C63198C629520E73821022AF64F5D295E9A35C31196C7E",235}}
    };
    int arg=2;
    const auto &set=sets.at(argc>arg&&string(argv[arg]).rfind("--",0)==0?argv[arg++]:"--68");
    const auto input=(set.count==68?cts:here)/set.file;
    checkHash(input,set.hash);
    checkHash(cts/"src/external/vulkancts/mustpass/main/vk-default/ray-query.txt",
              "15D0C88925AECAE9EDAD339D9FF9707E6E48B3DB4A022A4857068835E175E99A");
    auto list=lines(read(input));
    require(list.size()==set.count&&std::set<string>(list.begin(),list.end()).size()==set.count,"Invalid list");
    require(argc<=arg+1,"Too many indices");
    if(argc>arg)list={list.at(std::stoul(argv[arg])-1)};
    Turns turns;
    for(auto id:{"pc.turn","pc.gpu0","pc.gpu1","pc.gpu2"})turns.take(base.parent_path(),id);
    auto dir=here/"cts"/(mode+"-"+std::to_string(GetTickCount64()));
    require(fs::create_directories(dir),"Existing result");
    std::cout<<dir<<std::endl;
    if(list.size()==1)write(dir/"selected.txt",list.front()+"\n");
    else fs::copy_file(input,dir/"selected.txt");
    env(L"VK_LOADER_DRIVERS_SELECT",targetAdapter().filter);
    for(auto key:{L"COMMAND_FOLD_GROUPS",L"COMMAND_AUXILIARY",L"COMMAND_ONLY_FOLD",L"COMMAND_QUERY_PROOF",
                  L"COMMAND_QUERY_UNSORTED",L"COMMAND_QUERY_PROFILE",L"COMMAND_CAPTURE_PAIR",L"COMMAND_CAPTURE_SIDE",
                  L"VK_INSTANCE_LAYERS",L"VK_LAYER_PATH",L"COMMAND_QUERY_ENABLE",L"COMMAND_QUERY_LOG"})
        SetEnvironmentVariableW(key,nullptr);
    if(mode=="compute"){
        env(L"VK_LAYER_PATH",here.c_str());
        env(L"VK_INSTANCE_LAYERS",L"VK_LAYER_COMMAND_compute");
        env(L"COMMAND_QUERY_LOG",(dir/"compute.log").c_str());
        env(L"COMMAND_QUERY_ENABLE",L"1");
    }
    wstring args=L"--deqp-vk-device-id=1 --deqp-log-images=disable --deqp-log-shader-sources=disable"
                 L" --deqp-caselist-file=\""+(dir/"selected.txt").wstring()+L"\" --deqp-log-filename=\""+
                 (dir/"results.qpa").wstring()+L"\"";
    bool success=true;
    try {game(cwd/"deqp-vk.exe",cwd,args,dir,true,420000);}
    catch(const std::exception &e){std::cerr<<e.what()<<"\n";success=false;}
    const bool passed=report(dir,list);
    if(mode=="compute"){
        const string log=read(dir/"compute.log");
        require(has(log,targetAdapter().receipt())&&
                has(log,"create_device=0 adapter=compute proof=0")&&has(log,"first_query_grid=")&&
                has(log,"summary modules=")&&has(log," vendor=0 ")&&has(log," errors=0")&&
                !has(log,"_error=")&&!has(log,"first_vendor_grid="),"Missing physical query evidence or driver errors");
    }
    return success&&(passed||mode=="native")?0:1;
} catch(const std::exception &e) {
    std::cerr<<e.what()<<"\n";
    return 2;
}
