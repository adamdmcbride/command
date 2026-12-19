// SPDX-License-Identifier: BSD-2-Clause
#include "timing.hpp"
#include "pacer.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <mach/mach.h>
#include <new>

struct XePacer {
    io_service_t service=IO_OBJECT_NULL, panel=IO_OBJECT_NULL;
    mach_timebase_info_data_t scale{};
    xegfx::Clock clock;
};
static uint64_t readValue(io_service_t service,CFStringRef key) {
    CFTypeRef obj=IORegistryEntryCreateCFProperty(service,key,kCFAllocatorDefault,0);
    if(!obj)return 0;
    int64_t value=0;
    bool ok=CFGetTypeID(obj)==CFNumberGetTypeID() &&
        CFNumberGetValue(static_cast<CFNumberRef>(obj),kCFNumberSInt64Type,&value);
    CFRelease(obj);
    return ok&&value>0?static_cast<uint64_t>(value):0;
}
static XePacer *make(io_service_t service) {
    auto *p=new(std::nothrow) XePacer;
    if(!p)return nullptr;
    if(mach_timebase_info(&p->scale)!=KERN_SUCCESS||!p->scale.numer||!p->scale.denom){
        delete p;return nullptr;
    }
    p->service=service;
    return p;
}
static uint32_t pci(io_service_t device,CFStringRef property){
    auto value=IORegistryEntryCreateCFProperty(device,property,kCFAllocatorDefault,0);
    if(!value)return 0;
    uint32_t result=0;
    auto data=static_cast<CFDataRef>(value);
    if(CFGetTypeID(value)==CFDataGetTypeID()&&CFDataGetLength(data)==4){
        CFDataGetBytes(data,CFRangeMake(0,4),reinterpret_cast<UInt8*>(&result));
        result=CFSwapInt32LittleToHost(result);
    }
    CFRelease(value);
    return result;
}
static bool validPanel(io_service_t panel, uint64_t panelID){
    uint64_t id=0;
    if(!IOObjectConformsTo(panel,"HaswellPanel")||
       IORegistryEntryGetRegistryEntryID(panel,&id)!=KERN_SUCCESS||id!=panelID)return false;
    io_registry_entry_t gpu=IO_OBJECT_NULL;
    if(IORegistryEntryGetParentEntry(panel,kIOServicePlane,&gpu)!=KERN_SUCCESS)return false;
    auto builtIn=IORegistryEntryCreateCFProperty(panel,CFSTR("built-in"),kCFAllocatorDefault,0);
    mach_timebase_info_data_t scale{};
    uint64_t ticks=readValue(panel,CFSTR("HaswellVBLPeriodTicks"));
    bool ok=IOObjectConformsTo(gpu,"IOPCIDevice") &&
        mach_timebase_info(&scale)==KERN_SUCCESS && scale.numer==scale.denom && scale.numer!=0 &&
        xegfx::matches({pci(gpu,CFSTR("vendor-id")),pci(gpu,CFSTR("device-id")),ticks,builtIn==kCFBooleanTrue}) &&
        readValue(panel,CFSTR("IOFBCurrentPixelClock"))==xegfx::clockHz &&
        readValue(panel,CFSTR("IOFBCurrentPixelCount"))==xegfx::pixels;
    IOObjectRelease(gpu);
    if(builtIn)CFRelease(builtIn);
    return ok;
}
XePacer *xePacerCreate(uint64_t panelID,int nativeLinkAvailable) {
    if(!panelID||nativeLinkAvailable)return nullptr;
    auto panel=IOServiceGetMatchingService(kIOMainPortDefault,IORegistryEntryIDMatching(panelID));
    if(!panel)return nullptr;
    if(!validPanel(panel,panelID)){IOObjectRelease(panel);return nullptr;}
    auto s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("XeGfxTiming"));
    XePacer *result=nullptr;
    if(s&&readValue(s,CFSTR("XeGfxProfileVersion"))==1 &&
       readValue(s,CFSTR("XeGfxPixelClockHz"))==xegfx::clockHz &&
       readValue(s,CFSTR("XeGfxTotalPixels"))==xegfx::pixels &&
       readValue(s,CFSTR("XeGfxPeriodNS"))==xegfx::periodNS &&
       readValue(s,CFSTR("XeGfxRefreshMilliHz"))==xegfx::refreshMilliHz)
        result=make(s);
    if(result)result->panel=panel;
    else { if(s)IOObjectRelease(s);IOObjectRelease(panel); }
    return result;
}
void xePacerRelease(XePacer *p){
    if(p&&p->service)IOObjectRelease(p->service);
    if(p&&p->panel)IOObjectRelease(p->panel);
    delete p;
}
void xePacerReset(XePacer *p){if(p)p->clock.reset();}
int xePacerWait(XePacer *p){
    if(!p)return 0;
    if(p->service){
        if(!IORegistryEntryInPlane(p->service,kIOServicePlane)||!IORegistryEntryInPlane(p->panel,kIOServicePlane))return 0;
    }
    const __uint128_t now=__uint128_t(mach_absolute_time())*p->scale.numer/p->scale.denom;
    if(now>UINT64_MAX)return 0;
    auto ns=p->clock.frameStart(static_cast<uint64_t>(now));
    const __uint128_t deadline=(__uint128_t(ns)*p->scale.denom+p->scale.numer-1)/p->scale.numer;
    if(!ns||deadline>UINT64_MAX)return 0;
    if(ns==now)return 1;
    return mach_wait_until(static_cast<uint64_t>(deadline))==KERN_SUCCESS;
}
#ifdef XEGFX_TEST_REPLAY
extern "C" XePacer *replayTiming(uint64_t period){
    return period==xegfx::periodNS?make(IO_OBJECT_NULL):nullptr;
}
#endif
