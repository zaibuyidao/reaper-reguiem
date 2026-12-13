#include <windows.h>
#include <commctrl.h>
#include "folder_menu.hpp"
#include <vector>

namespace media {
namespace {
using Folder=requiem::DatabaseFolder;
struct FolderMenu {
    std::map<HMENU,const Folder*> branches;
    std::vector<const Folder*> commands{nullptr};
    const Folder* picked{};
    HMENU highlighted{};
    int row=-1;

    void populate(HMENU menu,const Folder& folder){
        for(const auto& [name,child]:folder.children){
            std::wstring label;
            for(auto c:name){
                if(c==L'&')label+=L'&';
                label+=c;
            }
            if(!child.children.empty()){
                if(auto sub=CreatePopupMenu()){
                    if(AppendMenuW(menu,MF_POPUP,UINT_PTR(sub),label.c_str())){
                        branches.emplace(sub,&child);
                        continue;
                    }
                    DestroyMenu(sub);
                }
            }
            if(AppendMenuW(menu,MF_STRING,commands.size(),label.c_str()))commands.push_back(&child);
        }
    }
};
thread_local FolderMenu* tracking{};
LRESULT CALLBACK menuProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data){
    auto& state=*reinterpret_cast<FolderMenu*>(data);
    if(msg==WM_INITMENUPOPUP){
        auto menu=HMENU(w);
        auto it=state.branches.find(menu);
        if(it!=state.branches.end() && !GetMenuItemCount(menu))state.populate(menu,*it->second);
    }else if(msg==WM_MENUSELECT){
        state.highlighted=HMENU(l);
        state.row=(HIWORD(w)&MF_POPUP)?LOWORD(w):-1;
    }else if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,menuProc,id);
    return DefSubclassProc(h,msg,w,l);
}
// Win32 handles hover, keyboard traversal, scrolling, dismissal and leaf
// commands. Only intercept activation of a submenu in our own menu loop.
LRESULT CALLBACK menuInput(int code,WPARAM w,LPARAM l){
    if(code==MSGF_MENU && tracking){
        auto& event=*reinterpret_cast<MSG*>(l);
        HMENU submenu{};
        if(event.message==WM_LBUTTONUP){
            // Hit-test just the popup under the pointer, even when a
            // descendant has opened to the left and overlaps its parent.
            MENUBARINFO info{sizeof(info)};
            auto window=WindowFromPoint(event.pt);
            if(window && GetMenuBarInfo(window,OBJID_CLIENT,0,&info) &&
               tracking->branches.count(info.hMenu)){
                int index=MenuItemFromPoint(nullptr,info.hMenu,event.pt);
                if(index>=0)submenu=GetSubMenu(info.hMenu,index);
            }
        }else if(event.message==WM_KEYDOWN && event.wParam==VK_RETURN && tracking->row>=0){
            submenu=GetSubMenu(tracking->highlighted,tracking->row);
        }
        auto it=tracking->branches.find(submenu);
        if(it!=tracking->branches.end()){
            tracking->picked=it->second;
            EndMenu();
            return 1;
        }
    }
    return CallNextHookEx(nullptr,code,w,l);
}
}
std::wstring chooseDatabaseFolder(HWND button,const Folder& root){
    RECT r{};
    if(tracking || !GetWindowRect(button,&r))return {};
    auto menu=CreatePopupMenu();
    if(!menu)return {};
    FolderMenu state;
    state.branches.emplace(menu,&root);
    state.populate(menu,root);
    if(SetWindowSubclass(button,menuProc,1,DWORD_PTR(&state))){
        tracking=&state;
        auto hook=SetWindowsHookExW(WH_MSGFILTER,menuInput,nullptr,GetCurrentThreadId());
        auto id=TrackPopupMenuEx(menu,TPM_RETURNCMD,r.left,r.bottom,button,nullptr);
        if(hook)UnhookWindowsHookEx(hook);
        tracking=nullptr;
        RemoveWindowSubclass(button,menuProc,1);
        if(id>0 && size_t(id)<state.commands.size())state.picked=state.commands[id];
    }
    DestroyMenu(menu);
    return state.picked?state.picked->path:std::wstring{};
}
}
