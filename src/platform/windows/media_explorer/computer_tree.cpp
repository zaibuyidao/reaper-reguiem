#include "computer_tree.hpp"
#include "silence.hpp"
#include <algorithm>
#include <chrono>
#include <future>
#include <list>
#include <unordered_map>

namespace media::computer_tree {
namespace {
HWND (*openExplorer)(const char*,bool){};
HWND tree{};
HTREEITEM root{},pending{};
bool changing{};
constexpr UINT_PTR treeHook=0x524d4354;
ULONGLONG nextCheck{};
using Names=std::vector<std::wstring>;
struct Scan {
    HTREEITEM parent;
    HTREEITEM placeholder;
    std::future<Names> names;
};
std::list<Scan> scans;
// Leave lParam alone: REAPER owns the shortcut data on the root items.
std::unordered_map<HTREEITEM,std::wstring> paths;

bool ours(HTREEITEM item){
    return item && (item==root || paths.count(item));
}
void setChildren(HTREEITEM item,int count){
    TVITEMW v{};
    v.mask=TVIF_CHILDREN;
    v.hItem=item;
    v.cChildren=count;
    TreeView_SetItem(tree,&v);
}
void expand(HTREEITEM item);
bool expanded(HTREEITEM item){
    return (TreeView_GetItemState(tree,item,TVIS_EXPANDED)&TVIS_EXPANDED)!=0;
}
void toggle(HTREEITEM item){
    if(expanded(item)){
        // Refresh the drive list and folder contents on the next expansion.
        TreeView_Expand(tree,item,TVE_COLLAPSE|TVE_COLLAPSERESET);
        setChildren(item,1);
    }else TreeView_Expand(tree,item,TVE_EXPAND);
}
LRESULT CALLBACK treeProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,treeProc,id);
    if(h==tree && root && !changing){
        // Once a node has been expanded, TVM_EXPAND can skip TVN_ITEMEXPANDING.
        if(msg==TVM_EXPAND && (w==TVE_EXPAND || w==TVE_TOGGLE)){
            auto item=reinterpret_cast<HTREEITEM>(l);
            if(ours(item) && !expanded(item))expand(item);
        }
        if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
            TVHITTESTINFO hit{};
            hit.pt={short(LOWORD(l)),short(HIWORD(l))};
            auto item=TreeView_HitTest(h,&hit);
            // REAPER navigates on NM_CLICK even when only the arrow was hit.
            if(ours(item) && (hit.flags&TVHT_ONITEMBUTTON)){
                toggle(item);
                return 0;
            }
            // REAPER owns the My Computer shortcut. Only our added children
            // need custom navigation when their labels are clicked.
            if(paths.count(item) && (hit.flags&TVHT_ONITEM)){
                SetFocus(h);
                TreeView_SelectItem(h,item);
                if(msg==WM_LBUTTONDBLCLK)
                    toggle(item);
                else pending=item;
                return 0;
            }
        }
        if(msg==WM_KEYDOWN){
            auto item=TreeView_GetSelection(h);
            if(ours(item)){
                if(w==VK_RETURN && item!=root){pending=item;return 0;}
                if(w==VK_LEFT && expanded(item)){
                    toggle(item);
                    return 0;
                }
            }
        }
    }
    return DefSubclassProc(h,msg,w,l);
}
void attach(HWND view){
    for(auto item=TreeView_GetRoot(view);item;item=TreeView_GetNextSibling(view,item)){
        wchar_t name[256]{};
        TVITEMW v{};
        v.mask=TVIF_TEXT|TVIF_CHILDREN;
        v.pszText=name;
        v.cchTextMax=std::size(name);
        v.hItem=item;
        if(!TreeView_GetItem(view,&v) || v.cChildren || lstrcmpiW(name,L"My Computer"))continue;
        if(!SetWindowSubclass(view,treeProc,treeHook,0))return;
        tree=view;
        root=item;
        setChildren(root,1);
        break;
    }
}
HTREEITEM add(HTREEITEM parent,const std::wstring& name,std::wstring path){
    TVINSERTSTRUCTW data{};
    data.hParent=parent;
    data.hInsertAfter=TVI_FIRST;
    data.item.mask=TVIF_TEXT|TVIF_CHILDREN;
    data.item.pszText=const_cast<wchar_t*>(name.c_str());
    data.item.cChildren=!path.empty();
    auto item=TreeView_InsertItem(tree,&data);
    if(item)paths.emplace(item,std::move(path));
    return item;
}
// A disconnected drive can take a while to answer. Show the drive letters
// immediately and read the labels and requested folders off the UI thread.
Names read(const std::wstring& path,bool volume){
    DWORD previous{};
    SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previous);
    Names result;
    if(volume){
        wchar_t label[MAX_PATH+1]{};
        if(GetVolumeInformationW(path.c_str(),label,std::size(label),nullptr,nullptr,nullptr,nullptr,0) && *label)
            result.push_back(path+L" ["+label+L"]");
        SetThreadErrorMode(previous,nullptr);
        return result;
    }
    WIN32_FIND_DATAW data{};
    auto find=FindFirstFileExW((path+L"*").c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
    if(find!=INVALID_HANDLE_VALUE){
        do{
            if(!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
               (data.dwFileAttributes&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM)) ||
               !wcscmp(data.cFileName,L".") || !wcscmp(data.cFileName,L".."))continue;
            result.emplace_back(data.cFileName);
        }while(FindNextFileW(find,&data));
        FindClose(find);
    }
    SetThreadErrorMode(previous,nullptr);
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){
        return lstrcmpiW(a.c_str(),b.c_str())<0;
    });
    return result;
}
void expand(HTREEITEM item){
    if(TreeView_GetChild(tree,item))return;
    if(item==root){
        auto drives=GetLogicalDrives();
        for(int i=25;i>=0;--i)if(drives&(1u<<i)){
            std::wstring path=L"A:\\";
            path[0]=wchar_t(L'A'+i);
            auto drive=add(root,path,path);
            if(drive)scans.push_back({root,drive,std::async(std::launch::async,read,path,true)});
        }
    }else{
        auto path=paths.at(item);
        if(path.empty())return;
        auto placeholder=add(item,L"Loading...",{});
        if(placeholder)scans.push_back({item,placeholder,std::async(std::launch::async,read,path,false)});
    }
}
void complete(){
    for(auto it=scans.begin();it!=scans.end();){
        if(it->names.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++it;continue;}
        auto scan=std::move(*it);
        it=scans.erase(it);
        if(!ours(scan.parent) || !paths.count(scan.placeholder))continue;
        auto parent=scan.parent;
        auto names=scan.names.get();
        if(parent==root){
            if(!names.empty()){
                TVITEMW v{};
                v.mask=TVIF_TEXT;v.hItem=scan.placeholder;v.pszText=names.front().data();
                TreeView_SetItem(tree,&v);
            }
            continue;
        }
        auto path=paths.at(parent);
        for(auto i=names.rbegin();i!=names.rend();++i)add(parent,*i,path+*i+L"\\");
        TreeView_DeleteItem(tree,scan.placeholder);
        if(names.empty())setChildren(parent,0);
    }
}
void activate(HTREEITEM item){
    if(!item || TreeView_GetSelection(tree)!=item)return;
    auto found=paths.find(item);
    if(found==paths.end() || found->second.empty())return;
    auto path=silence::utf8(found->second);
    if(path.empty())return;
    // A trailing slash tells OpenMediaExplorer to enter the folder.
    changing=true;
    auto focus=GetFocus();
    openExplorer(path.c_str(),false);
    if(tree && paths.count(item)){
        TreeView_SelectItem(tree,item);
        if(focus==tree)SetFocus(tree);
    }
    changing=false;
}
}
void init(void* (*fn)(const char*)){
    openExplorer=reinterpret_cast<decltype(openExplorer)>(fn("OpenMediaExplorer"));
}
void update(HWND explorer){
    if(changing)return;
    auto view=GetDlgItem(explorer,1000);
    if(tree && tree!=view)detach();
    complete();
    if(!enabled || !openExplorer)return;
    if(!root && view && GetTickCount64()>=nextCheck){
        nextCheck=GetTickCount64()+500;
        attach(view);
    }
    if(pending){
        auto item=pending;
        pending=nullptr;
        activate(item);
    }
}
bool notify(const NMHDR& hdr){
    if(!tree || hdr.hwndFrom!=tree)return false;
    auto& tv=reinterpret_cast<const NMTREEVIEWW&>(hdr);
    switch(hdr.code){
    case TVN_SELCHANGINGA:case TVN_SELCHANGINGW:
        return paths.count(tv.itemNew.hItem)!=0;
    case TVN_ITEMCHANGINGA:case TVN_ITEMCHANGINGW:
    case TVN_ITEMCHANGEDA:case TVN_ITEMCHANGEDW:
        return paths.count(reinterpret_cast<const NMTVITEMCHANGE&>(hdr).hItem)!=0;
    case TVN_DELETEITEMA:case TVN_DELETEITEMW:{
        auto item=tv.itemOld.hItem;
        if(pending==item)pending=nullptr;
        if(item==root){root=nullptr;nextCheck=0;return false;}
        if(!paths.erase(item))return false;
        for(auto& scan:scans)if(scan.placeholder==item || scan.parent==item)scan.parent=nullptr;
        return true;
    }
    case TVN_ITEMEXPANDINGA:case TVN_ITEMEXPANDINGW:
        if(!ours(tv.itemNew.hItem))return false;
        if(!changing && tv.action==TVE_EXPAND)expand(tv.itemNew.hItem);
        return true;
    case TVN_ITEMEXPANDEDA:case TVN_ITEMEXPANDEDW:{
        auto item=tv.itemNew.hItem;
        if(!ours(item))return false;
        if(!changing && tv.action==TVE_COLLAPSE){
            while(auto child=TreeView_GetChild(tree,item)){
                if(!paths.count(child) || !TreeView_DeleteItem(tree,child))break;
            }
            setChildren(item,1);
            TreeView_SetItemState(tree,item,0,TVIS_EXPANDEDONCE);
        }
        return true;
    }
    case TVN_SELCHANGEDA:case TVN_SELCHANGEDW:{
        auto item=tv.itemNew.hItem;
        pending=nullptr;
        if(!paths.count(item))return false;
        if(!changing && tv.action==TVC_BYKEYBOARD)pending=item;
        return true;
    }
    }
    return false;
}
void detach(){
    changing=true;
    pending=nullptr;
    if(tree && IsWindow(tree)){
        RemoveWindowSubclass(tree,treeProc,treeHook);
        if(root){
            TreeView_Expand(tree,root,TVE_COLLAPSE|TVE_COLLAPSERESET);
            setChildren(root,0);
        }
    }
    for(auto& scan:scans)scan.parent=nullptr;
    paths.clear();
    root=nullptr;tree=nullptr;nextCheck=0;
    changing=false;
}
void shutdown(){
    scans.clear();
}
}
