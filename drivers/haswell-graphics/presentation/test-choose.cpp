// SPDX-License-Identifier: BSD-2-Clause
#include "choose.hpp"
#include <assert.h>
#include <stdio.h>

int main(void) {
    enum { empty = 255 };
    unsigned pending[3] = {45,43,empty};
    assert(xeAvailable(pending,3,empty,1)==2);
    assert(xeAvailable(NULL,3,empty,1)==3);
    assert(xeAvailable(pending,3,empty,3)==3);
    for (unsigned mask=0;mask<8;mask++) {
        for (unsigned i=0;i<3;i++) pending[i]=(mask & (1u<<i)) ? empty : i;
        for (unsigned start=0;start<3;start++) {
            size_t found=xeAvailable(pending,3,empty,start);
            assert((found==3)==(mask==0));
            if (found<3) {
                assert(pending[found]==empty);
                for (unsigned i=start;i!=found;i=(i+1)%3) assert(pending[i]!=empty);
            }
        }
    }
    puts("PASS frame 46 regression and 24 availability/cursor cases");
}
