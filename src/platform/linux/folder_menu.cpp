#include "folder_menu.hpp"
#include "silence.hpp"
#include "menu_row.hpp"
#include <cstring>
#include <vector>

namespace media {
namespace {
using Folder=requiem::DatabaseFolder;
struct FolderMenu {
    WNDPROC buttonProc{},popupProc{};
    HWND root{};
    std::map<HMENU,const Folder*> branches;
    std::vector<const Folder*> commands{nullptr};
    const Folder* picked{};

    void populate(HMENU menu,const Folder& folder){
        for(const auto& [name,child]:folder.children){
            std::string label;
            for(char c:silence::utf8(name)){
                if(c=='&')label+='&';
                label+=c;
            }
            auto sub=child.children.empty()?nullptr:CreatePopupMenu();
            if(sub){
                branches.emplace(sub,&child);
                InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|MF_POPUP,UINT_PTR(sub),label.c_str());
            }else{
                InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|MF_STRING,commands.size(),label.c_str());
                commands.push_back(&child);
            }
        }
    }
};
FolderMenu* tracking{};
LRESULT popup(HWND h,UINT msg,WPARAM w,LPARAM l){
    // SWELL dispatches a click here after forwarding it to the correct
    // popup. Leave its hover, keyboard and regular command handling intact.
    if(msg==WM_USER+100 && w==2){
        auto menu=HMENU(GetWindowLong(h,GWL_USERDATA));
        auto row=menuRow(h,menu,int(l));
        auto it=tracking->branches.find(row<0?nullptr:GetSubMenu(menu,row));
        if(it!=tracking->branches.end()){
            tracking->picked=it->second;
            DestroyWindow(tracking->root);
            return 0;
        }
    }
    return tracking->popupProc(h,msg,w,l);
}
LRESULT owner(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_INITMENUPOPUP){
        auto menu=HMENU(w);
        auto it=tracking->branches.find(menu);
        if(it!=tracking->branches.end()){
            if(!GetMenuItemCount(menu))tracking->populate(menu,*it->second);
            EnumWindows([](HWND win,LPARAM target)->BOOL{
                char type[48]{};
                GetClassName(win,type,sizeof(type));
                if(strcmp(type,"__SWELL_MENU") || GetWindowLong(win,GWL_USERDATA)!=target)return TRUE;
                if(!tracking->root)tracking->root=win;
                auto proc=(WNDPROC)GetWindowLong(win,GWL_WNDPROC);
                if(proc && proc!=popup){
                    tracking->popupProc=proc;
                    SetWindowLong(win,GWL_WNDPROC,LONG_PTR(popup));
                }
                return FALSE;
            },LPARAM(menu));
            return 0;
        }
    }
    return tracking->buttonProc(h,msg,w,l);
}
}
std::wstring chooseDatabaseFolder(HWND button,const Folder& root){
    RECT r{};
    if(tracking || !GetWindowRect(button,&r))return {};
    FolderMenu state;
    state.buttonProc=(WNDPROC)GetWindowLong(button,GWL_WNDPROC);
    if(!state.buttonProc)return {};
    auto menu=CreatePopupMenu();
    if(!menu)return {};
    state.branches.emplace(menu,&root);
    state.populate(menu,root);
    tracking=&state;
    SetWindowLong(button,GWL_WNDPROC,LONG_PTR(owner));
    int id=TrackPopupMenu(menu,TPM_RETURNCMD,r.left,r.bottom,0,button,nullptr);
    if(IsWindow(button))SetWindowLong(button,GWL_WNDPROC,LONG_PTR(state.buttonProc));
    tracking=nullptr;
    DestroyMenu(menu);
    if(id>0 && size_t(id)<state.commands.size())state.picked=state.commands[id];
    return state.picked?state.picked->path:std::wstring{};
}
}
