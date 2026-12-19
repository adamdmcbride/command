// SPDX-License-Identifier: BSD-2-Clause
#include "refresh.h"
#include "pacer.h"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <atomic>
#include <memory>
#include <new>

struct Pulse {
    dispatch_semaphore_t wake=dispatch_semaphore_create(0);
    std::atomic<bool> armed{false};
    bool wait(){
        armed.store(true);
        // On timeout retire the entire link, never reuse a late signal.
        return dispatch_semaphore_wait(wake,dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC))==0;
    }
};
struct XeRefresh {
    CVDisplayLinkRef link=nullptr;
    XePacer *fallback=nullptr;
    uint64_t panelID=0;
    std::shared_ptr<Pulse> pulse;
    void stop(){
        if(link){
            if(CVDisplayLinkIsRunning(link))CVDisplayLinkStop(link);
            CVDisplayLinkRelease(link);
            link=nullptr;
        }
        pulse.reset();
    }
    bool usePanel(){
        stop();
        fallback=xePacerCreate(panelID,0);
        return fallback!=nullptr;
    }
    ~XeRefresh(){stop();xePacerRelease(fallback);}
};
XeRefresh *xeRefreshCreate(uint32_t displayID,uint64_t panelID){
    if(!displayID)return nullptr;
    try {
        auto handle=std::make_unique<XeRefresh>();
        handle->panelID=CGDisplayIsBuiltin(displayID)?panelID:0;
        // The active-displays overload can fail even for a usable main panel.
        if(CVDisplayLinkCreateWithCGDisplay(displayID,&handle->link)==kCVReturnSuccess&&handle->link){
            auto pulse=std::make_shared<Pulse>();
            handle->pulse=pulse;
            CVReturn rc=CVDisplayLinkSetOutputHandler(handle->link,
                ^CVReturn(CVDisplayLinkRef,const CVTimeStamp*,const CVTimeStamp*,CVOptionFlags,CVOptionFlags*){
                    if(pulse->armed.exchange(false))dispatch_semaphore_signal(pulse->wake);
                    return kCVReturnSuccess;
                });
            if(!rc&&!CVDisplayLinkStart(handle->link))return handle.release();
        }
        return handle->usePanel()?handle.release():nullptr;
    } catch (...) {return nullptr;}
}
XeRefresh *xeRefreshCreateMain(){
    auto display=CGMainDisplayID();
    if(display&&!CGDisplayIsBuiltin(display))return xeRefreshCreate(display,0);
    uint64_t panelID=0;
    io_iterator_t iter=IO_OBJECT_NULL;
    auto matching=IOServiceMatching("HaswellPanel");
    if(matching&&IOServiceGetMatchingServices(kIOMainPortDefault,matching,&iter)==KERN_SUCCESS){
        auto panel=IOIteratorNext(iter);
        if(panel){
            auto other=IOIteratorNext(iter);
            if(other)IOObjectRelease(other);
            else if(IORegistryEntryGetRegistryEntryID(panel,&panelID)!=KERN_SUCCESS)panelID=0;
            IOObjectRelease(panel);
        }
        IOObjectRelease(iter);
    }
    if(display)return xeRefreshCreate(display,panelID);
    // A pre-login session can have an active physical panel but no CG display.
    if(!panelID)return nullptr;
    auto *handle=new(std::nothrow) XeRefresh;
    if(!handle)return nullptr;
    handle->panelID=panelID;
    if(handle->usePanel())return handle;
    delete handle;
    return nullptr;
}
int xeRefreshWait(XeRefresh *p){
    if(!p)return 0;
    if(p->link){
        if(p->pulse->wait())return 1;
        if(!p->usePanel())return 0;
    }
    return xePacerWait(p->fallback);
}
const char *xeRefreshSource(const XeRefresh *p){
    if(p&&p->link)return "CoreVideo";
    if(p&&p->fallback)return "XeGfxTiming";
    return "none";
}
void xeRefreshRelease(XeRefresh *p){delete p;}
