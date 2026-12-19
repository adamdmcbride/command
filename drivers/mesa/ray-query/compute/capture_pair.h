// SPDX-License-Identifier: MIT
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <cstdlib>

// Optional test synchronization. Wait for the other process to present the
// same ordinal. Never change either process's clock or simulation settings.
class CapturePair {
    HANDLE ready[2][2]{};
    unsigned side=0;
    HANDLE exchange=nullptr;
    volatile LONG64 *arrival=nullptr;
    LONG64 hz=0;
    static LONG64 now(){
        LARGE_INTEGER value;
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    }
public:
    unsigned count=0, late=0;
    unsigned long long releaseHash=0;
    bool active=false;
    bool start(){
        const char *id=std::getenv("COMMAND_CAPTURE_PAIR");
        const char *role=std::getenv("COMMAND_CAPTURE_SIDE");
        if(!id||!*id)return true;
        if(!role||(std::string(role)!="0"&&std::string(role)!="1"))return false;
        side=role[0]-'0';
        for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j){
            auto name=std::string("Local\\CommandCapture-")+id+"-"+std::to_string(i*2+j);
            if(!(ready[i][j]=CreateEventA(nullptr,FALSE,FALSE,name.c_str()))){
                finish();
                return false;
            }
        }
        LARGE_INTEGER frequency;
        auto name=std::string("Local\\CommandCapture-")+id+"-time";
        exchange=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,4*sizeof(LONG64),name.c_str());
        if(!exchange||!(arrival=static_cast<LONG64*>(MapViewOfFile(exchange,FILE_MAP_WRITE,0,0,4*sizeof(LONG64))))||
           !QueryPerformanceFrequency(&frequency)){
            finish();
            return false;
        }
        hz=frequency.QuadPart;
        count=late=0;
        releaseHash=0;
        active=true;
        return true;
    }
    bool arrive(){
        // Alternate slots so the faster peer cannot overwrite a pending signal.
        const unsigned slot=count&1;
        const LONG64 tick=now();
        InterlockedExchange64(arrival+2*side+slot,tick);
        if(!SetEvent(ready[side][slot])||
           WaitForSingleObject(ready[side^1][slot],count<16?210000:30000)!=WAIT_OBJECT_0){
            finish();
            return false;
        }
        // Returning on opposite sides of a timer tick can change client
        // interpolation even at identical presentation counts. Return early
        // in a common millisecond, leaving actual frame duration variable.
        const LONG64 peer=InterlockedCompareExchange64(arrival+2*(side^1)+slot,0,0);
        const LONG64 last=tick>peer?tick:peer;
        const LONG64 ms=last*1000/hz+2;
        const LONG64 deadline=ms*hz/1000+hz/10000;
        LONG64 done;
        while((done=now())<deadline)YieldProcessor();
        const LONG64 released=done*1000/hz;
        if(released!=ms)++late;
        releaseHash=releaseHash*16777619ULL+released;
        ++count;
        return true;
    }
    void finish(){
        active=false;
        if(arrival){UnmapViewOfFile(const_cast<LONG64*>(arrival));arrival=nullptr;}
        if(exchange){CloseHandle(exchange);exchange=nullptr;}
        for(auto &pair:ready)for(auto &event:pair)if(event){CloseHandle(event);event=nullptr;}
    }
};
#endif
