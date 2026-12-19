// SPDX-License-Identifier: MIT
// Test harness only. The layer itself has no dependency on game names or assets.
#include "test_adapter.h"
#include <algorithm>
#include <regex>
namespace {
fs::path root,games;
bool inlinePair=false,fold=false,scaled=false,aux=false,fixedStep=false,sequence=false,live=false,longPlay=false,alignFrames=false;
void selectLayer(bool active,bool proof,const fs::path &run) {
    env(L"VK_LOADER_DRIVERS_SELECT",targetAdapter().filter);
    env(L"COMMAND_FOLD_GROUPS",fold?L"1":L"0");
    env(L"COMMAND_AUXILIARY",aux&&!active?L"1":L"0");
    env(L"COMMAND_ONLY_FOLD",fold&&!active?L"1":L"0");
    if(active||fold) {
        env(L"VK_LAYER_PATH",root.c_str());
        env(L"VK_INSTANCE_LAYERS",L"VK_LAYER_COMMAND_compute");
        env(L"COMMAND_QUERY_LOG",(run/"compute.log").c_str());
        env(L"COMMAND_QUERY_ENABLE",L"1");
        env(L"COMMAND_QUERY_PROOF",proof?L"1":L"0");
    }else{
        for(auto key:{L"VK_INSTANCE_LAYERS",L"VK_LAYER_PATH",L"COMMAND_QUERY_ENABLE",L"COMMAND_QUERY_PROOF",L"COMMAND_QUERY_LOG"})
            SetEnvironmentVariableW(key,nullptr);
    }
    SetEnvironmentVariableW(L"COMMAND_QUERY_UNSORTED",nullptr);
}
string timings(const string &text,const string &pattern) {
    std::smatch m;
    require(std::regex_search(text,m,std::regex(pattern)),"Missing completed timedemo");
    return m[0];
}
string audit(const fs::path &run) {
    string mode=read(run/"mode.txt");
    bool stock=has(mode,"native"),q2=has(mode,"q2")||has(mode,"od-"),proof=has(mode,"proof")||has(mode,"off");
    require(read(run/"exit.txt")=="0\n","Game did not exit successfully");
    const bool inlineControl=stock&&has(mode,"-inline");
    if(has(mode,"-inline"))
        require(mode.rfind("q2-",0)==0 && has(mode,"-image-fold")&&!has(mode,"-aux"),
                "Inline comparison is only valid for guarded image pairs");
    const bool split=has(mode,"-fold"),scale=has(mode,"-scaled");
    require(!stock||split||!fs::exists(run/"compute.log"),"Layer active in native control");
    const string log=stock&&!split?"":read(run/"compute.log");
    if(split){
        require(has(log,"fold_group bytes=")&&has(log,targetAdapter().receipt())
                &&!has(log,"_error=")&&!std::regex_search(log,std::regex("errors=[1-9]")),
                "Missing folded workgroups or device failure");
        if(stock&&has(mode,"-aux")){
            require(has(log,"adapter=auxiliary proof=0")&&has(log,"mirror_references=")
                    &&std::regex_search(log,std::regex("summary modules=[1-9][0-9]* builds=[1-9][0-9]* tlas=[1-9][0-9]* dispatches=[1-9][0-9]* vendor=[1-9][0-9]* submits=[1-9][0-9]* presents=[1-9][0-9]* errors=0")),
                    "Missing simultaneous native pipeline and inline queries");
        } else if(inlineControl){
            require(has(log,"create_device=0 adapter=pass proof=0")&&
                    std::regex_search(log,std::regex("summary modules=0 builds=0 tlas=0 dispatches=0 vendor=0 submits=[1-9][0-9]* presents=[1-9][0-9]* errors=0"))&&
                    !has(log,"first_vendor_grid=")&&!has(log,"lower_query")&&!has(log,"profile period_ns="),
                    "Expected native inline queries without translation or pipeline rays");
        } else if(stock)require(has(log,"adapter=pass proof=0")&&has(log,"summary modules=0 builds=0 tlas=0 dispatches=0 ")
                         &&std::regex_search(log,std::regex("vendor=[1-9]")),"Expected native pipeline and no query translation");
    }
    if(!stock) {
        require(has(log,targetAdapter().receipt()) &&
                has(log,proof?"adapter=compute proof=1":"adapter=compute proof=0") &&
                !has(log,"_error=")&&!has(log,"first_vendor_grid")&&
                !std::regex_search(log,std::regex("(vendor|errors)=[1-9]")),"Wrong device, mixed pipeline or layer failure");
    }
    const auto dir=q2?run/"baseq2/screenshots":run/"id1";
    unsigned count=0;
    if(fs::exists(dir))for(auto &f:fs::directory_iterator(dir))
        if(f.path().extension()==".png"&&f.file_size()>4096)++count;
    const auto text=read(q2?run/"baseq2/logs/console.log":run/"console.log");
    if(has(mode,"od-")){
        const auto cfg=read(run/"baseq2/q2config.cfg");
        const bool image=has(mode,"image"),extended=has(mode,"-sequence"),play=has(mode,"-live");
        require(has(cfg,"seta vid_rtx \"1\"")&&has(cfg,scale?"seta vid_geometry \"1280x720\"":"seta vid_geometry \"1024x576\"")&&
                has(cfg,scale?"seta viewsize \"50\"":"seta viewsize \"100\"")&&has(cfg,"seta drs_enable \"0\"")&&
                has(cfg,"seta pt_dlss \"0\"")&&has(cfg,"seta vid_vsync \"0\"")&&
                has(cfg,"seta pt_num_bounce_rays \"1\"")&&has(cfg,"seta pt_caustics \"1\"")&&
                has(cfg,stock?"seta ray_tracing_api \"pipeline\"":"seta ray_tracing_api \"query\""),
                "Unexpected path tracing settings");
        require(has(text,targetAdapter().picked())&&has(text,"loading q1/e1m3")&&
                !has(text,"DEVICE LOST")&&!has(text,"Device lost")&&
                has(text,stock?"Using VK_KHR_ray_tracing_pipeline":"Using VK_KHR_ray_query"),
                "Missing device or map, wrong API or lost device");
        const auto demo=run/"baseq2/demos/odescape.dm2";
        if(has(mode,"record")){
            require(count==1&&has(text,"Quake 1 demo: id1/id1/demo1.dem on q1/e1m3")&&
                    has(text,"Stopped demo (")&&fs::file_size(demo)>4096,"Session recording failed");
            return "Recorded original Quake demo1 in Overdrive. Check SHA-256 before playback.";
        }
        checkHash(demo,"859B698C2269F3BA7F5E758B5389700961B5A5B6560434C66A5255C8C441648B");
        require(count==(extended?5:image?2:scale?1:0),"Wrong number of captures");
        if(scale)require(has(text,"Resolution scale: 50%")&&(!stock||has(log,"first_vendor_grid=320x360x2")),
                         "Requested scale was not applied");
        if(!stock){
            require(has(log,"first_sorted_blas=")&&has(log,scale?"first_query_grid=40x45x2":"first_query_grid=64x72x2")&&
                (play||has(log,extended?" tlas=890 ":image?" tlas=270 ":" tlas=914 "))&&
                !has(log,"profile period_ns=")&&std::regex_search(log,std::regex(
                "summary modules=13 builds=[1-9][0-9]* tlas=[1-9][0-9]* dispatches=[1-9][0-9]* vendor=0 submits=[1-9][0-9]* presents=[1-9][0-9]* errors=0")),
                "Missing Overdrive compute work");
        }
        if(has(mode,"-fixed")){
            const std::regex step("fixedtime[^\\r\\n0-9]*25([^0-9]|$)",std::regex::icase);
            require(std::distance(std::sregex_iterator(text.begin(),text.end(),step),std::sregex_iterator())>=(extended?5:2),
                    "Missing fixed-step confirmation at every capture");
        }
        if(has(mode,"-align")){
            std::smatch joined,shown;
            require(std::regex_search(log,joined,std::regex("paired_presents=([1-9][0-9]*)"))&&
                    std::regex_search(log,shown,std::regex("summary .* presents=([1-9][0-9]*) errors=0"))&&
                    joined[1].str()==shown[1].str(),"Unpaired presentation");
            for(string name:{"fixedtime","timedemo"}){
                string value=(name=="timedemo"&&!play)?"1":"0";
                const std::regex setting(name+"[^\\r\\n0-9]*"+value+"([^0-9]|$)",std::regex::icase);
                require(std::distance(std::sregex_iterator(text.begin(),text.end(),setting),std::sregex_iterator())>=5,
                        "Missing playback mode readback: "+name);
            }
            if(play){
                const bool longRun=has(mode,"-long");
                require(has(log,longRun?" tlas=500 ":" tlas=190 ")&&
                        has(log,longRun?" presents=258 errors=0":" presents=103 errors=0")&&
                        !has(text,"Demo finished")&&!has(text,"Couldn't read demo")&&
                        !has(text," frames, ")&&has(cfg,"seta cl_async \"0\""),"Live demo did not stay active");
                return "Five real-time Quake samples (untimed)";
            }
        }
        if(extended){
            require(has(text,"445 frames,")&&has(log," tlas=890 "),"Expected 445 frames");
            return "Five Quake samples (untimed)";
        }
        if(image)return "Two Quake samples (untimed)";
        auto timing=timings(text,"457 frames, [0-9.]+ seconds: [0-9.]+ fps");
        return scale?"457 frames with screenshot (untimed)":timing;
    }
    if(q2) {
        bool captures=has(mode,"image"),two=has(mode,"two");
        auto cfg=read(run/"baseq2/q2config.cfg");
        require(has(cfg,"seta vid_rtx \"1\"") && has(cfg,"seta drs_enable \"0\"") &&
                has(cfg,"seta vid_vsync \"0\"") && has(cfg,"seta pt_caustics \"1\"") && has(cfg,"seta vid_geometry \"1280x720\"") &&
                has(cfg,scale?"seta viewsize \"75\"":"seta viewsize \"50\"") &&
                has(cfg,stock&&!inlineControl?"seta ray_tracing_api \"pipeline\"":"seta ray_tracing_api \"query\"") &&
                has(cfg,two?"seta pt_num_bounce_rays \"2\"":"seta pt_num_bounce_rays \"1\""),
                "Incorrect path tracing or resolution settings");
        require(count==(captures?3:1)&&has(text,targetAdapter().picked())&&
                has(text,"loading demo2")&&!has(text,"Device lost")&&
                has(text,stock&&!inlineControl?"Using VK_KHR_ray_tracing_pipeline":"Using VK_KHR_ray_query"),"Q2 graphics path or screenshot failure");
        if(stock&&!inlineControl&&split&&!two&&!proof)
            require(has(log,scale?"first_vendor_grid=480x540x2":"first_vendor_grid=320x360x2")&&
                    has(log,"dispatches=0 vendor=3155 ")&&!has(log,"profile period_ns="),
                    "Native ray grid, launch count or profiler mismatch");
        if(!stock) {
            if(has(mode,"profile"))
                require(has(log,"missing=0 overflow=0 result=0")&&has(log,"profile type=query")&&
                        has(log,"profile type=tlas")&&has(log,"profile type=blas"),"GPU timestamps incomplete");
            else require(!has(log,"profile period_ns="),"Timing contaminated by profiling");
            const string expected=proof?" tlas=30 dispatches=90 ":two?" tlas=1262 dispatches=3786 ":" tlas=1262 dispatches=3155 ";
            if(proof) require(std::regex_search(log,std::regex("gpu rays=[1-9][0-9]* commits=[1-9][0-9]*")),
                              "No path traversal on the GPU");
            require(has(log,"first_sorted_blas=")&&has(log,scale?"first_query_grid=60x68x2":"first_query_grid=40x45x2")&&
                    std::regex_search(log,std::regex("summary modules=4 builds=[1-9][0-9]*"+expected+"vendor=0 submits=[1-9][0-9]* presents=[0-9]+ errors=0")),
                    "Missing complete compute dispatch record");
        }
        if(proof) {
            require(has(text," 15 frames,"),"Incomplete two-bounce proof");
            return "two-bounce capture (untimed)";
        }
        auto timed=timings(text,"631 frames, [0-9.]+ seconds: [0-9.]+ fps");
        return captures?"three sampled frames (untimed)":timed;
    }
    auto cfg=read(run/"vkQuake.cfg");
    require(count==1&&has(text,string("Device: ")+targetAdapter().name)&&has(text,"Playing demo from demo1.dem")&&
            has(cfg,has(mode,"off")?"r_rtshadows \"0\"":"r_rtshadows \"1\""),"vkQuake device, demo, setting or capture failure");
    if(stock) {
        require(!has(text,"Using ray queries"),"Native inline queries available, reassess baseline");
        return "native query unavailable (no RT comparison)";
    }
    require(has(text,"Using ray queries")&&has(log,"query_pipeline result=0"),"Missing inline queries");
    if(proof){
        auto line=timings(log,"gpu presents=384 rays=[0-9]+ commits=[0-9]+");
        unsigned rays=0,hits=0;
        require(std::sscanf(line.c_str(),"gpu presents=384 rays=%u commits=%u",&rays,&hits)==2&&
              (has(mode,"off") ? !rays&&!hits&&!has(log,"first_query_grid=") :
                rays>0&&hits>0&&has(log,"first_query_grid=")),"Incorrect GPU proof or disabled control");
        return line;
    }
    require(has(log,"first_query_grid=")&&has(log,"first_sorted_blas=")&&
            std::regex_search(log,std::regex("tlas=[1-9][0-9]* dispatches=[1-9][0-9]* vendor=0")),"No traversal");
    return timings(text,"969 frames +[0-9.]+ seconds +[0-9.]+ fps");
}
// Presentation timestamps cannot prove both clients sampled the same view.
// Read the client's own camera macros in the same command batch as each PNG.
static std::vector<string> captureViews(const fs::path &run) {
    const auto log=read(run/"baseq2/logs/console.log");
    const string number=R"(-?[0-9]+[.][0-9]+)";
    const string xyz="\\("+number+", "+number+", "+number+"\\)";
    const std::regex pattern("CAPTURE_VIEW "+xyz+" "+xyz);
    std::vector<string> views;
    for(std::sregex_iterator it(log.begin(),log.end(),pattern),end;it!=end;++it)
        views.push_back(it->str());
    require(views.size()==5,"Expected five camera readbacks");
    return views;
}
// Compare saved settings in both directions. Permit only the generated
// player name and the renderer's API selector to vary.
void compareCases(const fs::path &native,const fs::path &compute,bool repeat=false) {
    auto settings=[repeat](const fs::path &p){
        const bool sameApi=repeat||has(read(p/"mode.txt"),"-inline");
        const bool sameStart=has(read(p/"mode.txt"),"-sync");
        std::istringstream stream(read(p/"baseq2/q2config.cfg"));
        std::vector<string> rows;
        for(string row;std::getline(stream,row);)
            if(row.rfind("seta ",0)==0 && (sameStart||row.rfind("seta name ",0)!=0) &&
               (sameApi||row.rfind("seta ray_tracing_api ",0)!=0))rows.push_back(row);
        std::sort(rows.begin(),rows.end());
        return rows;
    };
    auto a=read(native/"mode.txt"),b=read(compute/"mode.txt");
    if(repeat){
        require(a.rfind("od-compute-image-clean-repeat-",0)==0&&has(a,"-sync")&&
                a.erase(a.find("-repeat"),7)==b,"Expected two synchronized compute captures");
    }else{
        auto pos=a.find("native");
        require(pos!=string::npos&&a.replace(pos,6,"compute")==b,"Different tests");
    }
    std::cout<<audit(native)<<"\n"<<audit(compute)<<"\n";
    if(has(b,"-align")){
        const auto one=read(native/"compute.log"),two=read(compute/"compute.log");
        if(has(one,"release_ms_hash=")||has(two,"release_ms_hash=")){
            const string pattern="paired_presents=[0-9]+ release_ms_hash=[0-9]+";
            require(timings(one,pattern)==timings(two,pattern),"Capture returns on different milliseconds");
        }
    }
    if(has(b,"-views")){
        const auto left=captureViews(native),right=captureViews(compute);
        for(size_t i=0;i<left.size();++i)
            require(left[i]==right[i],"Camera differs at screenshot "+std::to_string(i));
        std::cout<<"5 matching camera readbacks\n";
    }
    auto x=settings(native),y=settings(compute);
    require(!x.empty()&&x==y,"Saved settings differ");
    std::cout<<x.size()<<" matching saved settings\n";
}
void run(const fs::path &folder,string mode,GameProcess *paired=nullptr) {
    const auto path=folder/mode;
    require(fs::create_directory(path),"Run already exists");
    bool native=has(mode,"native"),q2=has(mode,"q2"),proof=has(mode,"proof")||has(mode,"off");
    write(path/"mode.txt",mode+(fold?"-fold":"")+(scaled?"-scaled":"")+(aux?"-aux":"")+(paired?"-sync":"")+(fixedStep?"-fixed":"")+(sequence?"-sequence":"")+(live?"-live":"")+(longPlay?"-long":"")+(alignFrames?"-align":"")+(live?"-views":"")+(inlinePair?"-inline":""));
    selectLayer(!native,proof,path);
    if(alignFrames){
        const auto key=folder.filename().wstring();
        env(L"COMMAND_CAPTURE_PAIR",key.c_str());
        env(L"COMMAND_CAPTURE_SIDE",native||has(mode,"repeat")?L"0":L"1");
    }else{
        SetEnvironmentVariableW(L"COMMAND_CAPTURE_PAIR",nullptr);
        SetEnvironmentVariableW(L"COMMAND_CAPTURE_SIDE",nullptr);
    }
    std::cout<<mode<<" starting"<<std::endl;
    if(has(mode,"od-")) {
        auto base=games/"od1111/Q2RTX-Overdrive";
        require(path.wstring().find(L' ')==wstring::npos,"Overdrive needs a space-free test directory");
        wstring args=L"+set homedir "+path.wstring()+
                     L" +set vid_geometry 1024x576 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0 +set sli 0"
                     L" +set vid_rtx 1 +set drs_enable 0 +set pt_num_bounce_rays 1 +set viewsize 100"
                     L" +set developer 1 +set logfile 2 +set ray_tracing_api ";
        if(scaled){
            args.replace(args.find(L"1024x576"),8,L"1280x720");
            args.replace(args.find(L"viewsize 100"),12,L"viewsize 50");
        }
        args+=native?L"pipeline":L"query";
        if(has(mode,"clean"))args+=L" +set con_notifylines 0";
        if(fixedStep)args+=L" +set fixedtime 25";
        if(has(mode,"record")) args+=L" +set cl_maxfps 40 +q1demo id1/id1/demo1.dem +wait 55 +record odescape +wait 300 +screenshot +wait 300 +stop +wait 5 +quit";
        else {
            checkHash(games/"odescape.dm2","859B698C2269F3BA7F5E758B5389700961B5A5B6560434C66A5255C8C441648B");
            auto demos=path/"baseq2/demos";
            fs::create_directories(demos);
            fs::copy_file(games/"odescape.dm2",demos/"odescape.dm2");
            if(live)args+=L" +set cl_async 0 +set cl_unfocused_fullspeed 1 +set timedemo 0 +demo odescape";
            else args+=scaled?L" +set timedemo 1 +wait 3 +viewsize 50 +wait 4 +demo odescape":L" +set timedemo 1 +demo odescape";
            if(has(mode,"image")){
                constexpr int waits[]={40,90,110,120,80},realtime[]={8,16,18,23,25},later[]={8,57,65,60,55};
                for(int i=0;i<(sequence?5:2);++i){
                    args+=L" +wait "+std::to_wstring(longPlay?later[i]:live?realtime[i]:waits[i]);
                    if(alignFrames)args+=L" +fixedtime +timedemo";
                    if(live)args+=L" +echo CAPTURE_VIEW $cl_viewpos $cl_viewdir";
                    if(fixedStep)args+=L" +fixedtime";
                    args+=L" +screenshot";
                }
                args+=L" +wait 5 +quit";
            }else args+=scaled?L" +wait 130 +screenshot +wait 352 +quit":L" +wait 482 +quit";
        }
        if(paired){
            require(has(mode,"image")&&!scaled,"Paired launches are untimed captures only");
            paired->start(base/"q2rtx.exe",base,args,path,true);
            return;
        }
        game(base/"q2rtx.exe",base,args,path,true,480000);
    }else if(q2) {
        auto base=games/"q2";
        auto args=L"+set basedir \""+base.wstring()+L"\" +set homedir \""+path.wstring()+
                  L"\" +set vid_geometry 1280x720 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0 +set sli 0 +set ray_tracing_api ";
        args+=native&&!inlinePair?L"pipeline":L"query";
        args+=has(mode,"two")?L" +set pt_num_bounce_rays 2":L" +set pt_num_bounce_rays 1";
        args+=scaled?L" +set viewsize 75":L" +set viewsize 50";
        args+=L" +set developer 1 +set logfile 2 +set timedemo 1 +demo q2demo1";
        args+=proof?L" +wait 12 +screenshot +wait 3 +quit":has(mode,"image")?L" +wait 120 +screenshot +wait 180 +screenshot +wait 200 +screenshot +wait 164 +quit":
                                L" +wait 661 +screenshot +wait 3 +quit";
        game(base/"q2rtx.exe",base,args,path,true);
    }else{
        fs::create_directory(path/"id1");
        fs::copy_file(games/"pak0.pak",path/"id1/pak0.pak");
        string cfg=has(mode,"off")?"r_rtshadows 0\n":"r_rtshadows 1\n";
        cfg+="r_gpulightmapupdate 1\nvid_vsync 0\n";
        cfg+=(proof||native)?"host_maxfps 60\nplaydemo demo1\n":"host_maxfps 0\ntimedemo demo1\n";
        for(unsigned i=0;i<384;i++)cfg+="wait\n";
        write(path/"id1/autoexec.cfg",cfg+"screenshot\nwait\nwait\nquit\n");
        auto appdata=_wgetenv(L"APPDATA");
        require(appdata!=nullptr,"Missing user data directory");
        fs::path console=fs::path(appdata)/"vkQuake/qconsole.log";
        auto before=fs::file_time_type::clock::now()-std::chrono::seconds(2);
        game(games/"vkq/vkQuake.exe",path,L"-basedir . -device 1 -window -width 640 -height 480 -nojoy -nosound -condebug",path,true);
        require(fs::last_write_time(console)>=before,"Stale Quake console");
        fs::copy_file(console,path/"console.log");
    }
    auto result=audit(path);
    write(path/"passed.txt",result+"\n");
    std::cout<<mode<<" "<<result<<std::endl;
}
}
int wmain(int argc,wchar_t **argv) try {
    std::array<wchar_t,32768> exe{};
    DWORD n=GetModuleFileNameW(nullptr,exe.data(),DWORD(exe.size()));
    require(n&&n<exe.size(),"Cannot locate executable");
    root=fs::path(exe.data()).parent_path();
    games=root.parent_path();
    if(argc==4&&(wstring(argv[1])==L"--compare"||wstring(argv[1])==L"--compare-repeat")){
        compareCases(argv[2],argv[3],wstring(argv[1])==L"--compare-repeat");return 0;
    }
    if(argc==3&&wstring(argv[1])==L"--audit") {
        std::cout<<audit(argv[2])<<std::endl;
        return 0;
    }
    env(L"COMMAND_QUERY_PROFILE",L"0");
    fold=argc>=3&&wstring(argv[2])==L"--fold";
    scaled=argc==4&&wstring(argv[3])==L"--scaled";
    aux=argc==4&&wstring(argv[3])==L"--aux";
    wstring option=argc>=2?argv[1]:L"";
    longPlay=option==L"--quake-live-long";
    live=longPlay||option==L"--quake-live";
    alignFrames=live||option==L"--quake-paired";
    sequence=alignFrames||option==L"--quake-sequence"||option==L"--quake-sequence-fixed";
    fixedStep=option==L"--quake-fixed"||option==L"--quake-sequence-fixed";
    const bool paired=sequence||fixedStep||option==L"--quake-sync";
    const bool repeat=argc==4&&wstring(argv[3])==L"--repeat";
    require(!repeat||paired,"Repeat requires synchronized Quake captures");
    require(!paired||((aux||repeat)&&fold),"Paired captures require --fold and either --aux or --repeat");
    require(!aux||paired||wstring(argv[1])==L"--quake-clean","Mixed path is an untimed diagnostic only");
    require(argc==2||(fold&&(argc==3||scaled||aux||repeat)),"Expected a test with optional --fold [--scaled | --aux | --repeat]");
    if(option==L"--query-frames"){
        require(fold&&!aux,"Use --query-frames --fold [--scaled] on a KHR ray query GPU");
        inlinePair=true;
        option=L"--frames";
    }
    const bool reverse=option==L"--timing-reverse";
    if(reverse)option=L"--timing";
    bool sample=option==L"--profile"||option==L"--sample"||option==L"--native";
    bool od=paired||option==L"--quake-clean"||option==L"--quake-timing"||option==L"--record-quake"||option==L"--quake-native"||option==L"--quake-compute"||option==L"--quake-frames";
    require(!fold||sample||od||option==L"--frames"||option==L"--timing","Fold is for path tracing comparisons");
    require(od||sample||option==L"--timing"||option==L"--frames"||option==L"--paths"||option==L"--shadows"||option==L"--quake",
            "Use --profile, --sample, --timing, --timing-reverse, --paths, --frames, --query-frames, --record-quake, --quake-native, --quake-compute, --quake-frames, --quake-clean, --quake-sync, --quake-fixed, --quake-sequence, --quake-sequence-fixed, --quake-live, --quake-live-long, --quake-paired, --quake-timing, --shadows, --quake, --compare <native> <compute> or --audit <case>");
    require(fs::exists(root/"command_compute.dll")&&fs::exists(root/"VkLayer_command_compute.json"),"Missing layer");
    if(od){
        auto base=games/"od1111/Q2RTX-Overdrive";
        checkHash(base/"q2rtx.exe","F597B9BF27B9EFF3D1B1310C9DB0E58CB15439CEDAEA596C1B3AED7A88CE6BC6");
        checkHash(base/"baseq2/shaders.pkz","B958057267F01E1CB1874833510C5BF785FFAA034D2435ED17B8302C31CA0DA9");
        checkHash(base/"id1/id1/pak0.pak","35A9C55E5E5A284A159AD2A62E0E8DEF23D829561FE2F54EB402DBC0A9A946AF");
    }else if(sample||option==L"--timing"||option==L"--frames"||option==L"--paths")
        checkHash(games/"q2/q2rtx.exe","2BE03E86B51519944F992623AC41635499AD967A28FDBBF4BC28B5EA367A7F58");
    else {
        checkHash(games/"vkq/vkQuake.exe","17E16BC88E32C612A7982E71394CCF29B0AB632E38F2933276C9622393157524");
        checkHash(games/"pak0.pak","35A9C55E5E5A284A159AD2A62E0E8DEF23D829561FE2F54EB402DBC0A9A946AF");
    }
    Turns turns;
    if(games.parent_path().filename()=="command-build"){
        for(auto id:{"pc.turn","pc.gpu0","pc.gpu1","pc.gpu2"})turns.take(games.parent_path(),id);
    }
    auto folder=root/"runs"/(std::to_string(GetTickCount64())+"-"+std::to_string(GetCurrentProcessId()));
    require(fs::create_directories(folder),"Existing session");
    std::cout<<folder<<std::endl;
    if(od){
        if(paired){
            // Let both unmodified clients initialize their random effects in
            // the same second. Never use concurrent clients for timings.
            GameProcess a,b;
            const string control=repeat?"od-compute-image-clean-repeat":"od-native-image-clean";
            run(folder,control,&a);
            run(folder,"od-compute-image-clean",&b);
            SYSTEMTIME now;
            GetSystemTime(&now);
            Sleep(1010-now.wMilliseconds);
            FILETIME left,right;
            GetSystemTimePreciseAsFileTime(&left);
            a.resume();
            b.resume();
            GetSystemTimePreciseAsFileTime(&right);
            auto ticks=[](FILETIME t){return (ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
            write(folder/"resume.txt",std::to_string(ticks(left))+" "+std::to_string(ticks(right))+"\n");
            a.wait(480000);
            b.wait(300000);
            require(ticks(left)/10000000==ticks(right)/10000000,"Capture launches crossed a second");
            compareCases(folder/control,folder/"od-compute-image-clean",repeat);
        }else if(option==L"--quake-timing"){
            for(auto mode:{"od-compute-1","od-native-1","od-native-2","od-compute-2"})run(folder,mode);
            for(auto i:{"1","2"})compareCases(folder/(string("od-native-")+i),folder/(string("od-compute-")+i));
        }else if(option==L"--quake-clean"){
            run(folder,"od-native-image-clean");run(folder,"od-compute-image-clean");
            compareCases(folder/"od-native-image-clean",folder/"od-compute-image-clean");
        }else if(option==L"--quake-frames"){
            run(folder,"od-native-image");run(folder,"od-compute-image");
            compareCases(folder/"od-native-image",folder/"od-compute-image");
        }
        else run(folder,option==L"--record-quake"?"od-native-record":option==L"--quake-native"?"od-native":"od-compute");
    }else if(sample){
        bool profile=option==L"--profile";
        if(profile)env(L"COMMAND_QUERY_PROFILE",L"1");
        run(folder,profile?"q2-compute-profile":option==L"--native"?"q2-native-sample":"q2-compute-sample");
    }else if(option==L"--shadows"){
        run(folder,"native");run(folder,"proof");run(folder,"off");
    }else if(option==L"--quake"){
        for(int i=1;i<=3;i++)run(folder,"quake-"+std::to_string(i));
    }else if(option==L"--paths"){
        for(auto mode:{"q2-native-two-proof","q2-compute-two-proof","q2-native-two","q2-compute-two"})run(folder,mode);
    }else if(option==L"--frames"){
        run(folder,"q2-native-image");run(folder,"q2-compute-image");
        compareCases(folder/"q2-native-image",folder/"q2-compute-image");
    }else{
        for(int pair=1;pair<=3;pair++){
            const string id=std::to_string(pair);
            const bool nativeFirst=(pair%2!=0)!=reverse;
            run(folder,(nativeFirst?"q2-native-":"q2-compute-")+id);
            run(folder,(nativeFirst?"q2-compute-":"q2-native-")+id);
        }
        for(auto i:{"1","2","3"})compareCases(folder/(string("q2-native-")+i),folder/(string("q2-compute-")+i));
    }
    write(folder/"verified.txt","All cases passed\n");
    return 0;
} catch(const std::exception &e) {
    std::cerr<<e.what()<<std::endl;return 1;
}
