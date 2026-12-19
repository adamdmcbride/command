// SPDX-License-Identifier: MIT
#pragma once
// Per-process test selection only. No renderer decision uses the adapter label.
#include "../windows_test.h"
struct TestAdapter {
    unsigned vendor,id;
    const char *name,*pci,*pattern;
    const wchar_t *filter;
    string receipt() const {return string("device=")+name+" pci="+pci;}
    string picked() const {return string("Picked physical device 0: ")+name;}
};
inline TestAdapter targetAdapter(){
    const char *label=std::getenv("COMMAND_TEST_ADAPTER");
    string value=label?label:"nvidia";
    if(value=="nvidia")return {0x10de,0x1b82,"NVIDIA GeForce GTX 1070 Ti","10de:1b82","*nv-vk64.json",L"*nv-vk64.json"};
    if(value=="gtx1080ti")return {0x10de,0x1b06,"NVIDIA GeForce GTX 1080 Ti","10de:1b06","*nv-vk64.json",L"*nv-vk64.json"};
    if(value=="intel")return {0x8086,0xe20b,"Intel(R) Arc(TM) B580 Graphics","8086:e20b","*igvk64.json",L"*igvk64.json"};
    if(value=="amd")return {0x1002,0x164e,"AMD Radeon(TM) Graphics","1002:164e","*amd-vulkan64.json",L"*amd-vulkan64.json"};
    throw std::runtime_error("Unknown test adapter");
}
