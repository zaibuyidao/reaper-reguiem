#pragma once
#include "choice_view.hpp"
#include "ai_split_button.hpp"

namespace media::sound_search::split {
inline bool open{};
#ifdef REQUIEM_ENABLE_SIMILARITY
constexpr bool enabled=true;
#else
constexpr bool enabled=false;
#endif

inline void draw(HDC dc,RECT r,bool arrow,bool disabled,bool pressed,bool hot){
    drawSplitButton(dc,r,"Search",enabled,open,arrow,disabled,pressed,hot);
}

enum Destination { explorer=741,similarity };

inline int choose(HWND parent,HWND arrow,bool similar){
    if(open || !enabled || !arrow)return 0;
    auto menu=CreatePopupMenu();
    if(!menu)return 0;
    RECT anchor{};GetWindowRect(arrow,&anchor);
    int gap=std::max(2,int(anchor.bottom-anchor.top)/8);
    // Let REAPER and the platform supply the normal menu metrics, checks and colors.
    for(auto id:{explorer,similarity}){
        int state=MF_STRING|(((id==similarity)==similar)?MF_CHECKED:0);
#ifdef _WIN32
        AppendMenuW(menu,state,id,id==explorer?L"Media Explorer":L"Similarity");
#else
        InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|state,id,
                   id==explorer?"Media Explorer":"Similarity");
#endif
    }
    open=true;
    InvalidateRect(arrow,nullptr,FALSE);
    int flags=TPM_RETURNCMD|TPM_RIGHTALIGN|TPM_BOTTOMALIGN;
#ifdef _WIN32
    UpdateWindow(arrow);
    TPMPARAMS params{sizeof(params),anchor};
    int selected=TrackPopupMenuEx(menu,flags,anchor.right,anchor.top-gap,parent,&params);
#else
    int selected=TrackPopupMenu(menu,flags,anchor.right,anchor.top-gap,0,parent,nullptr);
#endif
    DestroyMenu(menu);
    open=false;
    if(IsWindow(arrow))InvalidateRect(arrow,nullptr,FALSE);
    return selected;
}
}
