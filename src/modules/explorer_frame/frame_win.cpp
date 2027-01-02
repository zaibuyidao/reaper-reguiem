#include "explorer_frame.hpp"
#include <commctrl.h>

namespace requiem::explorer_frame {
namespace {
constexpr UINT toggleExplorerDock=40008;
constexpr UINT_PTR subclassId=1;
reaper_plugin_info_t* host{};
HWND explorer{};

// Keep the host's owner, pin, drop target and system commands. Only a
// floating explorer has its own caption. The same HWND can be reparented
// by the docker, where the two box bits mean WS_GROUP and WS_TABSTOP.
struct ExplorerFrame {
    DWORD added{},removed{};
    bool pending{};

    // REAPER saves the current frame rectangle, even for a minimized
    // window. Supply the normal rectangle before the host hides it.
    void normalPlacement(HWND h) const {
        if((!added && !removed) || (!IsIconic(h) && !IsZoomed(h)) ||
           (GetWindowLongPtrW(h,GWL_STYLE)&WS_CHILD))return;
        WINDOWPLACEMENT placement{};
        placement.length=sizeof(placement);
        if(!GetWindowPlacement(h,&placement))return;
        placement.flags=0;
        placement.showCmd=SW_SHOWNOACTIVATE;
        SetWindowPlacement(h,&placement);
    }

    void update(HWND h,bool restore=false){
        pending=false;
        const auto style=DWORD(GetWindowLongPtrW(h,GWL_STYLE));
        if((style&WS_CHILD) || (style&WS_CAPTION)!=WS_CAPTION || GetAncestor(h,GA_ROOT)!=h)return;
        const auto extended=DWORD(GetWindowLongPtrW(h,GWL_EXSTYLE));
        constexpr DWORD buttons=WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX;
        const DWORD next=restore?style&~added:style|buttons;
        const DWORD nextEx=restore?extended|removed:extended&~WS_EX_TOOLWINDOW;
        if(next==style && nextEx==extended)return;
        if(!restore){
            added|=next&~style;
            removed|=extended&~nextEx;
        }
        if(nextEx!=extended)SetWindowLongPtrW(h,GWL_EXSTYLE,nextEx);
        if(next!=style)SetWindowLongPtrW(h,GWL_STYLE,next);
        SetWindowPos(h,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|
                     SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE);
    }
} frame;

void restoreExplorerPlacement(){
    if(explorer && IsWindow(explorer) && IsWindowVisible(explorer))frame.normalPlacement(explorer);
}

LRESULT CALLBACK frameProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_STYLECHANGED)frame.pending=true;
    if(msg==WM_CLOSE || (msg==WM_SHOWWINDOW && !w && !l) ||
       (msg==WM_COMMAND && !l && LOWORD(w)==toggleExplorerDock))frame.normalPlacement(h);
    if(msg==WM_NCDESTROY){
        RemoveWindowSubclass(h,frameProc,subclassId);
        explorer=nullptr;
        frame={};
    }
    return DefSubclassProc(h,msg,w,l);
}

void detach(){
    if(explorer && IsWindow(explorer)){
        RemoveWindowSubclass(explorer,frameProc,subclassId);
        if(frame.added || frame.removed)frame.update(explorer,true);
    }
    explorer=nullptr;
    frame={};
}
}

bool initialize(reaper_plugin_info_t* info){
    // Restore normal bounds before REAPER writes its window settings.
    if(!info->Register("atexit",reinterpret_cast<void*>(restoreExplorerPlacement)))return false;
    host=info;
    return true;
}

void update(HWND window){
    if(!host)return;
    if(window!=explorer){
        detach();
        if(!window || !SetWindowSubclass(window,frameProc,subclassId,0))return;
        explorer=window;
        frame.pending=true;
    }
    if(frame.pending)frame.update(explorer);
}

void shutdown(){
    if(host)host->Register("-atexit",reinterpret_cast<void*>(restoreExplorerPlacement));
    host=nullptr;
    detach();
}
}
