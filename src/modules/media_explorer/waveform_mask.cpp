#include "waveform_mask.hpp"
#include "reaper_plugin.h"
#include <array>

class LICE_IBitmap;

namespace requiem {
namespace {
LICE_IBitmap* (*createBitmap)(int,int,int){};
void (*destroyBitmap)(LICE_IBitmap*){};
void* (*getBits)(LICE_IBitmap*){};
int (*getRowSpan)(LICE_IBitmap*){};
bool (*isFlipped)(LICE_IBitmap*){};
void* (*getPeaksBitmap)(PCM_source_peaktransfer_t*,double,int,int,LICE_IBitmap*){};
}

void WaveformMask::init(void* (*get)(const char*)){
    createBitmap=reinterpret_cast<decltype(createBitmap)>(get("LICE_CreateBitmap"));
    destroyBitmap=reinterpret_cast<decltype(destroyBitmap)>(get("LICE__Destroy"));
    getBits=reinterpret_cast<decltype(getBits)>(get("LICE__GetBits"));
    getRowSpan=reinterpret_cast<decltype(getRowSpan)>(get("LICE__GetRowSpan"));
    isFlipped=reinterpret_cast<decltype(isFlipped)>(get("LICE__IsFlipped"));
    getPeaksBitmap=reinterpret_cast<decltype(getPeaksBitmap)>(get("GetPeaksBitmap"));
}

WaveformMask WaveformMask::render(const Waveform& wave,int w,int h){
    if(!getPeaksBitmap || !createBitmap || !destroyBitmap || !getBits || !getRowSpan || !isFlipped ||
       wave.bins.empty() || w<1 || h<5 || w>8192 || h>512)return {};

    // Append two reference swatches outside the visible area. Repeat the last
    // real peak first so interpolation at the right edge cannot see the swatches.
    const int width=w+7,quiet=w+2,loud=w+5;
    std::vector<ReaSample> samples(2*width);
    PCM_source_peaktransfer_t peaks{};
    peaks.peakrate=wave.seconds>0?w/wave.seconds:1.;
    peaks.nchpeaks=1;
    peaks.numpeak_points=peaks.peaks_out=width;
    peaks.peaks=samples.data();
    peaks.peaks_minvals=samples.data()+width;
    peaks.peaks_minvals_used=1;
    for(int x=0;x<=w;++x){
        auto bin=peakRange(wave,std::min(x,w-1),w);
        peaks.peaks[x]=bin.high;
        peaks.peaks_minvals[x]=bin.low;
    }
    for(int x=loud-1;x<width;++x){
        peaks.peaks[x]=1;
        peaks.peaks_minvals[x]=-1;
    }

    std::unique_ptr<LICE_IBitmap,decltype(destroyBitmap)> image(createBitmap(0,width,h),destroyBitmap);
    if(!image || !getPeaksBitmap(&peaks,1.,width,h,image.get()))return {};
    const auto* bits=static_cast<const uint32_t*>(getBits(image.get()));
    const int stride=getRowSpan(image.get());
    if(!bits || stride<width)return {};
    const bool flipped=isFlipped(image.get());
    auto row=[&](int y){return bits+(flipped?h-1-y:y)*stride;};

    // REAPER draws in the preview theme. Read coverage from the channel with
    // the most contrast, without assuming a pixel byte order or alpha polarity.
    const auto paper=row(0)[quiet],ink=row(h/2)[loud];
    int shift=0,base=0,delta=0;
    for(int bit=24;bit>=0;bit-=8){
        int a=(paper>>bit)&255,b=(ink>>bit)&255;
        if(std::abs(b-a)>std::abs(delta)){shift=bit;base=a;delta=b-a;}
    }
    if(!delta)return {};
    std::array<uint8_t,256> coverage;
    for(int i=0;i<256;++i)coverage[i]=uint8_t(std::clamp((i-base)*255/delta,0,255));
    WaveformMask result;
    result.width=w;
    result.height=h;
    result.alpha.resize(size_t(w)*h);
    for(int y=0;y<h;++y){
        const auto* src=row(y);
        auto* dest=result.alpha.data()+size_t(y)*w;
        for(int x=0;x<w;++x)dest[x]=coverage[(src[x]>>shift)&255];
        if(coverage[(src[quiet]>>shift)&255])
            result.axisRadius=std::max(result.axisRadius,std::abs(y-h/2));
    }
    return result;
}
}
