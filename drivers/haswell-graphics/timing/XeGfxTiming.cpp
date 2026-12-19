// SPDX-License-Identifier: BSD-2-Clause
#include <Headers/plugin_start.hpp>
#include <Headers/kern_api.hpp>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <mach/mach_time.h>
#include "timing.hpp"

static const char *disableArgs[]={"-xegfxtimingoff"};
PluginConfiguration ADDPR(config) {
    xStringify(PRODUCT_NAME),parseModuleVersion(xStringify(MODULE_VERSION)),
    LiluAPI::AllowNormal,disableArgs,1,nullptr,0,nullptr,0,
    KernelVersion::Tahoe,KernelVersion::Tahoe,[](){}
};

// Register before Lilu closes its startup API. Advertise the fixed panel
// profile here. Match it to a live PCI device and panel at client open,
// when IOFramebuffer has populated the timing information.
class EXPORT XeGfxTiming : public IOService {
    OSDeclareDefaultStructors(XeGfxTiming)
public:
    bool start(IOService *provider) override {
        if(!ADDPR(startSuccess)||getKernelVersion()!=KernelVersion::Tahoe ||
           !provider||!provider->metaCast("IOResources"))return false;
        if(!setProperty("XeGfxProfileVersion",1,32) ||
           !setProperty("XeGfxPixelClockHz",xegfx::clockHz,64) ||
           !setProperty("XeGfxTotalPixels",xegfx::pixels,64) ||
           !setProperty("XeGfxPeriodNS",xegfx::periodNS,64) ||
           !setProperty("XeGfxRefreshMilliHz",xegfx::refreshMilliHz,64))return false;
        if(!IOService::start(provider))return false;
        registerService();
        return true;
    }
};
OSDefineMetaClassAndStructors(XeGfxTiming,IOService)
extern "C" kern_return_t ADDPR(kern_start)(kmod_info_t*,void*);
extern "C" kern_return_t ADDPR(kern_stop)(kmod_info_t*,void*);
extern "C" { KMOD_EXPLICIT_DECL(local.haswell.XeGfxTiming,"0.1.2",XeGfxTiming_kern_start,XeGfxTiming_kern_stop) }
