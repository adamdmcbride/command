// SPDX-License-Identifier: MIT
// Compare linear rgba32f frames without quantization or independent exposure fitting.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <memory>
#include <vector>
#include <stdexcept>
#include <string>
#include <FLIP.h>
#include <png.h>
using Pixels=std::vector<float>;
static Pixels load(const char *name,size_t count){
    std::ifstream f(name,std::ios::binary|std::ios::ate);
    if(!f.good()||size_t(f.tellg())!=16*count)throw std::runtime_error("Wrong image size");
    Pixels rgba(4*count),rgb(3*count);
    f.seekg(0);
    f.read((char*)rgba.data(),16*count);
    if(!f.good())throw std::runtime_error("Read failure");
    for(size_t i=0;i<count;++i)for(int c=0;c<3;++c){
        float v=rgba[4*i+c];
        if(!std::isfinite(v)||v<0)throw std::runtime_error("Invalid radiance");
        rgb[3*i+c]=v;
    }
    if(*std::max_element(rgb.begin(),rgb.end())<=0)throw std::runtime_error("Empty image");
    return rgb;
}
static Pixels pngLinear(const char *name,int w,int h){
    png_image png{};
    png.version=PNG_IMAGE_VERSION;
    if(!png_image_begin_read_from_file(&png,name))throw std::runtime_error("Cannot read PNG");
    if(png.width!=unsigned(w)||png.height!=unsigned(h)){
        png_image_free(&png);
        throw std::runtime_error("PNG dimensions do not match");
    }
    png.format=PNG_FORMAT_RGB;
    std::vector<unsigned char> bytes(PNG_IMAGE_SIZE(png));
    if(!png_image_finish_read(&png,nullptr,bytes.data(),0,nullptr))throw std::runtime_error("Invalid PNG");
    Pixels rgb(bytes.size());
    std::transform(bytes.begin(),bytes.end(),rgb.begin(),
                   [](unsigned char v){return FLIP::color3::sRGBToLinearRGB(v/255.f);});
    return rgb;
}
// The diagnostic PNGs are derived after scoring. FLIP supplies the map and
// both tonemapped previews use the middle exposure from the same reference.
static void save(const std::string& name,int w,int h,const float *data){
    png_image png{};
    png.version=PNG_IMAGE_VERSION;
    png.width=w;png.height=h;png.format=PNG_FORMAT_RGB;
    std::vector<unsigned char> bytes(PNG_IMAGE_SIZE(png));
    std::transform(data,data+bytes.size(),bytes.begin(),[](float x){
        return static_cast<unsigned char>(std::lround(std::clamp(x,0.f,1.f)*255.f));
    });
    if(!png_image_write_to_file(&png,name.c_str(),0,bytes.data(),0,nullptr))
        throw std::runtime_error("Could not write diagnostic PNG");
}
static void diagnostics(const std::string& prefix,const Pixels& ref,const Pixels& rgb,
                        int w,int h,bool hdr,FLIP::Parameters p,float mean){
    float check=0,*map=nullptr;
    FLIP::evaluate(ref.data(),rgb.data(),w,h,hdr,p,true,true,check,&map);
    std::unique_ptr<float[]> owner(map);
    if(check!=mean)throw std::runtime_error("Nonreproducible FLIP mean");
    save(prefix+"-flip.png",w,h,map);
    if(hdr){
        auto preview=[&](const Pixels& pixels,const std::string& suffix){
            FLIP::image<FLIP::color3> img;
            img.setPixels(pixels.data(),w,h);
            img.expose((p.startExposure+p.stopExposure)*0.5f);
            img.toneMap(p.tonemapper);
            img.clamp();
            img.LinearRGBTosRGB();
            save(prefix+suffix,w,h,reinterpret_cast<const float*>(img.getHostData()));
        };
        preview(ref,"-reference.png");
        preview(rgb,"-candidate.png");
    }
}
int main(int argc,char **argv)try{
    if(argc<5)throw std::runtime_error("flip-score width height [--png] [--maps prefix] reference candidate ...");
    int w=std::stoi(argv[1]),h=std::stoi(argv[2]);
    if(w<1||w>8192||h<1||h>8192)throw std::runtime_error("Invalid dimensions");
    const size_t n=w*h;
    auto score=[&](const Pixels &left,const Pixels &right){
        FLIP::Parameters params;
        float mean=0,*map=nullptr;
        FLIP::evaluate(left.data(),right.data(),w,h,false,params,false,true,mean,&map);
        std::unique_ptr<float[]> owner(map);
        if(!map||!std::isfinite(mean)||!std::all_of(map,map+n,[](float v){return std::isfinite(v);}))
            throw std::runtime_error("Invalid FLIP map");
        return owner;
    };
    if(std::string(argv[3])=="--persistent-png"){
        // Compare every reference against every candidate. Require stability
        // across all within-renderer pairs, including between sessions.
        if(argc<8 || argc%2)
            throw std::runtime_error("Expected at least two reference/candidate pairs");
        for(int i=4;i<argc;++i)for(int j=4;j<i;++j)
            if(std::filesystem::equivalent(argv[i],argv[j]))
                throw std::runtime_error("Repeated input file");
        Pixels least(n,1.f),ref(n,0.f),test(n,0.f);
        for(int i=4;i<argc-1;++i){
            auto a=pngLinear(argv[i],w,h);
            for(int j=i+1;j<argc;++j){
                auto b=pngLinear(argv[j],w,h);
                bool cross=(i%2)!=(j%2);
                auto map=(cross && i%2)?score(b,a):score(a,b);
                auto &target=cross?least:(i%2?test:ref);
                for(size_t k=0;k<n;++k)
                    target[k]=cross?std::min(target[k],map[k]):std::max(target[k],map[k]);
            }
        }
        std::cout<<"x\ty\tpairs\tmin_cross\tmax_ref_repeat\tmax_test_repeat\n"<<std::setprecision(9);
        for(size_t k=0;k<n;++k)
            if(least[k]>=0.10f && std::max(ref[k],test[k])<0.01f)
                std::cout<<k%w<<'\t'<<k/w<<'\t'<<(argc-4)/2<<'\t'<<least[k]<<'\t'<<ref[k]<<'\t'<<test[k]<<'\n';
        return 0;
    }
    const bool coverage=std::string(argv[3])=="--coverage-png";
    if(coverage||std::string(argv[3])=="--repeat-png"){
        if(coverage&&argc!=8)throw std::runtime_error("Coverage needs two complete pairs");
        if(argc!=8 && argc!=10)throw std::runtime_error("Expected reference, candidate and both repeats in the same order, optionally followed by x y");
        auto a=pngLinear(argv[4],w,h),b=pngLinear(argv[5],w,h);
        auto c=pngLinear(argv[6],w,h),d=pngLinear(argv[7],w,h);
        // Find the strongest pixel common to both cross-path maps. Keep
        // the two raw self-comparisons next to it, without noise subtraction.
        auto first=score(a,b),second=score(c,d),ref=score(a,c),test=score(b,d);
        size_t peak=0;
        auto common=[&](size_t i){return std::min(first[i],second[i]);};
        if(coverage){
            // Descriptive bins only. Count repeated differences separately
            // from pixels that also vary when the same renderer runs twice.
            std::cout<<"threshold\tpixels\tfirst\tsecond\tref_repeat\ttest_repeat\tboth\tboth_quiet_repeats\n";
            for(float threshold:{0.02f,0.05f,0.10f,0.20f}){
                size_t l=0,r=0,x=0,y=0,both=0,quiet=0;
                for(size_t i=0;i<n;++i){
                    l+=first[i]>=threshold; r+=second[i]>=threshold;
                    x+=ref[i]>=threshold; y+=test[i]>=threshold;
                    if(common(i)>=threshold){
                        ++both;
                        quiet+=std::max(ref[i],test[i])<0.01f;
                    }
                }
                std::cout<<threshold<<'\t'<<n<<'\t'<<l<<'\t'<<r<<'\t'<<x<<'\t'<<y
                         <<'\t'<<both<<'\t'<<quiet<<'\n';
            }
            return 0;
        }
        if(argc==10){
            // Recheck a previously identified pixel in an independent capture.
            int x=std::stoi(argv[8]),y=std::stoi(argv[9]);
            if(x<0||x>=w||y<0||y>=h)throw std::runtime_error("Pixel outside image");
            peak=size_t(y)*w+x;
        }else{
            for(size_t i=1;i<n;i++)if(common(i)>common(peak))peak=i;
        }
        std::cout<<"x\ty\tfirst\tsecond\treference_repeat\tcandidate_repeat\n"
                 <<std::setprecision(9)<<peak%w<<'\t'<<peak/w<<'\t'<<first[peak]<<'\t'
                 <<second[peak]<<'\t'<<ref[peak]<<'\t'<<test[peak]<<'\n';
        return 0;
    }
    if(std::string(argv[3])=="--tail"){
        if(argc!=9)throw std::runtime_error("flip-score width height --tail prefix.rgba prefix_spp full.rgba full_spp out.rgba");
        // Each file is a cumulative linear mean. Remove all of the shared batches
        // before calculating any exposure or perceptual difference.
        const int prefix=std::stoi(argv[5]),full=std::stoi(argv[7]);
        if(prefix<=0||prefix>=full)throw std::runtime_error("Bad sample range");
        auto first=load(argv[4],n),last=load(argv[6],n);
        Pixels tail(4*n);
        for(size_t i=0;i<n;++i)for(int c=0;c<3;++c){
            const size_t j=3*i+c;
            double v=(double(last[j])*full-double(first[j])*prefix)/(full-prefix);
            if(!std::isfinite(float(v))||v < -1e-6)throw std::runtime_error("Inconsistent means");
            tail[4*i+c]=float(std::max(v,0.0));
        }
        std::ofstream output(argv[8],std::ios::binary);
        output.write(reinterpret_cast<const char*>(tail.data()),16*n);
        output.close();
        if(!output)throw std::runtime_error("Write failure");
        return 0;
    }
    const bool hdr=std::string(argv[3])!="--png";
    int first=hdr?3:4;
    const bool maps=std::string(argv[first])=="--maps";
    if(maps){
        first+=2;
        if(argc!=first+2)throw std::runtime_error("--maps needs an output prefix and one image pair");
    }
    if(argc<=first+1)throw std::runtime_error("Missing image pair");
    auto readImage=[&](int i){return hdr?load(argv[i],n):pngLinear(argv[i],w,h);};
    auto ref=readImage(first);
    std::cout<<"reference\timage\tmean\tp95\tp99\tmax\trmse\tppd\tstartEV\tstopEV\texposures\tp999\tpeak_x\tpeak_y\n";
    FLIP::Parameters params;
    for(int i=first+1;i<argc;++i){
        auto rgb=readImage(i);
        float mean=0,*map=nullptr;
        FLIP::evaluate(ref.data(),rgb.data(),w,h,hdr,params,false,true,mean,&map);
        std::unique_ptr<float[]> owner(map);
        if(!std::isfinite(mean)||!std::all_of(map,map+n,[](float v){return std::isfinite(v);}))
            throw std::runtime_error("Invalid FLIP");
        if(maps)diagnostics(argv[first-1],ref,rgb,w,h,hdr,params,mean);
        const auto peak=std::max_element(map,map+n)-map;
        std::sort(map,map+n);
        double error=0;
        for(size_t j=0;j<rgb.size();++j){double d=ref[j]-rgb[j];error+=d*d;}
        std::cout<<std::setprecision(9)<<argv[first]<<'\t'<<argv[i]<<'\t'<<mean<<'\t'<<map[(95*n-1)/100]<<'\t'
                 <<map[(99*n-1)/100]<<'\t'<<map[n-1]<<'\t'<<std::sqrt(error/rgb.size())<<'\t'
                 <<params.PPD;
        if(hdr)std::cout<<'\t'<<params.startExposure<<'\t'<<params.stopExposure<<'\t'<<params.numExposures;
        else std::cout<<"\t-\t-\t-";
        std::cout<<'\t'<<map[(999*n-1)/1000]<<'\t'<<(peak%w)<<'\t'<<(peak/w)<<std::endl;
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
