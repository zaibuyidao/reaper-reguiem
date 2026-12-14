#include "artwork_menu.hpp"
#include "artwork_index.hpp"
#include "options.hpp"
#ifdef _WIN32
#include "preview_io.hpp"
extern "C" IMAGE_DOS_HEADER __ImageBase;
#else
// SWELL accepts a module-local resource list. This is the public dialog
// descriptor from swell-dlggen.h, which the minimal SDK only forward declares.
struct SWELL_DialogResourceIndex {
    const char* resid;
    const char* title;
    int flags;
    void (*create)(HWND,int);
    int width,height;
    SWELL_DialogResourceIndex* next;
};
#endif

namespace media::artwork_menu {
namespace {
constexpr unsigned updateId=previewRadarId+1,rebuildId=updateId+1,progressId=rebuildId+1;
HWND window{};
bool add(HMENU menu,const char* text,UINT_PTR id,unsigned flags=MF_STRING){
#ifdef _WIN32
    return AppendMenuW(menu,flags,id,audition::decode(text).c_str())!=0;
#else
    auto position=GetMenuItemCount(menu);
    InsertMenu(menu,position,MF_BYPOSITION|flags,id,text);
    return GetMenuItemCount(menu)>position;
#endif
}
#ifndef _WIN32
void promptControls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeLabel(-1,"This database has not been indexed yet.",-1,10,10,245,14,0);
    SWELL_MakeLabel(-1,"Would you like to build its artwork index now?",-1,10,26,245,14,0);
    SWELL_MakeButton(1,"Build index",IDOK,111,50,76,16,0);
    SWELL_MakeButton(0,"Later",IDCANCEL,192,50,58,16,0);
}
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    for(int i=0;i<3;++i)SWELL_MakeLabel(-1,"",1200+i,10,10+18*i,300,16,0);
    SWELL_MakeButton(0,"Pause",1203,118,72,58,16,0);
    SWELL_MakeButton(0,"Cancel task",1204,181,72,68,16,0);
    SWELL_MakeButton(1,"Hide",IDCANCEL,254,72,56,16,0);
}
#endif
void refresh(HWND h){
    auto p=covers::indexProgress();
    auto label=[&](int id,const std::string& text){
#ifdef _WIN32
        SetDlgItemTextW(h,id,audition::decode(text.c_str()).c_str());
#else
        SetDlgItemText(h,id,text.c_str());
#endif
    };
    using std::to_string;
    label(1200,!p.active?(p.message.empty()?"No indexing task has run yet.":p.message):
          p.cancelled?"Cancelling...":p.paused?"Paused":p.rebuild?"Rebuilding artwork index...":"Updating artwork index...");
    label(1201,p.total?"Database "+to_string(p.database)+" of "+to_string(p.total)+"   "+p.name+
          (p.files?"    "+to_string(p.processed)+" / "+to_string(p.files)+" files":""):"");
    label(1202,p.total?"Unchanged databases: "+to_string(p.skipped)+"    Failed: "+to_string(p.failed)+
          "    Unreadable files: "+to_string(p.unreadable):"");
    label(1203,p.paused?"Resume":"Pause");
    label(IDCANCEL,p.active?"Hide":"Close");
    for(int i:{1203,1204})EnableWindow(GetDlgItem(h,i),p.active && !p.cancelled);
    if(!p.active)KillTimer(h,1);
}
INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM w,LPARAM){
    switch(msg){
        case WM_INITDIALOG:window=h;return TRUE;
        case WM_TIMER:refresh(h);return TRUE;
        case WM_COMMAND:
            if(LOWORD(w)==1203)covers::pauseIndex(!covers::indexProgress().paused);
            else if(LOWORD(w)==1204)covers::cancelIndex();
            else if(LOWORD(w)==IDCANCEL || LOWORD(w)==IDOK){DestroyWindow(h);return TRUE;}
            else return FALSE;
            refresh(h);
            return TRUE;
        case WM_CLOSE:DestroyWindow(h);return TRUE;
        case WM_DESTROY:KillTimer(h,1);window=nullptr;return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK prompt(HWND h,UINT msg,WPARAM w,LPARAM){
    if(msg==WM_INITDIALOG)return TRUE;
    if(msg==WM_CLOSE || (msg==WM_COMMAND && (LOWORD(w)==IDOK || LOWORD(w)==IDCANCEL))){
        EndDialog(h,msg==WM_CLOSE?IDCANCEL:LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
void show(HWND owner){
    if(!window){
#ifdef _WIN32
        window=CreateDialogW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(302),owner,dialog);
#else
        static SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(302),"Artwork indexing",4,controls,640,196,nullptr};
        window=SWELL_CreateDialog(&resource,resource.resid,owner,dialog,0);
#endif
    }
    if(!window)return;
    SetTimer(window,1,250,nullptr);
    refresh(window);
    ShowWindow(window,SW_SHOW);
    SetForegroundWindow(window);
}
}
bool confirmIndex(HWND owner){
#ifdef _WIN32
    return DialogBoxW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(303),owner,prompt)==IDOK;
#else
    SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(303),"Artwork index not found",4,promptControls,520,154,nullptr};
    return SWELL_DialogBox(&resource,resource.resid,owner,prompt,0)==IDOK;
#endif
}
void buildIndex(HWND owner,const std::filesystem::path& file){
    if(file.empty())return;
    covers::startIndex(false,file);
    show(owner);
}
void shutdown(){if(window)DestroyWindow(window);}
bool owns(unsigned id){return id>=updateId && id<=progressId;}
HMENU submenu(HMENU root){
    if(root)for(int i=0;i<GetMenuItemCount(root);++i){
        auto child=GetSubMenu(root,i);
        if(child && GetMenuItemID(child,0)==updateId)return child;
    }
    return nullptr;
}
bool append(HMENU root){
    auto menu=CreatePopupMenu();
    if(!menu)return false;
    if(add(menu,"Update artwork index for all databases...",updateId) &&
       add(menu,"Rebuild artwork index for all databases...",rebuildId) &&
       add(menu,"",0,MF_SEPARATOR) && add(menu,"Show indexing progress...",progressId) &&
       add(root,"Artwork",UINT_PTR(menu),MF_POPUP))return true;
    DestroyMenu(menu);
    return false;
}
bool command(HWND owner,unsigned id){
    if(!owns(id))return false;
    if(id!=progressId && !covers::indexProgress().active){
        if(id==rebuildId){
            const char* text="Re-read artwork from every file in all registered databases? This may take a long time.";
#ifdef _WIN32
            if(MessageBoxW(owner,audition::decode(text).c_str(),L"Rebuild artwork index",MB_YESNO)!=IDYES)return true;
#else
            if(MessageBox(owner,text,"Rebuild artwork index",MB_YESNO)!=IDYES)return true;
#endif
        }
        covers::startIndex(id==rebuildId);
    }
    show(owner);
    return true;
}
}
