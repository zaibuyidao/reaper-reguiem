#pragma once
#include "ai_ui.hpp"
#include <algorithm>

namespace media::sound_search {
// Use the same Windows scrollbar as the Explorer sidebars. On SWELL,
// REAPER provides the scroll range and thumb through CoolSB.
struct ScrollBar {
    HWND view{};
    int lines=-1,page{},position{};
#ifndef _WIN32
    int (*uninit)(HWND){};
    int (*set)(HWND,int,LPSCROLLINFO,BOOL){};
    BOOL (*show)(HWND,int,BOOL){};
    bool themed{};
#endif
    void attach(HWND child){
        view=child;
#ifndef _WIN32
        using Init=BOOL(*)(HWND);
        auto init=reinterpret_cast<Init>(hostFunction("InitializeCoolSB"));
        uninit=reinterpret_cast<decltype(uninit)>(hostFunction("UninitializeCoolSB"));
        set=reinterpret_cast<decltype(set)>(hostFunction("CoolSB_SetScrollInfo"));
        show=reinterpret_cast<decltype(show)>(hostFunction("CoolSB_ShowScrollBar"));
        themed=init && uninit && set && show && init(view);
#endif
    }
    void detach(){
#ifndef _WIN32
        if(view && themed)uninit(view);
#endif
        *this={};
    }
    void sync(int total,int visible,int first){
        bool overflow=total>visible;
        bool resized=total!=lines || visible!=page;
        if(!resized && first==position)return;
        lines=total;
        page=visible;
        position=first;
        SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS};
        if(!resized)si.fMask=SIF_POS;
        si.nMax=std::max(0,total-1);
        si.nPage=visible;
        si.nPos=first;
#ifdef _WIN32
        SetScrollInfo(view,SB_VERT,&si,TRUE);
        if(resized)ShowScrollBar(view,SB_VERT,overflow);
#else
        if(themed){
            set(view,SB_VERT,&si,TRUE);
            if(resized)show(view,SB_VERT,overflow);
        }
#endif
    }
};
}
