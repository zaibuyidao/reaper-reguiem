#pragma once
#include "reaper_plugin.h"
#include <algorithm>

namespace media {
// SWELL sends the pointer's client y coordinate, including the top
// padding, and stores the first visible row in the menu window.
inline int menuRow(HWND h,HMENU menu,int y){
    int pad=std::max(1,(4*SWELL_GetScaling256()+128)/256);
    RECT r{};
    auto dc=GetDC(h);
    int height=DrawText(dc,"M",1,&r,DT_CALCRECT|DT_SINGLELINE)+pad;
    ReleaseDC(h,dc);
    y-=pad;
    for(int i=std::max(0,int(GetWindowLong(h,0)));i<GetMenuItemCount(menu);++i){
        MENUITEMINFO info{};info.cbSize=sizeof(info);info.fMask=MIIM_TYPE;
        if(!GetMenuItemInfo(menu,i,TRUE,&info))break;
        y-=(info.fType&MFT_SEPARATOR)?2*pad:height;
        if(y<0)return i;
    }
    return -1;
}
}
