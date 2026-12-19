// SPDX-License-Identifier: BSD-2-Clause
#include "pacer.h"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <IOKit/IOKitLib.h>
#include <atomic>
#include <cstdio>
#include <unistd.h>
static std::atomic<unsigned> ticks{0};
static CVReturn count(CVDisplayLinkRef,const CVTimeStamp*,const CVTimeStamp*,CVOptionFlags,CVOptionFlags*,void*) {
    ++ticks;return kCVReturnSuccess;
}
int main(){
    setbuf(stdout,nullptr);
    if(!getuid()||geteuid()!=getuid())return 1;
    alarm(12);
    auto mainID=CGMainDisplayID();
    uint32_t active=0;
    auto result=CGGetActiveDisplayList(0,nullptr,&active);
    printf("display=%u mainBuiltIn=%d listResult=%d active=%u\n",mainID,CGDisplayIsBuiltin(mainID),result,active);
    CVDisplayLinkRef link=nullptr;
    auto rc=CVDisplayLinkCreateWithActiveCGDisplays(&link);
    printf("active link create=%d\n",rc);
    if((rc||!link)&&mainID){
        if(link)CVDisplayLinkRelease(link);
        link=nullptr;
        rc=CVDisplayLinkCreateWithCGDisplay(mainID,&link);
        printf("main display link create=%d\n",rc);
    }
    if(!rc&&link){
        rc=CVDisplayLinkSetOutputCallback(link,count,nullptr);
        if(!rc)rc=CVDisplayLinkStart(link);
        if(!rc){sleep(2);CVDisplayLinkStop(link);}
    }
    if(link)CVDisplayLinkRelease(link);
    printf("native callbacks=%u\n",ticks.load());
    auto panel=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HaswellPanel"));
    uint64_t panelID=0;
    if(panel){
        if(IORegistryEntryGetRegistryEntryID(panel,&panelID)!=KERN_SUCCESS)panelID=0;
        IOObjectRelease(panel);
    }
    auto fallback=xePacerCreate(panelID,ticks.load()>0);
    printf("XeGfx panel=%d fallback=%d\n",panelID!=0,fallback!=nullptr);
    if(!fallback)return ticks.load()?0:2;
    for(int i=0;i<120;i++){
        if(!xePacerWait(fallback)){xePacerRelease(fallback);return 3;}
    }
    xePacerRelease(fallback);
    puts("fallback delivered 120 waits");return 0;
}
