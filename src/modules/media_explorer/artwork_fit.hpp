#pragma once
#include <algorithm>
#include <cmath>

namespace covers {
template<typename Rect>
Rect fit(Rect r,int w,int h) {
    if(w<=0 || h<=0 || r.right<=r.left || r.bottom<=r.top)return {};
    double scale=std::min(double(r.right-r.left)/w,double(r.bottom-r.top)/h);
    int width=std::max(1,int(std::lround(w*scale))),height=std::max(1,int(std::lround(h*scale)));
    r.left+=(r.right-r.left-width)/2;r.top+=(r.bottom-r.top-height)/2;
    r.right=r.left+width;r.bottom=r.top+height;
    return r;
}
template<typename Rect>
Rect fitCell(Rect cell,int w,int h) {
    // Leave exactly one scanline of the native row background between covers.
    --cell.bottom;
    return fit(cell,w,h);
}
}
