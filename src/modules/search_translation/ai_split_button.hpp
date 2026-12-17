#pragma once
#include "ai_ui.hpp"
#include "input_icons.hpp"
#include "preview_io.hpp"

namespace media::sound_search {
// Two controls share a background. The arrow remains available with an empty selection.
inline void drawSplitButton(HDC dc,RECT r,const char* caption,bool enabled,bool open,
                            bool arrow,bool disabled,bool pressed,bool hot=false){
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
        DrawTextW(dc,audition::decode(caption).c_str(),-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
#else
        DrawText(dc,caption,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
#endif
    }
}
}
