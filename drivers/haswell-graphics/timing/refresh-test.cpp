// SPDX-License-Identifier: BSD-2-Clause
#include "refresh.h"
#include <CoreGraphics/CoreGraphics.h>
#include <chrono>
#include <cstdio>
#include <unistd.h>
int main(){
    alarm(12);
    if(xeRefreshCreate(0,0)||xeRefreshWait(nullptr))return 1;
    for(int pass=0;pass<3;pass++){
        auto link=xeRefreshCreateMain();
        if(!link)return 2;
        for(int i=0;i<40;i++){
            if(i==10)usleep(68000);
            if(!xeRefreshWait(link))return 3;
        }
        printf("pass=%d clock=%s callbacks=40\n",pass,xeRefreshSource(link));
        xeRefreshRelease(link);
    }
    return 0;
}
