#pragma once
#include "toolbar_icon.hpp"
#include <algorithm>
#include <cmath>

namespace media::sound_search::icons {
enum Glyph { refresh,stop,settings,down,up,count };

inline bool pixel(Glyph glyph,double x,double y){
    x-=10;y-=10;
    if(glyph==down || glyph==up){
        if(glyph==up)y=-y;
        x=std::abs(x);
        double t=std::clamp((x-y+2.25)/2,0.,4.5);
        return (x-t)*(x-t)+(y-2.25+t)*(y-2.25+t)<.65;
    }
    auto r2=x*x+y*y;
    if(glyph==refresh){
        // Two arcs with round-ended arrowheads, related by a half turn.
        if(y>0){x=-x;y=-y;}
        double dx=x-std::clamp(x,3.,7.5),dy=y-std::clamp(y,-7.,-2.5);
        return (y<=-1.3 && x<7 && r2>=6.1*6.1 && r2<=7.9*7.9) ||
               dx*dx+(y+2.5)*(y+2.5)<=.81 || (x-7.5)*(x-7.5)+dy*dy<=.81;
    }
    x=std::abs(x);y=std::abs(y);
    if(glyph==stop){
        x=std::max(0.,x-4.5);y=std::max(0.,y-4.5);
        return x*x+y*y<=2.25;
    }
    // Fold into one eighth of the cog to shape the teeth and inner ring.
    double a=std::max(x,y),b=std::min(x,y);
    if(b>a*.41421356){double t=(a+b)*.70710678;b=(a-b)*.70710678;a=t;}
    auto cog=[&](double edge,double tooth,double root){
        return r2<=root*root || (a<edge && b<tooth+(edge-a)*.33 && a+b<edge+tooth-.35);
    };
    return (r2>=1.8*1.8 && r2<=3.4*3.4) || (cog(9,1.6,7.2) && !cog(7.4,.5,5.6));
}
inline void draw(HDC dc,RECT area,Glyph glyph,int ink,int background){
    static ToolbarIcon cache[count];
    int side=std::min(int(area.right-area.left),int(area.bottom-area.top));
    side=(side*3+2)/5;
    cache[glyph].draw(dc,area,side,ink,background,[glyph](double x,double y){return pixel(glyph,x,y);});
}
}
