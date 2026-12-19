// SPDX-License-Identifier: MIT
#include <png.h>
#include <cmath>
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

struct Image {
   png_image png{};
   std::vector<unsigned char> rgb;
   bool load(const char *path) {
      png.version = PNG_IMAGE_VERSION;
      if (!png_image_begin_read_from_file(&png, path))
         return false;
      if (!png.width || !png.height || png.width > 8192 || png.height > 8192)
         return false;
      png.format = PNG_FORMAT_RGB;
      rgb.resize(PNG_IMAGE_SIZE(png));
      return png_image_finish_read(&png, nullptr, rgb.data(), 0, nullptr) != 0;
   }
   ~Image() { png_image_free(&png); }
};

static double luma(const Image &img,size_t pixel) {
    const auto *c=&img.rgb[3*pixel];
    return .299*c[0]+.587*c[1]+.114*c[2];
}

// Separate coherent brightness shifts from per-pixel noise. Keep the sign
// (second image minus first) and use the true sample count at cropped edges.
struct Brightness {
    double mean=0,peak=0,absolute=0;
    unsigned darker=0,brighter=0;
    unsigned x=0,y=0;
};
static Brightness brightness(const Image &a,const Image &b) {
    Brightness result;
    const unsigned w=a.png.width,h=a.png.height;
    for(unsigned y=0;y<h;y+=16)for(unsigned x=0;x<w;x+=16) {
        double sum=0;
        unsigned right=std::min(x+16,w),bottom=std::min(y+16,h);
        for(unsigned j=y;j<bottom;++j)for(unsigned i=x;i<right;++i){
            double delta=luma(b,j*w+i)-luma(a,j*w+i);
            result.absolute+=std::abs(delta);
            sum+=delta;
        }
        result.mean+=sum;
        double change=sum/((right-x)*(bottom-y));
        // Count local changes even if a brighter and darker area cancel.
        result.darker+=change < -1.0-1e-9;
        result.brighter+=change > 1.0+1e-9;
        if(std::abs(change)>std::abs(result.peak)){
            result.peak=change;
            result.x=x;
            result.y=y;
        }
    }
    result.mean/=w*h;
    result.absolute/=w*h;
    return result;
}

// Single-scale SSIM on full-range gamma-encoded luma. Evaluate every
// complete 11x11 window with a normalized Gaussian (sigma 1.5).
static double lumaSsim(const Image &a,const Image &b) {
    constexpr int radius=5;
    const size_t w=a.png.width,h=a.png.height;
    if(w<11||h<11)return NAN;
    std::array<double,11> weights{};
    double norm=0;
    for(int k=-radius;k<=radius;k++){
        weights[k+radius]=std::exp(-k*k/4.5);
        norm+=weights[k+radius];
    }
    for(auto &v:weights)v/=norm;
    using Moments=std::array<double,5>;
    std::vector<Moments> rows(11*w),line(w);
    auto add=[](Moments &dst,const Moments &src,double k) {
        for(unsigned i=0;i<5;i++)dst[i]+=src[i]*k;
    };
    double sum=0;
    constexpr double c1=2.55*2.55,c2=7.65*7.65;
    for(size_t y=0;y<h;y++){
        for(size_t x=0;x<w;x++){
            double u=luma(a,y*w+x),v=luma(b,y*w+x);
            line[x]={u,v,u*u,v*v,u*v};
        }
        for(size_t x=0;x+10<w;x++){
            Moments m{};
            for(unsigned j=0;j<11;j++)add(m,line[x+j],weights[j]);
            rows[(y%11)*w+x]=m;
        }
        if(y<10)continue;
        for(size_t x=0;x+10<w;x++){
            Moments m{};
            for(unsigned j=0;j<11;j++)add(m,rows[((y-10+j)%11)*w+x],weights[j]);
            double uv=m[0]*m[1],square=m[0]*m[0]+m[1]*m[1];
            sum+=((2*uv+c1)*(2*(m[4]-uv)+c2))/((square+c1)*(m[2]+m[3]-square+c2));
        }
    }
    return sum/((w-10)*(h-10));
}

