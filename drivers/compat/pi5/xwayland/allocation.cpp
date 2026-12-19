// Execute the upstream allocation calls and GBM eligibility condition.
// No X server or GPU is required. Eligibility does not imply allocation.
#include <cstdio>
#include <initializer_list>
#include "hints.inc"
struct Screen {bool rootless; bool (*CreatePixmap)(Screen*,int,int,int,unsigned);};
struct GLX {Screen *pScreen;};
struct Format {int rgbBits;};
static bool eligible(Screen *xwl_screen,int width,int height,int depth,unsigned hint){
#include "branch.inc"
        return true;
    }
    return false;
}
static bool request(bool patch,bool rootless,int width,int height,int depth){
    Screen screen{rootless,eligible};
    GLX g{&screen},*pGlxScreen=&g;
    Format f{depth},*config=&f;
    bool pPixmap;
    if(patch){
#include "b.inc"
    } else {
#include "a.inc"
    }
    return pPixmap;
}
int main(){
    int n=0,changes=0;
    for(bool root:{false,true})for(int w:{0,1,32})for(int h:{0,1,32})for(int bits:{8,16,24,32}){
        bool before=request(false,root,w,h,bits),after=request(true,root,w,h,bits);
        bool valid=w>0&&h>0&&bits>=15;
        if(before!=(root&&valid)||after!=valid)return 1;
        changes+=before!=after;
        ++n;
    }
    printf("allocation_cases=%d changed=%d rootful_1x1x32=%d->%d\n",n,changes,request(false,false,1,1,32),request(true,false,1,1,32));
    return n==72&&changes==12?0:1;
}
