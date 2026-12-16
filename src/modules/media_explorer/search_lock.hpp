#pragma once
#include "toolbar_icon.hpp"
#include <algorithm>
#include <cmath>

namespace media::search_tags {
struct NavigationTheme {
    void* (*entry)(const char*,int){};
    int (*width)(void*){},(*height)(void*){};
    unsigned (*pixel)(void*,int,int){};

    void init(reaper_plugin_info_t* info){
        entry=reinterpret_cast<decltype(entry)>(info->GetFunc("GetIconThemePointerForDPI"));
        width=reinterpret_cast<decltype(width)>(info->GetFunc("LICE__GetWidth"));
        height=reinterpret_cast<decltype(height)>(info->GetFunc("LICE__GetHeight"));
        pixel=reinterpret_cast<decltype(pixel)>(info->GetFunc("LICE_GetPixel"));
    }

    // Each gen_refresh strip has normal, hover and pressed frames. Read
    // the theme on each paint, never retain REAPER's bitmap across paints.
    void colors(int side,int state,int& bg,int& fg) const {
        if(!entry || !width || !height || !pixel)return;
        bool dark=GetRValue(bg)+2*GetGValue(bg)+GetBValue(bg)<512;
        auto ptr=entry(dark?"gen_refresh_dark":"gen_refresh",side*256/20);
        auto bitmap=ptr?*static_cast<void**>(ptr):nullptr;
        if(!bitmap)return;
        int w=width(bitmap)/3,h=height(bitmap);
        if(w<6 || h<6 || w>256 || h>256)return;
        // The two most frequent solid colors exclude antialiased edges.
        // Ignore the outer border, which can differ in the hover frame.
        std::vector<unsigned> solid;
        for(int y=1;y<h-1;++y)for(int x=1;x<w-1;++x){
            auto p=pixel(bitmap,state*w+x,y);
            if((p>>24)==255)solid.push_back(p);
        }
        std::sort(solid.begin(),solid.end());
        int first=0,second=0,base=bg,ink=fg;
        for(auto i=solid.begin();i!=solid.end();){
            auto end=std::upper_bound(i,solid.end(),*i);
            int count=int(end-i),color=RGB((*i>>16)&255,(*i>>8)&255,*i&255);
            if(count>first){
                second=first;ink=base;first=count;base=color;
            }else if(count>second){second=count;ink=color;}
            i=end;
        }
        if(second>=3){bg=base;fg=ink;}
    }
};

// The 20-unit lock drawings in icons/search-*.svg consist of a rounded
// rectangle and a stroked semicircle with two straight legs. Sample those
// primitives directly so SWELL and Win32 don't need an SVG library.
inline bool lockPixel(double x,double y,bool closed){
    double dx=std::max(0.,std::abs(x-(closed?10.:8.))-4.25);
    double dy=std::max(0.,std::abs(y-13.5)-2.75);
    if(dx*dx+dy*dy<=1.75*1.75)return true;

    x-=closed?10.:14.5;
    if(y<6.5){
        double r2=x*x+(y-6.5)*(y-6.5);
        return r2>=2.125*2.125 && r2<=4.375*4.375;
    }
    dx=std::abs(x)-3.25;
    dy=std::max(0.,y-(!closed && x>0?7.:10.));
    return dx*dx+dy*dy<=1.125*1.125;
}

inline bool folderPixel(double x,double y){
    // Rounded 16 x 13 folder with a sloped tab.
    double dx=std::max(0.,std::abs(x-10.)-6.5);
    double top=x<=8.?4.:std::min(6.,x-4.);
    double dy=std::max({0.,top+1.5-y,y-15.5});
    return dx*dx+dy*dy<=2.25;
}
inline bool openFolderPixel(double x,double y){
    // A clear gap separates the tab from the sloping front at toolbar size.
    if(x>=1. && x<=16. && y<=8.5){
        double dx=std::max(0.,std::abs(x-8.5)-6.);
        double top=std::clamp(x-3.,4.,6.);
        double dy=std::max(0.,top+1.5-y);
        if(dx*dx+dy*dy<=2.25)return true;
    }
    if(x>=1. && x<4. && y>8.5 && y<16.5-2.*x)return true;
    // Shear a rounded rectangle to form the open cover.
    double dx=std::max(0.,std::abs(x+.5*(y-13.5)-10.5)-6.25);
    double dy=std::max(0.,std::abs(y-13.5)-2.5);
    return dx*dx+dy*dy<=1.;
}
enum class Icon { unlocked,locked,folder,openFolder,count };
inline void drawIcon(HDC dc,RECT area,Icon glyph,int ink,int background){
    static ToolbarIcon cache[int(Icon::count)];
    int side=std::min(int(area.right),int(area.bottom));
    cache[int(glyph)].draw(dc,area,side,ink,background,[glyph](double x,double y){
        if(glyph==Icon::folder)return folderPixel(x,y);
        if(glyph==Icon::openFolder)return openFolderPixel(x,y);
        return lockPixel(x,y,glyph==Icon::locked);
    });
}
}
