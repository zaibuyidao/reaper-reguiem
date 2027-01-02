#include "explorer_startup.hpp"
#include "modules/media_explorer/module.hpp"
#ifdef __APPLE__
#include "preview_io.hpp"
#endif
#ifdef _WIN32
#include <commctrl.h>
#ifdef REQUIEM_ENABLE_EXPLORER_FRAME
#include "modules/explorer_frame/explorer_frame.hpp"
#endif
#endif

namespace requiem::explorer_startup {
namespace {
bool refreshing{};

void refresh() noexcept {
    // Creating panels and changing the frame can synchronously send more
    // window messages. Only the outermost notification starts a layout pass.
    if(refreshing)return;
    refreshing=true;
    try {
        media::refreshExplorer();
#if defined(_WIN32) && defined(REQUIEM_ENABLE_EXPLORER_FRAME)
        explorer_frame::update(media::explorerWindow());
#endif
    } catch (...) {} // Always let the host finish showing its window.
    refreshing=false;
}

#ifdef _WIN32
HHOOK creationHook{};
HWND watched{};
bool pending{};
constexpr UINT_PTR subclassId=0x52515354;

LRESULT CALLBACK windowProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_NCDESTROY){
        RemoveWindowSubclass(h,windowProc,subclassId);
        watched=nullptr;
    }
    if(msg==WM_SHOWWINDOW)pending=w!=0;
    // WM_SHOWWINDOW is too early for IsWindowVisible() and the sidebar
    // visibility checks. A docked tree can paint before the parent's WM_PAINT.
    if(msg==WM_WINDOWPOSCHANGED && l){
        auto flags=reinterpret_cast<WINDOWPOS*>(l)->flags;
        if(flags&SWP_HIDEWINDOW)pending=false;
        else if(flags&SWP_SHOWWINDOW)pending=true;
    }
    if(pending && (msg==WM_WINDOWPOSCHANGED || msg==WM_PAINT) &&
       IsWindowVisible(h) && GetDlgItem(h,1001) && GetDlgItem(h,1000)){
        pending=false;
        refresh();
    }
    return DefSubclassProc(h,msg,w,l);
}

LRESULT CALLBACK onCreate(int code,WPARAM w,LPARAM l){
    if(code==HCBT_CREATEWND){
        auto h=reinterpret_cast<HWND>(w);
        wchar_t name[64]{};
        if(GetClassNameW(h,name,64) && !lstrcmpiW(name,L"REAPERMediaExplorerMainwnd") &&
           SetWindowSubclass(h,windowProc,subclassId,0)){
            if(watched && watched!=h)RemoveWindowSubclass(watched,windowProc,subclassId);
            watched=h;
            pending=true;
        }
    }
    return CallNextHookEx(nullptr,code,w,l);
}
#else
reaper_plugin_info_t* host{};
constexpr int toggleMediaExplorer=50124;
void afterCommand(int command,int){
    // Both the main toggle and OpenMediaExplorer use this action on SWELL.
    if(command==toggleMediaExplorer)refresh();
}
#endif
}

#ifdef __APPLE__
// OpenMediaExplorer(file) can populate the address after action 50124
// returns but before AppKit paints. Read it for the label only, without
// changing the saved session or triggering another navigation.
std::wstring openingLocation(HWND explorer){
    if(!host || !explorer)return {};
    char address[8192]{};
    if(auto field=GetDlgItem(explorer,1002))GetWindowText(field,address,sizeof(address));
    return audition::decode(address);
}
#endif

bool initialize(reaper_plugin_info_t* info){
#ifdef _WIN32
    const auto thread=GetWindowThreadProcessId(info->hwnd_main,nullptr);
    if(!thread || thread!=GetCurrentThreadId())return false;
    creationHook=SetWindowsHookExW(WH_CBT,onCreate,nullptr,thread);
    return creationHook!=nullptr;
#else
    if(!info->Register("hookpostcommand",reinterpret_cast<void*>(afterCommand)))return false;
    host=info;
    return true;
#endif
}

void shutdown(){
#ifdef _WIN32
    if(creationHook)UnhookWindowsHookEx(creationHook);
    creationHook=nullptr;
    if(watched)RemoveWindowSubclass(watched,windowProc,subclassId);
    watched=nullptr;
    pending=false;
#else
    if(host)host->Register("-hookpostcommand",reinterpret_cast<void*>(afterCommand));
    host=nullptr;
#endif
}
}
