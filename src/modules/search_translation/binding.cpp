#include "search_translation.hpp"
#include "settings.hpp"
#include "polish.hpp"
#include "ai_sound_search.hpp"
#include "silence.hpp"
#include <chrono>

namespace media::translate {
void loadOptions(reaper_plugin_info_t*);
namespace {
using Clock=std::chrono::steady_clock;
void (*tooltip)(const char*,int,int,bool){};
struct Pending {
    translation::Session session;
    HWND input{},location{};
    std::string original,folder;
    bool polishing{};
    Clock::time_point hide{};
    void clear(){
        if(hide!=Clock::time_point{} && tooltip)tooltip("",0,0,false);
        hide={};
        input=location=nullptr;
        polishing=false;
        original.clear();
        folder.clear();
    }
    void show(const char* message,int seconds){
        if(!tooltip)return;
        POINT p{};
        GetCursorPos(&p);
        tooltip(message,p.x+12,p.y+16,true);
        hide=Clock::now()+std::chrono::seconds(seconds);
    }
} fields[2];
std::string contents(HWND input){
#ifdef _WIN32
    wchar_t buf[4096]{};
    GetWindowTextW(input,buf,4096);
    return silence::utf8(buf);
#else
    char buf[8192]{};
    GetWindowText(input,buf,sizeof(buf));
    return buf;
#endif
}
bool down(int key){
#ifdef _WIN32
    return (GetKeyState(key)&0x8000)!=0;
#else
    return (GetAsyncKeyState(key)&0x8000)!=0;
#endif
}
HWND mainBox{};
bool (*onShortcut)(HWND,bool){};
// Media Explorer can consume Enter before the normal tag accelerator.
// Observe plain Enter only to invalidate an outstanding translation.
int intercept(MSG* msg,accelerator_register_t*){
    if(!mainBox || msg->message!=WM_KEYDOWN || msg->wParam!=VK_RETURN)return 0;
    auto focus=GetFocus();
    if(!focus || (focus!=mainBox && GetParent(focus)!=mainBox))return 0;
#ifdef _WIN32
    if(msg->hwnd!=focus && msg->hwnd!=mainBox)return 0;
    static bool claimed{};
    if(msg->lParam&(1<<30))return claimed;
    claimed=false;
#endif
    if(sound_search::fromEdit(false)){
#ifdef _WIN32
        claimed=true;
#endif
        return 1;
    }
    bool appendText{};
    if(!shortcut(appendText)){
        cancel(Field::main);
        return 0;
    }
    bool handled=onShortcut && onShortcut(mainBox,appendText);
#ifdef _WIN32
    claimed=handled;
#endif
    return handled;
}
#ifdef _WIN32
HHOOK hook{};
LRESULT CALLBACK message(int code,WPARAM flag,LPARAM data){
    if(code==HC_ACTION && flag==PM_REMOVE){
        auto msg=reinterpret_cast<MSG*>(data);
        if(intercept(msg,nullptr))msg->message=WM_NULL;
    }
    return CallNextHookEx(hook,code,flag,data);
}
#else
reaper_plugin_info_t* host{};
accelerator_register_t accelerator{intercept,true,nullptr};
#endif
}
void init(reaper_plugin_info_t* info){
    loadOptions(info);
    tooltip=reinterpret_cast<decltype(tooltip)>(info->GetFunc("TrackCtl_SetToolTip"));
#ifndef _WIN32
    if(info->Register("<accelerator",&accelerator) || info->Register("accelerator",&accelerator))host=info;
#endif
}
void watchMain(HWND input,bool (*submit)(HWND,bool)){
    if(input==mainBox)return;
    cancel(Field::main);
    mainBox=input;
    onShortcut=submit;
#ifdef _WIN32
    if(input && !hook)hook=SetWindowsHookExW(WH_GETMESSAGE,message,nullptr,GetCurrentThreadId());
    if(!input && hook){
        UnhookWindowsHookEx(hook);
        hook=nullptr;
    }
#endif
}
bool shortcut(bool& appendText){
    // SWELL maps physical Control to VK_LWIN on macOS.
#ifdef __APPLE__
    if(!down(VK_LWIN) || down(VK_CONTROL))return false;
#else
    if(!down(VK_CONTROL) || down(VK_LWIN))return false;
#endif
    if(down(VK_MENU))return false;
    appendText=down(VK_SHIFT);
    return true;
}
void cancel(Field field){
    auto& f=fields[size_t(field)];
    f.session.cancel();
    f.clear();
}
bool busy(Field field){return fields[size_t(field)].input!=nullptr;}
void tooLong(Field field){
    fields[size_t(field)].show("The result is too long for the search field.",5);
}
static void begin(Field field,HWND explorer,HWND input,const std::string& text,bool appendText,bool polishing){
    cancel(field);
    if(text.find_first_not_of(" \t\r\n")==text.npos)return;
    auto& f=fields[size_t(field)];
    auto request=configuredRequest();
    if(request.key.empty()){
#ifdef REQUIEM_ENABLE_AI_TOOLS
        f.show("Set an API key in Requiem > AI > AI settings.",5);
#else
        f.show("Set an API key in Requiem > Search translation.",5);
#endif
        return;
    }
    request.style=field==Field::main?translation::Style::keywords:translation::Style::description;
    request.text=text;
    request.append=appendText;
    f.input=input;
    f.polishing=polishing;
    f.original=contents(input);
    f.location=GetDlgItem(explorer,1002);
    if(f.location)f.folder=contents(f.location);
    f.session.start(std::move(request),polishing?translation::polish::standalone():std::string{});
    f.show(polishing?"Polishing description...":"Translating...",17);
}
void start(Field field,HWND explorer,HWND input,const std::string& text,bool appendText){
    begin(field,explorer,input,text,appendText,false);
}
bool polishSimilarity(HWND explorer,HWND input,const std::string& text){
    if(!polishDescriptions())return false;
    begin(Field::similarity,explorer,input,text,false,true);
    return true;
}
std::string poll(Field field){
    auto& f=fields[size_t(field)];
    if(!f.input){
        if(f.hide!=Clock::time_point{} && Clock::now()>=f.hide)f.clear();
        return {};
    }
    if(!IsWindow(f.input) || !IsWindowVisible(f.input) || contents(f.input)!=f.original ||
       (f.location && (!IsWindow(f.location) || contents(f.location)!=f.folder))){
        cancel(field);
        return {};
    }
    auto result=f.session.poll();
    if(!result)return {};
    if(f.polishing && result->error.empty()){
        result->text=translation::polish::clean(result->text);
        if(result->text.empty())result->error="No usable polished description. Original text kept.";
    }
    f.clear();
    if(!result->error.empty())f.show(result->error.c_str(),5);
    return result->text;
}
void shutdown(){
    watchMain(nullptr,nullptr);
#ifndef _WIN32
    if(host)host->Register("-accelerator",&accelerator);
    host=nullptr;
#endif
    for(auto& f:fields){
        f.clear();
        f.session.shutdown();
    }
    tooltip=nullptr;
}
}