static bool testSsim() {
    Image a,b;
    a.png.width=b.png.width=32;
    a.png.height=b.png.height=27;
    a.rgb.resize(32*27*3);
    b.rgb.resize(a.rgb.size(),255);
    // With uniform black and white, only the luminance term differs.
    if(!(std::abs(lumaSsim(a,b)-1.0/10001)<1e-10))return false;
    if(std::abs(brightness(a,b).mean-255)>1e-8)return false;
    std::fill(b.rgb.begin(),b.rgb.end(),0);
    for(unsigned y=16;y<27;y++)for(unsigned x=16;x<32;x++)
        for(int c=0;c<3;c++)b.rgb[3*(y*32+x)+c]=9;
    auto tile=brightness(a,b);
    if(tile.brighter!=1||tile.darker||brightness(b,a).darker!=1||tile.x!=16||tile.y!=16||std::abs(tile.peak-9)>1e-8||
       std::abs(tile.mean-9.*11*16/(27*32))>1e-8||
       std::abs(brightness(b,a).peak+9)>1e-8||brightness(a,a).mean!=0)return false;
    // Two opposite patches cancel in the frame mean but both must register.
    std::fill(a.rgb.begin(),a.rgb.end(),16);
    b.rgb=a.rgb;
    for(unsigned y=0;y<16;y++)for(unsigned x=0;x<32;x++)
        for(int c=0;c<3;c++)b.rgb[3*(y*32+x)+c]=x<16?8:24;
    tile=brightness(a,b);
    if(tile.brighter!=1||tile.darker!=1||std::abs(tile.mean)>1e-8||
       std::abs(tile.absolute-8.*16/27)>1e-8)return false;
    for(size_t i=0;i<a.rgb.size();i++)a.rgb[i]=i%256;
    return std::abs(lumaSsim(a,a)-1)<1e-10 &&
           std::abs(lumaSsim(a,b)-lumaSsim(b,a))<1e-10;
}

// RGB error in 8-bit output space. This is a comparison, not a perceptual test.
int main(int argc,char **argv) {
    Image a,b;
    if(argc==2&&!std::strcmp(argv[1],"--self-test"))return testSsim()?0:1;
    if(argc!=3||!a.load(argv[1])||!b.load(argv[2])||a.png.width!=b.png.width||a.png.height!=b.png.height)return 2;
    size_t count=a.rgb.size()/3;
    std::array<size_t,256> bins{};
    double sum=0,squares=0;
    size_t over16=0,over64=0,worst=0;
    int maximum=-1;
    for(size_t i=0;i<count;i++){
        int peak=0;
        for(int c=0;c<3;c++){
            int d=std::abs(int(a.rgb[3*i+c])-int(b.rgb[3*i+c]));
            sum+=d;squares+=d*d;peak=std::max(peak,d);
        }
        ++bins[peak];
        over16+=peak>16;
        over64+=peak>64;
        if(peak>maximum){maximum=peak;worst=i;}
    }
    auto percentile=[&](size_t pct) {
        size_t n=0;
        for(size_t i=0;i<bins.size();i++) {
            n+=bins[i];
            if(n*100>=count*pct)return i;
        }
        return size_t(255);
    };
    auto light=brightness(a,b);
    std::printf("%ux%u changed=%zu/%zu within_one=%.4f%% mean_abs=%.6f p99=%zu peak=%zu PSNR=%.3f dB over16=%zu over64=%zu worst=%zu,%zu SSIM_Y=%.7f mean_Y_delta=%+.6f tile16_Y_delta=%+.4f tile=%u,%u mean_abs_Y=%.6f tiles_darker=%u tiles_brighter=%u\n",
        a.png.width,a.png.height,count-bins[0],count,100.*(bins[0]+bins[1])/count,
        sum/(3*count),percentile(99),percentile(100),10*std::log10(255.*255.*3.*count/squares),
        over16,over64,worst%a.png.width,worst/a.png.width,lumaSsim(a,b),
        light.mean,light.peak,light.x,light.y,light.absolute,light.darker,light.brighter);
    return 0;
}
