// SPDX-License-Identifier: MIT
#pragma once
#include "../windows_test.h"
#include <vector>
#include "edge.inc"

static std::vector<uint32_t> edgeProgram(const string &mode) {
    if(mode.rfind("attributes-",0)==0)return {std::begin(attributesShader),std::end(attributesShader)};
    if(mode.rfind("address-",0)==0)return {std::begin(addressShader),std::end(addressShader)};
    if(mode.rfind("array-",0)==0)return {std::begin(query_arrayShader),std::end(query_arrayShader)};
    if(mode.rfind("shared-",0)==0)return {std::begin(shared_edgeShader),std::end(shared_edgeShader)};
    return {std::begin(grazingShader),std::end(grazingShader)};
}

// A separate, fixed-input binary. Keep all settings local to this process.
static bool edgeSetup(Turns &turns,const string &mode) {
    const auto end=mode.find('-');
    const string test=end==string::npos?"":mode.substr(0,end+1);
    if(!test.empty()&&test!="address-"&&test!="attributes-"&&test!="array-"&&test!="shared-")return false;
    const bool trace=mode==test+"trace";
    if(!trace&&mode!=test+"build")return false;
    const auto dir=fs::current_path();
    const auto parent=dir.parent_path().parent_path();
    if(parent.filename()=="command-build"){
        for(auto key:{"pc.turn","pc.gpu0","pc.gpu1","pc.gpu2"})turns.take(parent,key);
    }
    const auto log=dir/("edge-"+mode+".log");
    if(fs::exists(log)||!fs::exists(dir/"command_compute.dll")||
       !fs::exists(dir/"VkLayer_command_compute.json"))return false;
    // The validation code and the layer also read the C runtime environment.
    auto set=[](const char *name,const string &value){
        require(_putenv_s(name,value.c_str())==0,string("Cannot set ")+name);
    };
    set("VK_LOADER_DRIVERS_SELECT","*nv-vk64.json");
    set("VK_LAYER_PATH",dir.string());
    set("VK_INSTANCE_LAYERS","VK_LAYER_COMMAND_compute");
    set("COMMAND_QUERY_LOG",log.string());
    set("COMMAND_QUERY_ENABLE","1");
    set("COMMAND_QUERY_PROOF","1");
    set("COMMAND_FOLD_GROUPS","1");
    set("COMMAND_ONLY_FOLD","0");
    set("COMMAND_AUXILIARY","0");
    set("COMMAND_ORDER_COUNT","257");
    set("COMMAND_SHARED_EDGE",test=="shared-"?"1":"");
    set("COMMAND_ORDER_STATIC",trace?"1":"");
    set("COMMAND_QUERY_UNSORTED","");
    return true;
}
