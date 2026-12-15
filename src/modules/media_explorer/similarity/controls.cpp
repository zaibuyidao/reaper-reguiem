#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "preview_io.hpp"
#include "sidebar.hpp"
#include "silence.hpp"

namespace media::similarity {
namespace {
enum Control { Add=0x72e0, Clear, Scope, Top, Match, Search, Setup, Description, TextSearch };
constexpr int limits[]={50,100,200,500};
struct Controls {
    HWND add{},clear{},scope{},top{},match{},search{},setup{},description{},textSearch{};
    Scopes choices;
    int width=-1,height{},bar{},dark=-1;
    bool multi{},busy{},retry{};
} controls;

HWND child(int id,const char* text=nullptr){
#ifdef _WIN32
    const bool edit=id==Description;
    auto h=CreateWindowExW(edit?WS_EX_CLIENTEDGE:0,edit?L"Edit":text?L"Button":L"ComboBox",
        text?audition::decode(text).c_str():L"",
        WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|(edit?ES_AUTOHSCROLL:text?0:WS_VSCROLL|CBS_DROPDOWNLIST),
        0,0,1,1,pane.window,HMENU(INT_PTR(id)),nullptr,nullptr);
    auto font=SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0);
    SendMessage(h,WM_SETFONT,font?font:LRESULT(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
    return h;
#else
    if(id==Description)return SWELL_MakeEditField(id,0,0,80,24,0);
    if(text)return SWELL_MakeButton(0,text,id,0,0,80,24,0);
    return SWELL_MakeCombo(id,0,0,80,24,CBS_DROPDOWNLIST);
#endif
}
void submitText(){
    if(!pane.window)return;
    auto edit=controls.description;
#ifdef _WIN32
    wchar_t text[1024]{};
    GetWindowTextW(edit,text,1024);
    auto value=silence::utf8(text);
#else
    char text[4096]{};
    GetWindowText(edit,text,sizeof(text));
    std::string value=text;
#endif
    // One line in the worker protocol. Never treat a pasted tab as a field.
    for(auto& c:value)if(c=='\t' || c=='\r' || c=='\n')c=' ';
    auto first=value.find_first_not_of(' ');
    if(first==value.npos){
        SetFocus(edit);
        return;
    }
    pane.prompt=value.substr(first,value.find_last_not_of(' ')-first+1);
    for(auto& ref:pane.refs)ref.selected=false;
    pane.search();
}
void appendChoice(HWND box,const std::string& text){
#ifdef _WIN32
    SendMessageW(box,CB_ADDSTRING,0,LPARAM(audition::decode(text.c_str()).c_str()));
#else
    SendMessage(box,CB_ADDSTRING,0,LPARAM(text.c_str()));
#endif
}
// Keep the full title and database path in choices. Only the native combo's
// visible strings depend on how much room the current sidebar leaves.
std::string fitTitle(HDC dc,const std::string& title,int width){
    auto fits=[&](const std::string& value){
        RECT r{};
        int flags=DT_SINGLELINE|DT_CALCRECT|DT_NOPREFIX;
#ifdef _WIN32
        DrawTextW(dc,audition::decode(value.c_str()).c_str(),-1,&r,flags);
#else
        DrawText(dc,value.c_str(),-1,&r,flags);
#endif
        return r.right<=width;
    };
    if(!dc || fits(title))return title;
    size_t lo=0,hi=title.size();
    while(hi>lo+1){
        size_t mid=(lo+hi)/2,n=mid;
        while(n && (title[n]&0xc0)==0x80)--n;
        if(fits(title.substr(0,n)+"..."))lo=mid;
        else hi=mid;
    }
    while(lo && (title[lo]&0xc0)==0x80)--lo;
    return title.substr(0,lo)+"...";
}
void populateScopes(){
    auto& c=controls;
    RECT r{};GetClientRect(c.scope,&r);
    int width=int(r.right)-pane.bar-6;
    auto dc=GetDC(c.scope);
#ifdef _WIN32
    COMBOBOXINFO info{};info.cbSize=sizeof(info);
    if(GetComboBoxInfo(c.scope,&info))width=info.rcItem.right-info.rcItem.left-4;
    auto font=SendMessage(c.scope,WM_GETFONT,0,0);
    auto old=dc && font?SelectObject(dc,HFONT(font)):nullptr;
#endif
    SendMessage(c.scope,CB_RESETCONTENT,0,0);
    int active=0;
    for(int i=0;i<int(c.choices.size());++i){
        appendChoice(c.scope,fitTitle(dc,c.choices[i].second,width));
        if(c.choices[i].first==pane.scope)active=i;
    }
#ifdef _WIN32
    if(old)SelectObject(dc,old);
#endif
    if(dc)ReleaseDC(c.scope,dc);
    pane.scope=c.choices[active].first;
    SendMessage(c.scope,CB_SETCURSEL,active,0);
}
void refreshScopes(){
    auto& c=controls;
    auto choices=databaseChoices();
    if(choices==c.choices)return;
    c.choices=std::move(choices);
    populateScopes();
}
}
void clearPrompt(){
    pane.prompt.clear();
    if(!pane.window)return;
#ifdef _WIN32
    SetWindowTextW(controls.description,L"");
#else
    SetWindowText(controls.description,"");
#endif
}
void createControls(){
#ifndef _WIN32
    SWELL_MakeSetCurParms(1,1,0,0,pane.window,false,false);
#endif
    auto& c=controls;
    c={};
    c.add=child(Add,"Add audio...");
    c.clear=child(Clear,"Clear");
    c.scope=child(Scope);
    c.top=child(Top);
    c.match=child(Match);
    c.search=child(Search,"Search");
    c.setup=child(Setup,"Setup");
    c.description=child(Description,pane.prompt.c_str());
    c.textSearch=child(TextSearch,"Text search");
#ifdef _WIN32
    SendMessageW(c.description,EM_SETLIMITTEXT,1023,0);
    SendMessageW(c.description,EM_SETCUEBANNER,FALSE,LPARAM(L"Describe a sound in English"));
#else
    SetWindowText(c.description,pane.prompt.c_str());
    sidebar::watchSearchEdit(c.description,submitText);
#endif
    c.choices=databaseChoices();
    for(int i=0;i<4;++i){
        appendChoice(c.top,"Top "+std::to_string(limits[i]));
        if(pane.limit==limits[i])SendMessage(c.top,CB_SETCURSEL,i,0);
    }
    appendChoice(c.match,"Match any");
    appendChoice(c.match,"Match all");
    SendMessage(c.match,CB_SETCURSEL,pane.matchAll,0);
}
void syncControls(){
    if(!pane.window)return;
    auto& c=controls;
    Metrics m(pane.window);
    int b=m.b,w=m.w;
    bool multi=pane.selected()>1,retry=m.retry(),busy=pane.worker.busy;
#ifdef _WIN32
    auto bg=TreeView_GetBkColor(GetDlgItem(pane.owner,1000));
    int dark=GetGValue(bg==CLR_NONE?GetSysColor(COLOR_WINDOW):bg)<128;
    if(c.dark!=dark){
        c.dark=dark;
        for(auto item:{c.add,c.clear,c.search,c.setup,c.description,c.textSearch})
            SetWindowTheme(item,dark?L"DarkMode_Explorer":L"Explorer",nullptr);
        for(auto item:{c.scope,c.top,c.match})
            SetWindowTheme(item,dark?L"DarkMode_CFD":L"Explorer",nullptr);
        InvalidateRect(pane.window,nullptr,FALSE);
    }
    if(b!=c.bar){
        for(auto box:{c.scope,c.top,c.match})SendMessage(box,CB_SETITEMHEIGHT,WPARAM(-1),b-6);
    }
#endif
    if(c.width==w && c.height==m.h && c.bar==b && c.multi==multi && c.busy==busy && c.retry==retry)return;
    if(busy!=c.busy){
#ifdef _WIN32
        SetWindowTextW(c.setup,busy?L"Cancel":L"Setup");
#else
        SetWindowText(c.setup,busy?"Cancel":"Setup");
#endif
    }
    bool resized=c.width!=w || c.bar!=b;
    c.width=w;c.height=m.h;c.bar=b;c.multi=multi;c.busy=busy;c.retry=retry;
    auto place=[b](HWND h,int left,int top,int right,bool combo=false){
        if(right<=left){ShowWindow(h,SW_HIDE);return;}
        int height=b;
#ifdef _WIN32
        // The themed button has a one-pixel outer margin on both sides.
        if(combo){++top;height=b*12;}
        else if(h!=controls.description){--left;++right;}
#endif
        SetWindowPos(h,nullptr,left,top,right-left,height,SWP_NOACTIVATE|SWP_NOZORDER);
        ShowWindow(h,SW_SHOWNA);
    };
    constexpr int left=3,gap=4;
    int end=m.divider-gap;
    // Put any odd pixel in the gap so both controls have equal width.
    int half=std::max(0,(end-left-gap)/2);
    place(c.add,left,3,multi?left+half:end);
    place(c.match,multi?end-half:end,3,end,true);
    place(c.clear,m.divider,3,w-3);
    place(c.scope,left,b+6,end,true);
    place(c.top,m.divider,b+6,w-3,true);
    place(c.description,left,2*b+9,end);
    place(c.textSearch,m.divider,2*b+9,w-3);
    if(resized)populateScopes();
    place(c.search,3,m.footer+3,retry?std::min(3*b+3,m.divider-3):0);
    place(c.setup,m.divider,m.footer+3,w-3);
}
void chooseDatabase(){
    SetFocus(controls.scope);
#ifdef _WIN32
    SendMessage(controls.scope,CB_SHOWDROPDOWN,TRUE,0);
#endif
}
void controlCommand(WPARAM w){
    auto& c=controls;
    int id=LOWORD(w),event=HIWORD(w);
    if(id==Description){
#ifdef _WIN32
        if(event==EN_SETFOCUS)sidebar::watchSearchEdit(c.description,submitText);
        else if(event==EN_KILLFOCUS)sidebar::watchSearchEdit(nullptr);
#endif
        return;
    }
    if(id==Scope && event==CBN_DROPDOWN){refreshScopes();return;}
    if(event==CBN_SELCHANGE){
        HWND box=id==Scope?c.scope:id==Top?c.top:c.match;
        int i=int(SendMessage(box,CB_GETCURSEL,0,0));
        if(i<0)return;
        if(id==Scope && i<int(c.choices.size())){
            if(pane.scope==c.choices[i].first)return;
            pane.scope=c.choices[i].first;
        }else if(id==Top && i<4)pane.setLimit(limits[i]);
        else if(id==Match)pane.matchAll=i==1;
        else return;
        if(pane.selected() || !pane.prompt.empty())pane.search();
    }else if(!event){
        if(id==Add)addFiles();
        else if(id==Clear)pane.remove(-1);
        else if(id==Search)pane.search();
        else if(id==TextSearch)submitText();
        else if(id==Setup){
            if(pane.worker.busy)command(pane.owner,cancelJob);
            else pane.setupMenu();
        }
    }
}
}
