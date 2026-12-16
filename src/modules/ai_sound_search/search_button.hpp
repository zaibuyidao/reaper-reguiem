#pragma once
#include "choice_view.hpp"
#include "input_icons.hpp"

namespace media::sound_search::split {
inline bool open{};
#ifdef REQUIEM_ENABLE_SIMILARITY
constexpr bool enabled=true;
#else
constexpr bool enabled=false;
#endif

// Two controls share a background. The arrow remains available with an empty selection.
inline void draw(HDC dc,RECT r,bool arrow,bool disabled,bool pressed,bool hot){
    int h=r.bottom-r.top;
    int base=chips::button(),ink=chips::buttonText();
    int face=pressed || (arrow && open)?chips::mix(base,chips::foreground(),13):
             hot?chips::mix(base,ink,9):base;
    auto fill=CreateSolidBrush(face);
    auto pen=CreatePen(PS_SOLID,1,face);
    auto prevBrush=SelectObject(dc,fill),prevPen=SelectObject(dc,pen);
    int d=std::max(4,h/3);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,d,d);
    SelectObject(dc,prevPen);SelectObject(dc,prevBrush);
    DeleteObject(pen);
    if(enabled){
        RECT join=r;
        if(arrow)join.right=join.left+d;
        else join.left=join.right-d;
        FillRect(dc,&join,fill);
    }
    DeleteObject(fill);
    if(arrow){
        auto divider=CreateSolidBrush(chips::mix(face,ink,48));
        RECT line{r.left,r.top+h/4,r.left+std::max(1,h/24),r.bottom-h/4};
        FillRect(dc,&line,divider);
        DeleteObject(divider);
        icons::draw(dc,r,open?icons::up:icons::down,ink,face);
    }else{
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,disabled?chips::mix(face,ink,46):ink);
#ifdef _WIN32
        DrawTextW(dc,L"Search",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
#else
        DrawText(dc,"Search",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
#endif
    }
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
