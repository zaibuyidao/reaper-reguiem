#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#endif
#include "sidebar.hpp"
#include "sidebar_state.hpp"
#include "saved_searches.hpp"
#include "similarity.hpp"
#include "sidebar_tabs.hpp"
#include "sizes.hpp"
#include "search_tags.hpp"
#include "ucs_columns.hpp"
#include "ucs_reader.hpp"
#include "ucs_import.hpp"
#include "ucs_menu.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include <algorithm>
#include <chrono>
#include <future>
#include <optional>

namespace media::sidebar {
#ifdef __APPLE__
void deselectUcs(HWND tree);
#endif
namespace {
constexpr int panelId=0x72d0,tabsId=panelId+1,editId=panelId+3,
              clearId=panelId+4,foldId=panelId+5,treeId=panelId+6,messageId=panelId+7;
std::filesystem::path categoryList,config;
std::future<ucs::Catalog> pending;
std::future<ucs::DownloadResult> downloading;
ucs::Catalog catalog;
std::optional<State> deferred;
// Stored page numbers are stable even in a build without Similarity.
constexpr int savedPage=3;
constexpr int savedIndex=similarity::tabLabel?3:2;
struct Sidebar {
    HWND owner{},native{},panel{},tabs{},edit{},clear{},fold{},tree{},message{},input{};
    void (*submit)(){};
    bool open{},similar{},saved{},arranging{},ready{},populated{},updating{},filtered{};
#ifdef __linux__
    bool repaintSaved{};
    HWND lastFocus{};
#endif
    int bottom{},inset{},height{},width{},bar{};
    std::string query;
#ifdef _WIN32
    COLORREF bg{CLR_INVALID},fg{CLR_INVALID};
    HBRUSH brush{};
    bool clipAdded{};
#endif
} side;

#ifdef _WIN32
// Handle the focused sidebar field before Media Explorer consumes its keys.
HHOOK editHook{};
LRESULT CALLBACK editMessage(int code,WPARAM flag,LPARAM data){
    if(code==HC_ACTION && flag==PM_REMOVE){
        auto msg=reinterpret_cast<MSG*>(data);
        if(side.input && msg->hwnd==side.input && GetFocus()==side.input &&
           (msg->message==WM_KEYDOWN || msg->message==WM_KEYUP)){
            // Keep both halves of Space away from the transport shortcut.
            bool space=side.submit && msg->wParam==VK_SPACE &&
                       !(GetKeyState(VK_CONTROL)&0x8000) && !(GetKeyState(VK_MENU)&0x8000);
            if(space || (msg->message==WM_KEYDOWN && msg->wParam==VK_BACK)){
                if(msg->message==WM_KEYDOWN)SendMessageW(side.input,WM_CHAR,msg->wParam,msg->lParam);
                msg->message=WM_NULL;
            }else if(msg->message==WM_KEYDOWN && msg->wParam==VK_RETURN && side.submit){
                msg->message=WM_NULL;
                if(!(msg->lParam&(1<<30)))side.submit();
            }
        }
    }
    return CallNextHookEx(editHook,code,flag,data);
}
#else
reaper_plugin_info_t* host{};
int editKey(MSG* msg,accelerator_register_t*){
    auto edit=side.open?side.edit:side.input;
    if(!edit || GetFocus()!=edit || (msg->message!=WM_KEYDOWN && msg->message!=WM_KEYUP))return 0;
    if(side.similar && msg->wParam==VK_RETURN && side.submit){
        if(msg->message==WM_KEYDOWN)side.submit();
        return 1;
    }
    bool space=side.similar && side.submit && msg->wParam==VK_SPACE &&
               !(GetAsyncKeyState(VK_CONTROL)&0x8000) && !(GetAsyncKeyState(VK_MENU)&0x8000);
    if(msg->wParam!=VK_BACK && !space)return 0;
#ifdef __APPLE__
    return -10;
#else
    return -1;
#endif
}
accelerator_register_t accelerator{editKey,true,nullptr};
#endif

int tabGap(int bar){return std::max(3,bar/7);}
int tabSpace(int bar){return bar+2*tabGap(bar);}
void frame(HDC dc,RECT r){
    if((!side.open && !side.similar && !side.saved) || !side.bar)return;
    r.bottom-=tabSpace(side.bar);
    if(r.bottom<=1 || r.right<=1)return;
#ifdef _WIN32
    auto mix=[](int bg,int fg){return (7*bg+fg)/8;};
    auto color=RGB(mix(GetRValue(side.bg),GetRValue(side.fg)),
                   mix(GetGValue(side.bg),GetGValue(side.fg)),
                   mix(GetBValue(side.bg),GetBValue(side.fg)));
#else
    auto color=GetSysColor(COLOR_3DSHADOW);
#endif
    auto brush=CreateSolidBrush(color);
    auto line=[&](int x,int y,int right,int bottom){
        RECT edge{x,y,right,bottom};
        FillRect(dc,&edge,brush);
    };
    line(0,0,r.right,1);
    line(0,r.bottom-1,r.right,r.bottom);
    line(0,1,1,r.bottom-1);
    line(r.right-1,1,r.right,r.bottom-1);
    DeleteObject(brush);
}

void show(HWND h,bool visible){
    if(bool(IsWindowVisible(h))!=visible)ShowWindow(h,visible?SW_SHOWNA:SW_HIDE);
}
void place(HWND h,int x,int y,int w,int height){
    SetWindowPos(h,nullptr,x,y,std::max(1,w),std::max(1,height),
        SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
}
void message(const char* text){
#ifdef _WIN32
    SetWindowTextW(side.message,audition::decode(text).c_str());
#else
    SetWindowText(side.message,text);
#endif
    show(side.tree,side.open && !*text);
    show(side.message,side.open && *text);
}
// Tree item indices always refer to the English CSV rows. The visible
// label can change without touching selection, expansion or the active CatID.
struct Entry {
    const ucs::Category* category{};
    const ucs::SubCategory* child{};
    const ucs::Label& label() const {
        if(child)return *child;
        return *category;
    }
    const std::string& primary() const {
        return ucs_menu::sideBySide()?label().name:label().text(ucs_menu::language());
    }
    const char* secondary() const {
        if(!category)return nullptr;
        // Only subcategories have a CatID. A category prefix is a search
        // optimization, not an identifier supplied by the workbook.
        if(!ucs_menu::sideBySide())return child?child->catId.c_str():nullptr;
        auto language=ucs_menu::language();
        if(!language)return nullptr;
        const auto& text=label().translations[language-1];
        return text.empty()?nullptr:text.c_str();
    }
};
Entry entry(HTREEITEM item){
    auto index=[](HTREEITEM node){
        TVITEM data{};
        data.hItem=node;
        data.mask=TVIF_HANDLE|TVIF_PARAM;
        return TreeView_GetItem(side.tree,&data)?size_t(data.lParam):size_t(-1);
    };
    auto parent=TreeView_GetParent(side.tree,item);
    auto i=index(parent?parent:item);
    if(i>=catalog.size())return {};
    const auto& category=catalog[i];
    if(!parent)return {&category,nullptr};
    auto j=index(item);
    if(j>=category.children.size())return {};
    return {&category,&category.children[j]};
}
std::string displayName(Entry row){
#ifdef __APPLE__
    // AppKit supplies the outline cell with its string, not its HTREEITEM.
    if(auto right=row.secondary())return row.primary()+"\t"+right;
#endif
    return row.primary();
}
HTREEITEM insert(HTREEITEM parent,Entry source,size_t index){
    auto name=displayName(source);
    TV_INSERTSTRUCT item{};
    item.hParent=parent;
    item.hInsertAfter=TVI_LAST;
    item.item.mask=TVIF_TEXT|TVIF_CHILDREN|TVIF_PARAM;
    item.item.lParam=LPARAM(index);
    item.item.cChildren=parent==TVI_ROOT;
#ifdef _WIN32
    auto label=audition::decode(name.c_str());
    item.item.pszText=label.data();
#else
    item.item.pszText=name.data();
#endif
    return TreeView_InsertItem(side.tree,&item);
}

void activate(HTREEITEM item){
    if(!item || side.updating || !side.open || !side.ready)return;
    auto row=entry(item);
    if(row.category)search_tags::filterUcs(*row.category,row.child);
}

std::string query(){
#ifdef _WIN32
    wchar_t text[512]{};
    GetWindowTextW(side.edit,text,512);
    return silence::utf8(text);
#else
    char text[2048]{};
    GetWindowText(side.edit,text,sizeof(text));
    return text;
#endif
}

bool expanded(HTREEITEM root){
    TVITEM data{};
    data.hItem=root;
    data.mask=TVIF_HANDLE|TVIF_STATE;
    data.stateMask=TVIS_EXPANDED;
    return TreeView_GetItem(side.tree,&data) && (data.state&TVIS_EXPANDED);
}
void restoreTree(){
    if(!deferred || !side.populated || !side.open)return;
    side.updating=true;
    auto& state=*deferred;
    HTREEITEM selected{};
    for(auto root=TreeView_GetRoot(side.tree);root;root=TreeView_GetNextSibling(side.tree,root)){
        auto row=entry(root);
        if(!row.category)continue;
        auto& name=row.category->name;
        bool open=std::find(state.expanded.begin(),state.expanded.end(),name)!=state.expanded.end();
        if(open!=expanded(root))TreeView_Expand(side.tree,root,open?TVE_EXPAND:TVE_COLLAPSE);
        if(name!=state.category)continue;
        if(state.catId.empty())selected=root;
        else for(auto sub=TreeView_GetChild(side.tree,root);sub;sub=TreeView_GetNextSibling(side.tree,sub)){
            auto child=entry(sub).child;
            if(child && child->catId==state.catId){selected=sub;break;}
        }
    }
    if(selected){
        TreeView_SelectItem(side.tree,selected);
        TreeView_EnsureVisible(side.tree,selected);
    }
    deferred.reset();
    side.updating=false;
}
void populate(){
    side.query=query();
    if(deferred && deferred->query!=side.query)deferred.reset();
    if(downloading.valid() && catalog.empty()){message("Downloading UCS...");return;}
    if(!side.ready){message("Loading UCS...");return;}
    if(catalog.empty()){
        message("No readable UCS list.\nChoose Requiem > UCS >\nDownload latest Universal Category List...");
        return;
    }
    auto groups=ucs::filter(catalog,side.query,ucs_menu::language());
    side.updating=true;
    SendMessage(side.tree,WM_SETREDRAW,FALSE,0);
    TreeView_DeleteAllItems(side.tree);
    for(const auto& group:groups){
        const auto& category=catalog[group.category];
        if(auto root=insert(TVI_ROOT,{&category,nullptr},group.category)){
            for(auto j:group.children)insert(root,{&category,&category.children[j]},j);
            if(!side.query.empty())TreeView_Expand(side.tree,root,TVE_EXPAND);
        }
    }
    SendMessage(side.tree,WM_SETREDRAW,TRUE,0);
    if(auto first=TreeView_GetRoot(side.tree))TreeView_EnsureVisible(side.tree,first);
    InvalidateRect(side.tree,nullptr,TRUE);
    message(groups.empty()?"No matches":"");
    side.populated=true;
    side.updating=false;
    if(deferred)restoreTree();
}
void selectPage(int page,bool focus=true){
    if(deferred)deferred->page=page;
    bool open=page==1;
    if(side.open==open && side.similar==(page==2) && side.saved==(page==savedPage))return;
    side.similar=page==2;
    side.saved=page==savedPage;
    side.open=open;
    side.width=0;
    relayout();
    if(side.similar || side.saved)return;
    if(!open){
        InvalidateRect(side.native,nullptr,TRUE);
        if(focus)SetFocus(side.native);
        return;
    }
    if(!side.ready || catalog.empty()){
        side.ready=false;
        if(!pending.valid() && !downloading.valid()){
            try{pending=std::async(std::launch::async,ucs::read,categoryList);}
            catch(...){side.ready=true;}
        }
        populate();
    }else if(!side.populated)populate();
    else message(TreeView_GetRoot(side.tree)?"":"No matches");
    if(focus)SetFocus(side.edit);
}
void tabChanged(){
    int index=TabCtrl_GetCurSel(side.tabs);
    if(index>=0)selectPage(index==savedIndex?savedPage:index);
}
HWND createTabs(){
    auto tabs=sidebar_tabs::create(side.panel,tabsId,"PeekTree","UCS",side.open,similarity::tabLabel);
    if(tabs && saved_searches::enabled())sidebar_tabs::append(tabs,saved_searches::label);
    return tabs;
}
void command(WPARAM w){
    switch(LOWORD(w)){
        case clearId:
#ifdef _WIN32
            SetWindowTextW(side.edit,L"");
#else
            SetWindowText(side.edit,"");
#endif
            if(!side.query.empty())populate();
            SetFocus(side.edit);
            break;
        case foldId:
            side.updating=true;
            for(auto root=TreeView_GetRoot(side.tree);root;root=TreeView_GetNextSibling(side.tree,root))
                TreeView_Expand(side.tree,root,TVE_COLLAPSE);
            side.updating=false;
            break;
        case editId:
#ifdef _WIN32
            if(HIWORD(w)==EN_SETFOCUS || HIWORD(w)==EN_KILLFOCUS)watchSearchEdit(HIWORD(w)==EN_SETFOCUS?side.edit:nullptr);
#endif
            if(HIWORD(w)==EN_CHANGE && side.open && query()!=side.query)populate();
            break;
    }
}
#ifdef _WIN32
void drawSecondaryText(const NMCUSTOMDRAW& draw){
    auto item=reinterpret_cast<HTREEITEM>(draw.dwItemSpec);
    if(side.updating || !item)return;
    auto row=entry(item);
    auto text=row.secondary();
    if(!text)return;
    RECT rect{},client{};
    if(!TreeView_GetItemRect(side.tree,item,&rect,TRUE))return;
    if(TreeView_GetParent(side.tree,item))OffsetRect(&rect,-int(TreeView_GetIndent(side.tree)),0);
    GetClientRect(side.tree,&client);
    int gap=std::max(4,int(rect.bottom-rect.top)/3);
    int edge=client.right-gap,available=edge-rect.left-gap;
    if(available<gap*3)return;
    auto label=audition::decode(text);
    auto dc=draw.hdc;
    int saved=SaveDC(dc);
    SelectObject(dc,HFONT(SendMessage(side.tree,WM_GETFONT,0,0)));
    SetBkMode(dc,TRANSPARENT);
    SIZE size{};
    GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&size);
    int width=std::min(int(size.cx)+2,std::max(available/2,int(edge-rect.right)-gap));
    RECT right{edge-width,rect.top,edge,rect.bottom};
    if(rect.right>right.left-gap){
        // Redraw only overlapping labels, retaining the selection background.
        RECT clear{right.left-gap,rect.top,client.right,rect.bottom};
        FillRect(dc,&clear,side.brush);
        RECT left{rect.left+2,rect.top,clear.left,rect.bottom};
        StretchBlt(dc,left.left,left.top,left.right-left.left,left.bottom-left.top,
                   dc,rect.left+1,rect.top,1,rect.bottom-rect.top,SRCCOPY);
        SetTextColor(dc,(draw.uItemState&CDIS_SELECTED)?GetSysColor(COLOR_HIGHLIGHTTEXT):side.fg);
        DrawTextW(dc,audition::decode(row.primary().c_str()).c_str(),-1,&left,
                  DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    }
    auto blend=[](int a,int b){return (a*7+b*3)/10;};
    SetTextColor(dc,RGB(blend(GetRValue(side.fg),GetRValue(side.bg)),
                        blend(GetGValue(side.fg),GetGValue(side.bg)),
                        blend(GetBValue(side.fg),GetBValue(side.bg))));
    DrawTextW(dc,label.c_str(),-1,&right,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    RestoreDC(dc,saved);
}
LRESULT CALLBACK treeProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    // Match the one-level visual offset applied to subcategory labels.
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONUP || msg==WM_LBUTTONDBLCLK){
        TVHITTESTINFO hit{};
        hit.pt={short(LOWORD(l)),short(HIWORD(l))};
        auto item=TreeView_HitTest(h,&hit);
        if(item && (hit.flags&TVHT_ONITEMRIGHT) && entry(item).secondary()){
            // The translation or CatID belongs to the same native row.
            RECT label{};
            if(TreeView_GetItemRect(h,item,&label,TRUE)){
                l=MAKELPARAM(label.left+1,hit.pt.y);
                hit.flags=TVHT_ONITEMLABEL;
            }
        }else if(item && TreeView_GetParent(h,item)){
            hit.pt.x+=TreeView_GetIndent(h);
            l=MAKELPARAM(hit.pt.x,hit.pt.y);
            item=TreeView_HitTest(h,&hit);
        }
        if(msg==WM_LBUTTONDOWN && item && (hit.flags&(TVHT_ONITEMLABEL|TVHT_ONITEMICON))){
            auto result=DefSubclassProc(h,msg,w,l);
            activate(item);
            return result;
        }
    }
    return DefSubclassProc(h,msg,w,l);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_COMMAND){command(w);return 0;}
    if(msg==WM_NOTIFY && l){
        if(sidebar_tabs::changed(side.tabs,l)){tabChanged();return 0;}
        auto hdr=reinterpret_cast<NMHDR*>(l);
        if(hdr->hwndFrom==side.tree && hdr->code==TVN_SELCHANGED){
            auto event=reinterpret_cast<NMTREEVIEW*>(l);
            if(event->action==TVC_BYKEYBOARD)activate(event->itemNew.hItem);
        }
        if(hdr->hwndFrom==side.tree && hdr->code==NM_CUSTOMDRAW){
            auto& draw=*reinterpret_cast<NMCUSTOMDRAW*>(l);
            auto result=sizes::drawSidebar(draw,DefSubclassProc(h,msg,w,l));
            if(draw.dwDrawStage==CDDS_ITEMPOSTPAINT)drawSecondaryText(draw);
            return result;
        }
    }
    if(msg==WM_ERASEBKGND && side.brush)return 1;
    if(msg==WM_PAINT && side.brush){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        RECT r{};GetClientRect(h,&r);
        FillRect(dc,&r,side.brush);
        frame(dc,r);
        EndPaint(h,&ps);
        return 0;
    }
    if((msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLOREDIT) && side.brush){
        SetBkColor(HDC(w),side.bg);
        SetTextColor(HDC(w),side.fg);
        return LRESULT(side.brush);
    }
    return DefSubclassProc(h,msg,w,l);
}
void theme(){
    auto bg=TreeView_GetBkColor(side.native),fg=TreeView_GetTextColor(side.native);
    if(bg==CLR_NONE)bg=GetSysColor(COLOR_WINDOW);
    if(fg==CLR_NONE)fg=GetSysColor(COLOR_WINDOWTEXT);
    if(side.bg!=bg || side.fg!=fg){
        side.bg=bg;side.fg=fg;
        if(side.brush)DeleteObject(side.brush);
        side.brush=CreateSolidBrush(bg);
        TreeView_SetBkColor(side.tree,bg);
        TreeView_SetTextColor(side.tree,fg);
        TreeView_SetLineColor(side.tree,TreeView_GetLineColor(side.native));
        auto name=GetGValue(bg)<128?L"DarkMode_Explorer":L"Explorer";
        for(auto h:{side.clear,side.fold,side.edit,side.tree})
            SetWindowTheme(h,name,nullptr);
        InvalidateRect(side.panel,nullptr,TRUE);
    }
}
bool create(){
    side.panel=CreateWindowExW(0,L"Static",L"",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
        0,0,0,0,side.owner,HMENU(INT_PTR(panelId)),nullptr,nullptr);
    if(!side.panel || !SetWindowSubclass(side.panel,proc,1,0))return false;
    auto child=[](int id,const wchar_t* type,const wchar_t* label,DWORD style){
        auto h=CreateWindowExW(id==editId?WS_EX_CLIENTEDGE:0,type,label,WS_CHILD|style,0,0,1,1,
                               side.panel,HMENU(INT_PTR(id)),nullptr,nullptr);
        auto font=SendMessage(GetDlgItem(side.owner,1015),WM_GETFONT,0,0);
        SendMessage(h,WM_SETFONT,font?font:LRESULT(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        return h;
    };
    auto style=GetWindowLongPtr(side.native,GWL_STYLE);
    if(!(style&WS_CLIPSIBLINGS)){
        SetWindowLongPtr(side.native,GWL_STYLE,style|WS_CLIPSIBLINGS);
        side.clipAdded=true;
    }
    side.tabs=createTabs();
    side.edit=child(editId,L"Edit",L"",WS_TABSTOP|ES_AUTOHSCROLL);
    side.clear=child(clearId,L"Button",L"Clear",WS_TABSTOP);
    side.fold=child(foldId,L"Button",L"Fold",WS_TABSTOP);
    side.message=child(messageId,L"Static",L"",SS_CENTER|SS_NOPREFIX);
    side.tree=child(treeId,WC_TREEVIEWW,L"",TVS_HASBUTTONS|TVS_HASLINES|TVS_LINESATROOT|
                    TVS_DISABLEDRAGDROP|TVS_SHOWSELALWAYS|WS_TABSTOP);
    if(!side.tree || !SetWindowSubclass(side.tree,treeProc,1,0))return false;
    TreeView_SetExtendedStyle(side.tree,TVS_EX_DOUBLEBUFFER,TVS_EX_DOUBLEBUFFER);
    return side.tabs && side.edit && side.clear && side.fold && side.tree && side.message;
}
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_COMMAND){command(w);return 0;}
    if(msg==WM_NOTIFY && l){
        if(sidebar_tabs::changed(side.tabs,l)){tabChanged();return 0;}
        auto hdr=reinterpret_cast<NMHDR*>(l);
        if(hdr->hwndFrom==side.tree && hdr->code==TVN_SELCHANGED)
            activate(reinterpret_cast<NMTREEVIEW*>(l)->itemNew.hItem);
    }
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        RECT r{};GetClientRect(h,&r);
        SWELL_FillDialogBackground(dc,&r,0);
        frame(dc,r);
        EndPaint(h,&ps);
        return 0;
    }
    return DefWindowProc(h,msg,w,l);
}
bool create(){
    side.panel=SWELL_CreateDialog(nullptr,nullptr,side.owner,(DLGPROC)proc,0);
    if(!side.panel)return false;
    SetWindowLong(side.panel,GWL_ID,panelId);
    side.tabs=createTabs();
    SWELL_MakeSetCurParms(1,1,0,0,side.panel,false,false);
    side.edit=SWELL_MakeEditField(editId,0,0,80,24,0);
    side.clear=SWELL_MakeButton(0,"Clear",clearId,80,0,50,24,0);
    side.fold=SWELL_MakeButton(0,"Fold",foldId,130,0,50,24,0);
    side.message=SWELL_MakeLabel(0,"",messageId,0,25,180,60,0);
    side.tree=SWELL_MakeControl("",treeId,"SysTreeView32",TVS_DISABLEDRAGDROP,0,25,180,160,0);
    return side.tabs && side.edit && side.clear && side.fold && side.tree && side.message;
}
#endif

