#pragma once
#include "module.hpp"
#ifdef _WIN32
#include <commctrl.h>
#endif
#include <algorithm>
#include <array>
#include <charconv>
#include <string>

namespace media::sizes {
// Zero follows the host, including changes of theme and screen scale.
inline constexpr int settingCount=4;
using Values=std::array<int,settingCount>;
#ifdef __APPLE__
inline constexpr int minArrow=12;
#else
inline constexpr int minArrow=10;
#endif
inline constexpr Values minimum{16,10,10,minArrow},maximum{64,24,24,24};
inline constexpr const char* keys[]{"FileRowHeight","FileTextSize","SidebarTextSize","TreeArrowSize"};
inline Values saved{},defaults{},draft{};
inline void (*persist)(const char*,const char*,const char*,bool){};
inline bool editing{},updating{};
inline int number(const std::string& s,int i) {
    int v=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),v);
    return r.ec==std::errc{} && r.ptr==s.data()+s.size() && v>=minimum[i] && v<=maximum[i]?v:0;
}
inline void init(const char* (*get)(const char*,const char*),decltype(persist) set) {
    persist=set;
    for(int i=0;i<settingCount;++i) {
        auto v=get?get("Requiem",keys[i]):nullptr;
        saved[i]=v?number(v,i):0;
    }
}
void attach(HWND explorer,HWND list);
void setUcsTree(HWND tree);
void detach();
void apply(const Values&);
void show(HWND owner);
#ifndef __APPLE__
HFONT paintFont();
#endif
#ifdef _WIN32
LRESULT drawSidebar(const NMCUSTOMDRAW& draw,LRESULT result);
#endif

// Each row uses consecutive IDs for minus, value, plus and Use Default.
inline int value(int i){return draft[i]?draft[i]:defaults[i];}
inline void display(HWND dialog,int i){
    updating=true;
    SetDlgItemInt(dialog,1101+10*i,value(i),FALSE);
    updating=false;
}
inline int input(HWND dialog,int i) {
    char text[32]{};
#ifdef _WIN32
    GetDlgItemTextA(dialog,1101+i*10,text,sizeof(text));
#else
    GetDlgItemText(dialog,1101+i*10,text,sizeof(text));
#endif
    return number(text,i);
}
inline void preview(HWND dialog) {
    bool valid=true;
    for(int i=0;i<settingCount;++i) {
        int id=1100+i*10,n=input(dialog,i);
        EnableWindow(GetDlgItem(dialog,id),n>minimum[i]);
        EnableWindow(GetDlgItem(dialog,id+2),n && n<maximum[i]);
        EnableWindow(GetDlgItem(dialog,id+3),!n || draft[i]!=0);
        if(!n)valid=false;
    }
    EnableWindow(GetDlgItem(dialog,IDOK),valid);
    apply(draft);
}
inline INT_PTR CALLBACK dialogProc(HWND h,UINT msg,WPARAM w,LPARAM) {
    if(msg==WM_INITDIALOG) {
        draft=saved;
        for(int i=0;i<settingCount;++i)display(h,i);
        preview(h);
        return TRUE;
    }
    if(msg==WM_CLOSE){EndDialog(h,IDCANCEL);return TRUE;}
    if(msg!=WM_COMMAND || updating)return FALSE;
    int id=LOWORD(w);
    if(id==IDCANCEL || id==IDOK) {
        if(id==IDOK) {
            for(int i=0;i<settingCount;++i) {
                int n=input(h,i);
                if(!n)return TRUE;
                if(n!=value(i))draft[i]=n;
            }
            saved=draft;
            if(persist)for(int i=0;i<settingCount;++i)
                persist("Requiem",keys[i],std::to_string(saved[i]).c_str(),true);
        }
        EndDialog(h,id);
        return TRUE;
    }
    if(id<1100 || id>1100+10*(settingCount-1)+3)return FALSE;
    int i=(id-1100)/10,action=id%10;
    if(action==1) {
        if(HIWORD(w)!=EN_CHANGE)return FALSE;
        int n=input(h,i);
        if(n && n!=value(i))draft[i]=n;
    } else if(action==0 || action==2 || action==3) {
        draft[i]=action==3?0:std::clamp(value(i)+action-1,minimum[i],maximum[i]);
        display(h,i);
    } else return FALSE;
    preview(h);
    return TRUE;
}
}
