// SPDX-License-Identifier: MIT
#include "preview_pixels.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

int main(){
    uint32_t seed=0x84bf21a1u;
    size_t samples=0;
    for(size_t n:{0,1,2,3,4,5,7,8,15,16,17,127,639,640,641,1919,640*360,641*359,1920*1080}){
        std::vector<uint32_t> input(n+2);
        for(auto &x:input){
            seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
            x=seed;
        }
        if(n)input[1]=0x04030201;
        const auto original=input;
        for(bool rgba:{false,true}){
            std::vector<uint32_t> got(n+2,0x9a9a9a9a),expected=got;
            std::copy_n(input.data()+1,n,expected.data()+1);
            if(rgba)for(size_t i=1;i<=n;++i){
                auto bytes=reinterpret_cast<unsigned char*>(&expected[i]);
                std::swap(bytes[0],bytes[2]);
            }
            preview_pixels::copy(got.data()+1,input.data()+1,n,rgba);
            if(input!=original || expected!=got)throw std::runtime_error("preview bytes or guard changed");
            samples+=n;
        }
    }
    uint32_t image[]{0,1,2,3,4,5,6};
    auto original=preview_pixels::checksum(image,7);
    for(auto &p:image) {
        p^=0xff000000u;
        if(preview_pixels::checksum(image,7)!=original)return 2;
        p^=1;
        if(preview_pixels::checksum(image,7)==original)return 3;
        p^=1;
    }
    std::cout<<"preview_pixels="<<samples<<" byte_errors=0 guard_errors=0\n";
}
