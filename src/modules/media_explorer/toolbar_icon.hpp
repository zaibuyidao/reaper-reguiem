#pragma once
#include "artwork.hpp"

namespace media {
// One cached image per glyph. Sample in a 20-unit square at the host DPI.
struct ToolbarIcon {
    covers::Image icon;
    int lastInk{},lastBackground{};
    template<class Shape>
    void draw(HDC dc,RECT area,int side,int ink,int background,Shape shape){
        if(side<1)return;
        int left=(area.left+area.right-side)/2,top=(area.top+area.bottom-side)/2;
#ifdef __APPLE__
        int size=side*2; // backing pixels on Retina
#else
        int size=side;
#endif

        if(icon.w!=size || ink!=lastInk || background!=lastBackground){
            lastInk=ink;lastBackground=background;
            icon.w=icon.h=size;
#ifdef _WIN32
            icon.opaque=true;
#endif
            icon.pixels.resize(size*size);
            constexpr int samples=8,n=samples*samples;
            double step=20./(size*samples);
            for(int y=0;y<size;++y)for(int x=0;x<size;++x){
                unsigned hits=0;
                for(int j=0;j<samples;++j)for(int i=0;i<samples;++i){
                    double px=(x*samples+i+.5)*step,py=(y*samples+j+.5)*step;
                    hits+=shape(px,py);
                }
                auto blend=[=](unsigned fg,unsigned bg){return (fg*hits+bg*(n-hits)+n/2)/n;};
                icon.pixels[y*size+x]=0xff000000u|(blend(GetRValue(ink),GetRValue(background))<<16)|
                    (blend(GetGValue(ink),GetGValue(background))<<8)|blend(GetBValue(ink),GetBValue(background));
            }
        }
        covers::paint(dc,icon,{left,top,left+side,top+side});
    }
};
}
