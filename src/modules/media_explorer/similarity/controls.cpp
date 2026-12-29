#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "preview_io.hpp"
#include "sidebar.hpp"
#include "search_translation.hpp"
#include "ai_sound_search.hpp"
#include "silence.hpp"

namespace media::similarity {
namespace {
constexpr auto field=translate::Field::similarity;
enum Control { Add=0x72e0, Clear, Scope, Top, Match, Search, Setup, Description, TextSearch, Combine, Balance };
constexpr int limits[]={50,100,200,500};
struct Controls {
    HWND add{},clear{},scope{},top{},match{},search{},setup{},description{},textSearch{},combine{},balance{};
    Scopes choices;
    std::string suppliedText;
    int width=-1,height{},bar{},dark=-1;
    bool multi{},busy{},retry{},combined{};
} controls;

HWND child(int id,const char* text=nullptr){
#ifdef _WIN32
    if(id==Balance){
        auto fader=CreateWindowExW(0,L"REAPERhfader",L"",WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP,
            0,0,120,24,pane.window,HMENU(INT_PTR(id)),nullptr,nullptr);
        if(fader)return fader;
    }
    const bool edit=id==Description;
    auto cls=edit?L"Edit":id==Balance?TRACKBAR_CLASSW:text?L"Button":L"ComboBox";
    DWORD style=edit?ES_AUTOHSCROLL:id==Combine?BS_AUTOCHECKBOX:id==Balance?TBS_NOTICKS:
                text?BS_PUSHBUTTON:WS_VSCROLL|CBS_DROPDOWNLIST;
    auto h=CreateWindowExW(edit?WS_EX_CLIENTEDGE:0,cls,
        text?audition::decode(text).c_str():L"",
        WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|style,
        0,0,1,1,pane.window,HMENU(INT_PTR(id)),nullptr,nullptr);
    auto font=SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0);
    SendMessage(h,WM_SETFONT,font?font:LRESULT(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
    return h;
#else
    if(id==Combine)return SWELL_MakeCheckBox(text,id,0,0,180,24,BS_AUTOCHECKBOX);
    if(id==Balance){
        auto fader=SWELL_MakeControl("",id,"REAPERhfader",0,0,0,120,24,0);
        return fader?fader:SWELL_MakeControl("",id,"msctls_trackbar32",0,0,0,120,24,0);
    }
    if(id==Description)return SWELL_MakeEditField(id,0,0,80,24,0);
    if(text)return SWELL_MakeButton(0,text,id,0,0,80,24,0);
    return SWELL_MakeCombo(id,0,0,80,24,CBS_DROPDOWNLIST);
#endif
}
std::string description(){
    auto edit=controls.description;
#ifdef _WIN32
    wchar_t text[1024]{};
    GetWindowTextW(edit,text,1024);
    return silence::utf8(text);
#else
    char text[4096]{};
    GetWindowText(edit,text,sizeof(text));
    return text;
#endif
}
void submitText(bool userInput){
    translate::cancel(field);
    if(!pane.window)return;
    auto value=description();
    // One line in the worker protocol. Never treat a pasted tab as a field.
    for(auto& c:value)if(c=='\t' || c=='\r' || c=='\n')c=' ';
    auto first=value.find_first_not_of(' ');
    if(first==value.npos){
        SetFocus(controls.description);
        return;
    }
    if(pane.combine && !pane.selected()){
        pane.message="Select reference audio";
        pane.redraw();
        return;
    }
    value=value.substr(first,value.find_last_not_of(' ')-first+1);
    // Translations, clicked suggestions and previous rewrites already have their final wording.
    if(userInput && value!=controls.suppliedText &&
       translate::polishSimilarity(pane.owner,controls.description,value))return;
    pane.prompt=std::move(value);
    if(!pane.combine)for(auto& ref:pane.refs)ref.selected=false;
    pane.search();
}
void enterText(){
    if(sound_search::fromEdit(true))return;
    bool appendText{};
    if(pane.window && translate::shortcut(appendText))
        translate::start(field,pane.owner,controls.description,description(),appendText);
    else submitText(true);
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
static bool setDescription(const std::string& value){
    auto wide=audition::decode(value.c_str());
    if(wide.empty() || wide.size()>1023 || value.size()>=4096)return false;
#ifdef _WIN32
    SetWindowTextW(controls.description,wide.c_str());
#else
    SetWindowText(controls.description,value.c_str());
#endif
    controls.suppliedText=value;
    submitText(false);
    return true;
}
void checkTranslation(){
    auto value=translate::poll(field);
    if(pane.window && !value.empty() && !setDescription(value))translate::tooLong(field);
}
#ifdef REQUIEM_ENABLE_AI_TOOLS
HWND descriptionBox(){return pane.window?controls.description:nullptr;}
std::string descriptionText(){return descriptionBox()?description():std::string{};}
const char* searchDescription(const std::string& text){
    sidebar::showSimilarity();
    if(!descriptionBox() || !IsWindowVisible(controls.description))return "Open the Similarity tab in the sidebar first.";
    if(!setDescription(text))return "The description is too long. Select fewer keywords.";
    if(pane.combine && !pane.selected())return "Select reference audio or turn off Combine audio and text.";
    return nullptr;
}
#endif
void clearPrompt(){
    translate::cancel(field);
    controls.suppliedText.clear();
    pane.prompt.clear();
    pane.restoredDraft.reset();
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
    c.search=child(Search,"Audio search");
    c.setup=child(Setup,"Setup");
    const auto& initial=pane.restoredDraft?*pane.restoredDraft:pane.prompt;
    c.description=child(Description,initial.c_str());
    c.textSearch=child(TextSearch,pane.combine?"Search both":"Text search");
    c.combine=child(Combine,"Combine audio and text");
    c.balance=child(Balance);
    c.combined=pane.combine;
    CheckDlgButton(pane.window,Combine,pane.combine?BST_CHECKED:BST_UNCHECKED);
    SendMessage(c.balance,TBM_SETRANGE,TRUE,MAKELONG(0,100));
    SendMessage(c.balance,TBM_SETTIC,0,50);
    SendMessage(c.balance,TBM_SETPOS,TRUE,pane.textWeight);
#ifdef _WIN32
    SendMessageW(c.description,EM_SETLIMITTEXT,1023,0);
    SendMessageW(c.description,EM_SETCUEBANNER,FALSE,LPARAM(L"Describe a sound in English"));
#else
    SetWindowText(c.description,initial.c_str());
    sidebar::watchSearchEdit(c.description,enterText);
#endif
    pane.restoredDraft.reset();
    c.choices=databaseChoices();
    for(int i=0;i<4;++i){
        appendChoice(c.top,"Top "+std::to_string(limits[i]));
        if(pane.limit==limits[i])SendMessage(c.top,CB_SETCURSEL,i,0);
    }
    appendChoice(c.match,"Match any");
    appendChoice(c.match,"Match all");
    SendMessage(c.match,CB_SETCURSEL,pane.matchAll,0);
}
std::string draftText(){
    if(pane.window && IsWindow(controls.description))return description();
    return pane.restoredDraft?*pane.restoredDraft:pane.prompt;
}
void restoreControls(const std::string& draft){
    if(!pane.window){pane.restoredDraft=draft;return;}
    auto& c=controls;
    c.suppliedText.clear();
#ifdef _WIN32
    SetWindowTextW(c.description,audition::decode(draft.c_str()).c_str());
#else
    SetWindowText(c.description,draft.c_str());
#endif
    CheckDlgButton(pane.window,Combine,pane.combine?BST_CHECKED:BST_UNCHECKED);
    SendMessage(c.balance,TBM_SETPOS,TRUE,pane.textWeight);
    for(int i=0;i<4;++i)if(pane.limit==limits[i])SendMessage(c.top,CB_SETCURSEL,i,0);
    SendMessage(c.match,CB_SETCURSEL,pane.matchAll,0);
    c.choices=databaseChoices();
    c.width=-1;
    pane.redraw();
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
        for(auto item:{c.add,c.clear,c.search,c.setup,c.textSearch,c.combine})
            SetWindowTheme(item,dark?L"DarkMode_Explorer":L"Explorer",nullptr);
        for(auto item:{c.scope,c.top,c.match})
            SetWindowTheme(item,dark?L"DarkMode_CFD":L"Explorer",nullptr);
        InvalidateRect(pane.window,nullptr,FALSE);
    }
    if(b!=c.bar){
        for(auto box:{c.scope,c.top,c.match})SendMessage(box,CB_SETITEMHEIGHT,WPARAM(-1),b-6);
    }
#endif
    if(c.width==w && c.height==m.h && c.bar==b && c.multi==multi && c.busy==busy && c.retry==retry && c.combined==pane.combine)return;
    if(c.combined!=pane.combine){
        c.combined=pane.combine;
#ifdef _WIN32
        SetWindowTextW(c.textSearch,pane.combine?L"Search both":L"Text search");
#else
        SetWindowText(c.textSearch,pane.combine?"Search both":"Text search");
#endif
    }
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
        if(h==controls.combine){
            // The native focus rectangle fills the checkbox below its top margin.
            SIZE ideal{};
            if(Button_GetIdealSize(h,&ideal) && ideal.cy>0){
                height=std::min(b,int(ideal.cy)+1);
                top+=(b-height+1)/2;
            }
        }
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
    place(c.combine,left,3*b+12,w-3);
    int side=m.weightLabelWidth()+4;
    place(c.balance,side,m.sliderTop(),pane.combine?w-side:0);
    if(resized)populateScopes();
    place(c.search,3,m.footer+3,retry?m.audioSearchRight():0);
    place(c.setup,m.divider,m.footer+3,w-3);
}
void chooseDatabase(){
    SetFocus(controls.scope);
#ifdef _WIN32
    SendMessage(controls.scope,CB_SHOWDROPDOWN,TRUE,0);
#endif
}
void weightChanged(){
    if(!pane.combine || !controls.balance)return;
    int weight=std::clamp(int(SendMessage(controls.balance,TBM_GETPOS,0,0)),0,100);
    if(weight==pane.textWeight)return;
    pane.textWeight=weight;
    Metrics m(pane.window);
    RECT band{0,m.sliderTop(),m.w,m.sliderTop()+m.b};
    InvalidateRect(pane.window,&band,FALSE);
    if(!pane.prompt.empty() && pane.selected() && (results::active() || pane.worker.busy))
        pane.reweightAt=std::chrono::steady_clock::now()+std::chrono::milliseconds(300);
}
void controlCommand(WPARAM w){
    auto& c=controls;
    int id=LOWORD(w),event=HIWORD(w);
    if(id==Balance){weightChanged();return;}
    if(id==Combine && !event){
        translate::cancel(field);
        bool enabled=IsDlgButtonChecked(pane.window,Combine)==BST_CHECKED;
        if(pane.combine==enabled)return;
        pane.combine=enabled;
        // Keep the draft and the reference selection, retire the old query.
        pane.prompt.clear();
        closeResults();
        return;
    }
    if(id==Description){
        if(event==EN_CHANGE){
            controls.suppliedText.clear();
            translate::cancel(field);
        }
#ifdef _WIN32
        if(event==EN_SETFOCUS)sidebar::watchSearchEdit(c.description,enterText);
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
        else if(id==TextSearch)submitText(true);
        else if(id==Setup){
            if(pane.worker.busy)command(pane.owner,cancelJob);
            else pane.setupMenu();
        }
    }
}
}