RECT bounds(HWND window){
    RECT r{};
    if(!window || !GetWindowRect(window,&r))return {};
    POINT a{r.left,r.top},b{r.right,r.bottom};
    ScreenToClient(side.owner,&a);ScreenToClient(side.owner,&b);
    return {a.x,std::min(a.y,b.y),b.x,std::max(a.y,b.y)};
}
void layoutControls(int width,int height,int bar){
    side.width=width;side.height=height;side.bar=bar;
    int tabTop=height-bar-tabGap(bar);
    place(side.tabs,0,tabTop,width,bar);
    show(side.tabs,true);
    InvalidateRect(side.panel,nullptr,TRUE);
    similarity::layout(side.panel,side.similar,width-2,height-tabSpace(bar)-2,bar);
    if(side.saved)saved_searches::open(side.owner);
    saved_searches::layout(side.panel,side.saved,width-2,height-tabSpace(bar)-2,bar);
    for(auto h:{side.edit,side.clear,side.fold})show(h,side.open);
    if(!side.open){
        show(side.tree,false);
        show(side.message,false);
        return;
    }
    int gap=std::max(2,bar/10);
    int inner=width-2*gap;
    int button=std::min(inner/3,bar*2);
    place(side.edit,gap,gap,inner-2*button-2*gap,bar);
    place(side.clear,width-2*button-2*gap,gap,button,bar);
    place(side.fold,width-button-gap,gap,button,bar);
    int top=bar+2*gap;
    for(auto h:{side.tree,side.message})
        place(h,1,top,width-2,height-tabSpace(bar)-top-1);
}
}
#ifdef __linux__
const char* secondaryText(HTREEITEM item,const char*& primary){
    if(side.updating || !item)return nullptr;
    auto row=entry(item);
    if(!row.category)return nullptr;
    primary=row.primary().c_str();
    return row.secondary();
}
#endif
bool columnsReady(){return ucs::columnsReady(config);}
void displayChanged(bool languageChanged){
    if(!side.ready || !side.populated || !side.tree)return;
    if(!side.open){side.populated=false;return;}
    if(languageChanged && !side.query.empty()){populate();return;}
    auto rename=[](HTREEITEM item){
        auto row=entry(item);
        if(!row.category)return;
        TVITEM data{};
        data.mask=TVIF_HANDLE|TVIF_TEXT;
        data.hItem=item;
        auto name=displayName(row);
#ifdef _WIN32
        auto label=audition::decode(name.c_str());
        data.pszText=label.data();
#else
        data.pszText=name.data();
#endif
        TreeView_SetItem(side.tree,&data);
    };
    side.updating=true;
    SendMessage(side.tree,WM_SETREDRAW,FALSE,0);
    for(auto root=TreeView_GetRoot(side.tree);root;root=TreeView_GetNextSibling(side.tree,root)){
        rename(root);
        for(auto sub=TreeView_GetChild(side.tree,root);sub;sub=TreeView_GetNextSibling(side.tree,sub))
            rename(sub);
    }
    SendMessage(side.tree,WM_SETREDRAW,TRUE,0);
    side.updating=false;
    InvalidateRect(side.tree,nullptr,TRUE);
}
void init(reaper_plugin_info_t* info,const char* resourcePath){
    ucs_menu::init(info);
#ifndef _WIN32
    // Media Explorer consumes Space before ordinary accelerators on macOS.
    // editKey passes through all keys outside the focused sidebar field.
    if(info->Register("<accelerator",&accelerator) || info->Register("accelerator",&accelerator))host=info;
#endif
    auto getIni=reinterpret_cast<const char*(*)()>(info->GetFunc("get_ini_file"));
    const char* ini=getIni?getIni():nullptr;
    auto root=std::filesystem::u8path(resourcePath);
    config=ini && *ini?std::filesystem::u8path(ini):root/"reaper.ini";
    categoryList=root/"Requiem"/"Data"/ucs::filename;
}
namespace {
int downloadPrompt(HWND explorer,const char* text,int flags=MB_OK){
#ifdef _WIN32
    return MessageBoxW(explorer,audition::decode(text).c_str(),L"Universal Category List",flags);
#else
    return MessageBox(explorer,text,"Universal Category List",flags);
#endif
}
void finishDownload(HWND explorer){
    // Let an earlier disk read finish before installing the new tree.
    if(!downloading.valid() || pending.valid() ||
       downloading.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    ucs::DownloadResult result;
    try{result=downloading.get();}
    catch(...){result.error="Could not update the Universal Category List.";}
    if(!result.error){
        catalog=std::move(result.catalog);
        side.populated=false;
    }
    side.ready=true;
    if(side.open && (!result.error || catalog.empty()))populate();
    downloadPrompt(explorer,result.error?result.error:
        "The Universal Category List is ready.\n\nSaved to Requiem/Data/_categorylist.csv.");
}
}
void downloadList(HWND explorer){
    if(downloading.valid()){
        downloadPrompt(explorer,"A download is already in progress.");
        return;
    }
    std::error_code ec;
    bool replace=std::filesystem::exists(categoryList,ec);
    if(ec){downloadPrompt(explorer,"Could not access Requiem/Data/_categorylist.csv.");return;}
    if(replace && downloadPrompt(explorer,
        "Requiem/Data/_categorylist.csv already exists.\n\nDownload the latest Universal Category List and replace this file?",
        MB_YESNO)!=IDYES)return;
    try{downloading=std::async(std::launch::async,ucs::download,categoryList,replace);}
    catch(...){downloadPrompt(explorer,"Could not start the download.");return;}
    if(side.open && catalog.empty())populate();
}
void checkColumns(HWND explorer){
    ucs::checkColumns(explorer,config,search_tags::enabled());
}
void relayout(){
    if(!side.panel || side.arranging || !IsWindow(side.native))return;
    side.arranging=true;
    auto r=bounds(side.native);
    const int width=r.right-r.left;
    int bottom=side.inset && r.bottom==side.inset?side.bottom:r.bottom;
    auto search=bounds(GetDlgItem(side.owner,1015));
    const int bar=std::max(20,int(search.bottom-search.top)+2);
    bool visible=IsWindowVisible(side.native) && width>4 && bottom-r.top>=bar*2+tabSpace(bar);
    // Keep the native tree alive behind the UCS page, so REAPER retains
    // the shortcut selection and its own sidebar visibility and splitter.
    side.bottom=bottom;
    side.inset=visible?bottom-tabSpace(bar):0;
    int edge=visible?side.inset:bottom;
    if(edge!=r.bottom)place(side.native,r.left,r.top,width,edge-r.top);
    if(visible){
        int top=(side.open || side.similar || side.saved)?r.top:edge;
        auto old=bounds(side.panel);
        if(old.left!=r.left || old.top!=top || old.right!=r.right || old.bottom!=bottom)
            SetWindowPos(side.panel,HWND_TOP,r.left,top,width,bottom-top,SWP_NOACTIVATE|SWP_NOCOPYBITS);
        show(side.panel,true);
        if(side.width!=width || side.height!=bottom-top || side.bar!=bar){
            layoutControls(width,bottom-top,bar);
#ifdef _WIN32
            RedrawWindow(side.panel,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
#endif
        }
    }else show(side.panel,false);
    side.arranging=false;
}

void watchSearchEdit(HWND edit,void (*submit)()){
    side.input=edit;
    side.submit=submit;
#ifdef _WIN32
    if(edit && !editHook)editHook=SetWindowsHookExW(WH_GETMESSAGE,editMessage,nullptr,GetCurrentThreadId());
    if(!edit && editHook){
        UnhookWindowsHookEx(editHook);
        editHook=nullptr;
    }
#endif
}
void showSimilarity(){
    if(!side.tabs)return;
    TabCtrl_SetCurSel(side.tabs,2);
    selectPage(2);
}
void toggleSavedSearches(){
    saved_searches::toggle();
    if(!side.tabs)return;
    if(saved_searches::enabled())sidebar_tabs::append(side.tabs,saved_searches::label);
    else{
        if(side.saved){
            TabCtrl_SetCurSel(side.tabs,0);
            selectPage(0);
        }
        TabCtrl_DeleteItem(side.tabs,savedIndex);
    }
    InvalidateRect(side.tabs,nullptr,TRUE);
}
State capture(){
    if(deferred)return *deferred;
    State state;
    state.page=side.saved?savedPage:side.similar?2:side.open?1:0;
    if(!side.edit)return state;
    state.query=query();
    if(side.populated && !side.updating){
        if(auto item=TreeView_GetSelection(side.tree)){
            auto row=entry(item);
            if(row.category)state.category=row.category->name;
            if(row.child)state.catId=row.child->catId;
        }
        for(auto root=TreeView_GetRoot(side.tree);root;root=TreeView_GetNextSibling(side.tree,root)){
            if(expanded(root))if(auto category=entry(root).category)state.expanded.push_back(category->name);
        }
    }
    return state;
}
void cancelRestore(){deferred.reset();}
void restore(const State& state){
    saved_searches::cancelRecall();
    deferred=state;
    if(!side.tabs)return;
    int page=state.page==2 && !similarity::tabLabel?0:state.page;
    if(page==savedPage && !saved_searches::enabled())page=0;
    side.query=state.query;
    side.updating=true;
#ifdef _WIN32
    SetWindowTextW(side.edit,audition::decode(state.query.c_str()).c_str());
#else
    SetWindowText(side.edit,state.query.c_str());
#endif
    side.updating=false;
    side.populated=false;
    side.filtered=search_tags::filteringUcs();
    TabCtrl_SetCurSel(side.tabs,page==savedPage?savedIndex:page);
    bool alreadyOpen=side.open && page==1;
    selectPage(page,false);
#ifdef __linux__
    side.repaintSaved=side.saved;
#endif
    if(alreadyOpen)populate();
}
void update(HWND explorer){
    auto tree=GetDlgItem(explorer,1000);
    if(side.owner!=explorer || side.native!=tree)detach();
#ifdef __linux__
    // SWELL repaints the underlying native tree on focus and tab changes.
    // Redraw the saved list once after the native paint has finished.
    auto focus=side.saved?GetFocus():nullptr;
    if(side.saved && (side.repaintSaved || focus!=side.lastFocus))saved_searches::refresh();
    side.lastFocus=focus;
    side.repaintSaved=false;
#endif
    if(saved_searches::enabled())saved_searches::update(explorer);
    if(pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{catalog=pending.get();}catch(...){catalog.clear();}
        side.ready=true;
        if(side.open)populate();
    }
    finishDownload(explorer);
    if(!tree)return;
    if(!side.panel){
        if(!IsWindowVisible(tree))return;
        side.owner=explorer;
        side.native=tree;
        if(!create()){detach();return;}
        sizes::setUcsTree(side.tree);
        if(deferred)restore(*deferred);
    }
#ifdef _WIN32
    theme();
#endif
    relayout();
    // SWELL only notifies on a changed selection. After removing a tag,
    // allow another click on the same row to apply it again.
    auto filtered=search_tags::filteringUcs();
    if(side.filtered && !filtered && TreeView_GetSelection(side.tree)){
#ifdef __APPLE__
        deselectUcs(side.tree);
#else
        TreeView_SelectItem(side.tree,nullptr);
#endif
    }
    side.filtered=filtered;
}
void detach(){
    if(side.arranging || !side.owner)return;
    cancelRestore();
    side.arranging=true;
#ifdef _WIN32
    watchSearchEdit(nullptr);
#endif
    similarity::detach();
    saved_searches::reset();
    sizes::setUcsTree(nullptr);
    if(side.panel && IsWindow(side.panel))DestroyWindow(side.panel);
    if(side.inset && side.native && IsWindow(side.native)){
        auto r=bounds(side.native);
        if(r.bottom==side.inset)place(side.native,r.left,r.top,r.right-r.left,side.bottom-r.top);
    }
#ifdef _WIN32
    if(side.clipAdded && IsWindow(side.native))
        SetWindowLongPtr(side.native,GWL_STYLE,GetWindowLongPtr(side.native,GWL_STYLE)&~WS_CLIPSIBLINGS);
    if(side.brush)DeleteObject(side.brush);
#endif
    side={};
}
void shutdown(){
#ifndef _WIN32
    if(host)host->Register("-accelerator",&accelerator);
    host=nullptr;
#endif
    detach();
    similarity::shutdown();
    if(pending.valid())pending.wait();
    if(downloading.valid())downloading.wait();
}
}
