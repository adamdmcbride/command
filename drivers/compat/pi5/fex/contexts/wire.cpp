// Inject only local Xlib error records in two lab processes' display roles.
// Test the prior translator, host application, and guest application separately.
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "ThunkLibs/libGL/ContextError.h"
#define REQUIRE(x) do{if(!(x)){fprintf(stderr,"failed line %d\n",__LINE__);exit(1);}}while(0)
static int prev,host,guest;
static Display *guest_display;
static bool consume;
static Bool prior(Display*,XErrorEvent*,xError*) {++prev;return consume?False:True;}
static int app(Display* d,XErrorEvent*) {if(d==guest_display)++guest;else ++host;return 0;}
static void signal_local(Display *d,int op,int minor,int code){
    xError err{};
    err.type=X_Error;err.errorCode=code;err.majorCode=op;err.minorCode=minor;
    LockDisplay(d);
    err.sequenceNumber=static_cast<CARD16>(X_DPY_GET_LAST_REQUEST_READ(d));
    _XError(d,&err);
    UnlockDisplay(d);
}
int main(){
    REQUIRE(XInitThreads());
    auto d=XOpenDisplay(nullptr);
    guest_display=XOpenDisplay(nullptr);
    REQUIRE(d&&guest_display);
    int op=0,ev=0,base=0;
    REQUIRE(XQueryExtension(d,"GLX",&op,&ev,&base));
    auto x11=dlopen("libX11.so.6",RTLD_NOW);
    REQUIRE(x11);
    auto old=XSetErrorHandler(app);
    for(int code:{BadMatch,BadValue,BadAlloc,base+GLXBadContext,base+GLXBadFBConfig,base+GLXBadProfileARB}){
        auto previous=XESetWireToError(d,code,prior);
        prev=host=guest=0;
        auto invoke=[&](int major,int minor){
            auto result=GLXBridge::Request(x11,d,[&]{
                signal_local(d,major,minor,code);
                return 314;
            },[&](const xError& wire){
                REQUIRE(!GLXBridge::Pending::active&&wire.errorCode==code&&wire.majorCode==op&&wire.minorCode==0);
                signal_local(guest_display,wire.majorCode,wire.minorCode,wire.errorCode);
            });
            REQUIRE(result==314);
        };
        invoke(op,0); REQUIRE(prev==1&&guest==1&&host==0);
        invoke(op,1); REQUIRE(prev==2&&guest==1&&host==1);
        invoke(2,0); REQUIRE(prev==3&&guest==1&&host==2);
        consume=true;invoke(op,0);consume=false; REQUIRE(prev==4&&guest==1&&host==2);
        signal_local(d,op,0,code);REQUIRE(prev==5&&guest==1&&host==3);
        REQUIRE(XESetWireToError(d,code,previous)==prior);
        printf("code=%d matching=1 other_minor=1 other_major=1 prior_consumed=1 restored=1\n",code);
    }
    XSetErrorHandler(old);
    XCloseDisplay(guest_display);XCloseDisplay(d);dlclose(x11);
}
