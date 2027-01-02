#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include "reaper_plugin.h"
#include "audition.hpp"
#include "waveform_mask.hpp"
#include "columns.hpp"
#include "computer_tree.hpp"
#include "artwork.hpp"
#include "preview_panel.hpp"
#include "preview_path.hpp"
#include "search_tags.hpp"
#include "search_translation.hpp"
#include "ai_sound_search.hpp"
#include "sidebar.hpp"
#include "saved_searches.hpp"
#include "browser_tabs.hpp"
#include "right_sidebar.hpp"
#include "ucs_menu.hpp"
#include "artwork_menu.hpp"
#include "similarity.hpp"
#include "preview_io.hpp"
#include "sizes.hpp"
#include "module.hpp"
#include "rows.hpp"
#include "preview_segments.hpp"
#include "silence.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
constexpr UINT_PTR hookId = 0x524d5743;
constexpr UINT_PTR cursorTimerId = 0x524d5744;
constexpr WPARAM nativeWaveClick = 0x80000000;
constexpr int padding = 3;
constexpr wchar_t extensionTitle[] = L"Requiem";

constexpr char settingsSection[] = "Requiem";
constexpr wchar_t skipSilenceTitle[] = L"Skip silence during preview";
constexpr wchar_t dragSegmentsTitle[] = L"Drag audio segments";
using namespace media;
UINT gapIndex=0; // All detected silence, or one of the duration presets.
UINT thresholdIndex{};
bool fromStart=true;

requiem::PeakCache peaks;
requiem::RowResolver resolver;
requiem::RowResolver::ToggleState toggleState{};
const char* (*getSetting)(const char*,const char*){};
void (*setSetting)(const char*,const char*,const char*,bool){};
int (*getThemeColor)(const char*,int){};
std::wstring resourcePath;
HWND explorer{}, list{};
HMENU explorerMenuBar{}, waveformMenu{};
int& waveColumn=waveform.index;
DWORD addedListStyles{};

bool changing{}, dirty = true, refreshPending{}, disabled{}, auditionReady{}, skipSilence=true;
bool peaksNeedRows{};
bool cursorTimerRunning{};
bool dragSegments{}, segmentDropReady{};
int boundFirst=-1,boundEnd=-1;
ULONGLONG lastScan{}, lastRows{};
requiem::WaveformMasks masks;
struct DisplayRow { int index; std::wstring path; uint64_t paintedRevision{}; };
std::vector<DisplayRow> visible;
std::optional<audition::Cursor> playing;
struct Press {
    HWND window{};
    POINT point{};
    int row=-1;
    std::wstring path;
    WPARAM keys{};
    bool doubleClick{}, moved{};
};
Press press;
struct PlayedClick { HWND window{}; int row=-1; std::wstring path; ULONGLONG when{}; };
PlayedClick lastPlayedClick;
struct ExplorerPopup {
    HHOOK filter{};
    HMENU checkboxMenu{},sortMenu{};
    UINT selectedCommand{};
} explorerPopup;

bool windowClass(HWND h, const wchar_t* name) {
    wchar_t buf[96]{};
    return GetClassNameW(h,buf,96) && !lstrcmpiW(buf,name);
}
BOOL CALLBACK locate(HWND h, LPARAM arg) {
    if (windowClass(h,L"REAPERMediaExplorerMainwnd") && IsWindowVisible(h)) {
        *reinterpret_cast<HWND*>(arg)=h;
        return FALSE;
    }
    return TRUE;
}
BOOL CALLBACK locateRoot(HWND h,LPARAM arg) {
    if (!locate(h,arg)) return FALSE;
    EnumChildWindows(h,locate,arg);
    return !*reinterpret_cast<HWND*>(arg);
}
HWND header() { return list ? ListView_GetHeader(list) : nullptr; }
bool details(HWND h) {
    return h && windowClass(h,WC_LISTVIEWW) && ListView_GetView(h)==LV_VIEW_DETAILS
        && IsWindowVisible(h) && IsWindowVisible(ListView_GetHeader(h));
}
std::wstring label(const ExtraColumn& c){return std::wstring(c.name,c.name+strlen(c.name));}
bool tagged(const ExtraColumn& c,int index) {
    HDITEMW item{}; item.mask=HDI_LPARAM;
    return index>=0 && Header_GetItem(header(),index,&item) && item.lParam==reinterpret_cast<LPARAM>(&c);
}
bool cell(int row, RECT& rect) {
    if (waveColumn<0 || row<0 || !ListView_GetSubItemRect(list,row,waveColumn,LVIR_BOUNDS,&rect)) return false;
    return rect.right-rect.left>padding*2+1 && rect.bottom>rect.top;
}
bool waveformPoint(POINT pt) {
    RECT column{},client{};
    HWND hd=header();
    if(!Header_GetItemRect(hd,waveColumn,&column) || !GetClientRect(list,&client) || !PtInRect(&client,pt))
        return false;
    MapWindowPoints(hd,list,reinterpret_cast<POINT*>(&column),2);
    if(pt.x<column.left || pt.x>=column.right) return false;
    if(pt.y>=column.bottom) return true;
    // In a compact Explorer the first row can begin at client y=0 even
    // though the header still reports its nominal height.
    LVHITTESTINFO hit{};
    hit.pt=pt;
    const int row=ListView_SubItemHitTest(list,&hit);
    RECT rect{};
    return hit.iSubItem==waveColumn && cell(row,rect) && PtInRect(&rect,pt);
}
void setArrow() { SetCursor(LoadCursorW(nullptr,IDC_ARROW)); }
DisplayRow* display(int row) {
    if (visible.empty() || row<visible.front().index) return nullptr;
    auto offset=static_cast<size_t>(row-visible.front().index);
    return offset<visible.size() && visible[offset].index==row ? &visible[offset] : nullptr;
}
void clearPress() {
    HWND old=press.window;
    press={};
    if (old && GetCapture()==old) ReleaseCapture();
}
void forgetRows() {
    dirty=true;
    visible.clear();
}

void rememberOrder() {
    if(!setSetting || !list)return;
    for(auto column:listColumns)if(tagged(*column,column->index)) {
        auto& c=*column;
        HDITEMW item{};item.mask=HDI_ORDER;
        if(Header_GetItem(header(),c.index,&item) && item.iOrder>=0 && item.iOrder!=c.lastPosition) {
            c.position=c.lastPosition=item.iOrder;
            setSetting(settingsSection,c.orderKey,std::to_string(c.position).c_str(),true);
        }
    }
}
void removeColumns() {
    if(changing)return;
    changing=true;
    if(cursorTimerRunning){KillTimer(list,cursorTimerId);cursorTimerRunning=false;}
    playing.reset();
    if(list && IsWindow(list) && anyColumn()){
        audition::cancelSeek();
        rememberOrder();
        // A native rebuild can move the subitems. Only delete tagged headers.
        for(int i=Header_GetItemCount(header())-1;i>=0;--i)
            for(auto c:listColumns)if(tagged(*c,i)){ListView_DeleteColumn(list,i);break;}
    }
    for(auto c:listColumns)c->index=c->lastPosition=-1;
    if(list && addedListStyles)ListView_SetExtendedListViewStyleEx(list,addedListStyles,0);
    addedListStyles=0;
    clearPress();lastPlayedClick={};forgetRows();
    if(waveform.hidden)masks.clear();
    peaks.setVisible({});covers::visible({});
    changing=false;
}
bool addColumns() {
    int count=Header_GetItemCount(header());
    if(count<1 || count>512)return false;
    std::vector<int> order(count);
    if(!ListView_GetColumnOrderArray(list,count,order.data()))return false;
    changing=true;
    bool ok=true;
    for(auto* c:insertionOrder())if(!c->hidden) {
        auto title=label(*c);
        LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;
        col.pszText=title.data();col.cx=MulDiv(c->width,GetDpiForWindow(list),96);col.iSubItem=count;
        int index=ListView_InsertColumn(list,count,&col);
        HDITEMW marker{};marker.mask=HDI_LPARAM;marker.lParam=reinterpret_cast<LPARAM>(c);
        if(index!=count || !Header_SetItem(header(),index,&marker)) {
            if(index>=0)ListView_DeleteColumn(list,index);
            ok=false;break;
        }
        c->index=index;
        order.insert(order.begin()+std::min(c->position,count),index);
        ++count;
    }
    if(ok && anyColumn())ok=ListView_SetColumnOrderArray(list,count,order.data())!=FALSE;
    if(ok && anyColumn()){
        for(auto c:listColumns)if(c->index>=0)
            c->lastPosition=int(std::find(order.begin(),order.end(),c->index)-order.begin());
        constexpr DWORD styles=LVS_EX_HEADERDRAGDROP|LVS_EX_DOUBLEBUFFER;
        addedListStyles=styles&~ListView_GetExtendedListViewStyle(list);
        if(addedListStyles)ListView_SetExtendedListViewStyleEx(list,addedListStyles,addedListStyles);
    }
    changing=false;dirty=true;
    if(!ok)removeColumns();
    return ok && anyColumn();
}
void toggleColumn(ExtraColumn&);

void updatePreviewSegments(HWND h) {
    const int bg=h && skipSilence && getThemeColor?getThemeColor("col_mi_bg",0):-1;
    preview_segments::update(h,dragSegments,bg<0?GetSysColor(COLOR_WINDOW):COLORREF(bg));
}
bool isGapCommand(UINT id) { return id>=firstGapId && id-firstGapId<=std::size(minima); }
bool isRequiemCommand(UINT id) {
    return id==toggleWaveformId || id==toggleSilenceId || id==toggleSegmentsId ||
           id==toggleArtworkId || id==previewArtworkId || id==previewRadarId || id==previewPathId || id==sortArtworkId || id==fileGridId ||
           id==searchTagsId || id==enableTabsId || id==savedSearchesId || id==rightSidebarId || translate::owns(id) || sound_search::owns(id) || similarity::owns(id) || artwork_menu::owns(id) || ucs_menu::owns(id) || id==toggleFromStartId || id==sizesId || id==computer_tree::command ||
           isGapCommand(id) || isThresholdCommand(id);
}
int childPosition(HMENU menu,UINT firstId) {
    for(int i=0,count=GetMenuItemCount(menu);i<count;++i) {
        const HMENU child=GetSubMenu(menu,i);
        if(child && GetMenuItemID(child,0)==firstId) return i;
    }
    return -1;
}
HMENU childMenu(HMENU menu,UINT firstId) {
    const int index=childPosition(menu,firstId);
    return index<0?nullptr:GetSubMenu(menu,index);
}
HMENU gapMenu(HMENU menu) { return childMenu(menu,firstGapId); }
HMENU thresholdMenu(HMENU menu) { return childMenu(menu,firstThresholdId); }
void checkPreset(HMENU sub,UINT base) {
    const UINT selected=base==firstThresholdId?thresholdIndex:gapIndex;
    for(int i=0,count=GetMenuItemCount(sub);i<count;++i)
        CheckMenuItem(sub,base+i,MF_BYCOMMAND|(UINT(i)==selected?MF_CHECKED:MF_UNCHECKED));
}
void presetMenu(HMENU menu,bool enabled,UINT position,UINT base,const wchar_t* label) {
    const int index=childPosition(menu,base);
    HMENU sub=index>=0?GetSubMenu(menu,index):nullptr;
    if(!sub) {
        sub=CreatePopupMenu();
        if(!sub) return;
        const UINT count=base==firstThresholdId?std::size(silenceThresholds):std::size(minima)+1;
        for(UINT i=0;i<count;++i) {
            const std::wstring text=base==firstThresholdId?std::to_wstring(silenceThresholds[i])+L" dBFS":
                                    i==0?L"Any detected silence":minima[i-1].label;
            if(!AppendMenuW(sub,MF_STRING,base+i,text.c_str())) {
                DestroyMenu(sub);
                return;
            }
        }
        if(!InsertMenuW(menu,position,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(sub),label)) {
            DestroyMenu(sub);
            return;
        }
    }
    EnableMenuItem(menu,index>=0?UINT(index):position,MF_BYPOSITION|(enabled?MF_ENABLED:MF_GRAYED));
    checkPreset(sub,base);
}
void updateSilenceMenu(HMENU menu) {
    presetMenu(menu,skipSilence,UINT(extras.size()+6),firstGapId,L"Minimum silence to skip");
    presetMenu(menu,skipSilence,UINT(extras.size()+7),firstThresholdId,L"Silence threshold");
    if(GetMenuState(menu,toggleFromStartId,MF_BYCOMMAND)==UINT(-1))
        AppendMenuW(menu,MF_STRING,toggleFromStartId,L"Play from segment start on click");
    EnableMenuItem(menu,toggleSegmentsId,MF_BYCOMMAND|((skipSilence && segmentDropReady)?MF_ENABLED:MF_GRAYED));
    EnableMenuItem(menu,toggleFromStartId,MF_BYCOMMAND|((skipSilence && dragSegments)?MF_ENABLED:MF_GRAYED));
    CheckMenuItem(menu,toggleFromStartId,MF_BYCOMMAND|(fromStart?MF_CHECKED:MF_UNCHECKED));
}
void updateRequiemChecks(HMENU menu) {
    for(auto& c:extras)CheckMenuItem(menu,c.command,MF_BYCOMMAND|(c.hidden?MF_UNCHECKED:MF_CHECKED));
    if(GetMenuState(menu,previewArtworkId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,previewArtworkId,MF_BYCOMMAND|(preview_panel::artwork()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,previewRadarId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,previewRadarId,MF_BYCOMMAND|(preview_panel::radar()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,previewPathId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,previewPathId,MF_BYCOMMAND|(preview_path::enabled?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,computer_tree::command,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,computer_tree::command,MF_BYCOMMAND|(computer_tree::enabled?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,fileGridId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,fileGridId,MF_BYCOMMAND|(fileGrid?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,rightSidebarId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,rightSidebarId,MF_BYCOMMAND|(right_sidebar::enabled()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,searchTagsId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,searchTagsId,MF_BYCOMMAND|(search_tags::enabled()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,enableTabsId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,enableTabsId,MF_BYCOMMAND|(browser_tabs::enabled()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,savedSearchesId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,savedSearchesId,MF_BYCOMMAND|(saved_searches::enabled()?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,toggleSilenceId,MF_BYCOMMAND)!=UINT(-1))
        CheckMenuItem(menu,toggleSilenceId,MF_BYCOMMAND|(skipSilence?MF_CHECKED:MF_UNCHECKED));
    if(GetMenuState(menu,toggleSegmentsId,MF_BYCOMMAND)!=UINT(-1)) {
        CheckMenuItem(menu,toggleSegmentsId,MF_BYCOMMAND|(dragSegments?MF_CHECKED:MF_UNCHECKED));
        updateSilenceMenu(menu);
    }
}
bool appendRequiemItems(HMENU menu) {
    for(auto& c:extras)if(!AppendMenuW(menu,MF_STRING|(c.hidden?MF_UNCHECKED:MF_CHECKED),c.command,
        audition::decode(c.menuLabel().c_str()).c_str()))return false;
    const bool ok=AppendMenuW(menu,MF_STRING|(preview_panel::artwork()?MF_CHECKED:MF_UNCHECKED),
                    previewArtworkId,L"Show artwork in preview") &&
        AppendMenuW(menu,MF_STRING|(preview_panel::radar()?MF_CHECKED:MF_UNCHECKED),
                    previewRadarId,L"Show radar overview in preview") &&
        AppendMenuW(menu,MF_STRING|(preview_path::enabled?MF_CHECKED:MF_UNCHECKED),
                    previewPathId,L"Show preview file path") &&
        AppendMenuW(menu,MF_STRING|(right_sidebar::enabled()?MF_CHECKED:MF_UNCHECKED),
                    rightSidebarId,L"Show right sidebar") &&
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr) &&
        AppendMenuW(menu,MF_STRING|(skipSilence?MF_CHECKED:MF_UNCHECKED),toggleSilenceId,skipSilenceTitle) &&
        AppendMenuW(menu,MF_STRING|(dragSegments?MF_CHECKED:MF_UNCHECKED)|
            (segmentDropReady?MF_ENABLED:MF_GRAYED),toggleSegmentsId,dragSegmentsTitle);
    if(ok) updateSilenceMenu(menu);
    return ok && AppendMenuW(menu,MF_SEPARATOR,0,nullptr) &&
        AppendMenuW(menu,MF_STRING|(computer_tree::enabled?MF_CHECKED:MF_UNCHECKED),
                    computer_tree::command,L"Show drives under My Computer") &&
        AppendMenuW(menu,MF_STRING|(search_tags::enabled()?MF_CHECKED:MF_UNCHECKED),
                    searchTagsId,audition::decode(search_tags::menuLabel).c_str()) &&
        AppendMenuW(menu,MF_STRING|(browser_tabs::enabled()?MF_CHECKED:MF_UNCHECKED),
                    enableTabsId,L"Enable Tabs") &&
        AppendMenuW(menu,MF_STRING|(saved_searches::enabled()?MF_CHECKED:MF_UNCHECKED),
                    savedSearchesId,L"Save Searches") &&
        sound_search::append(menu) && similarity::append(menu) && artwork_menu::append(menu) && ucs_menu::append(menu) &&
        AppendMenuW(menu,MF_STRING|(fileGrid?MF_CHECKED:MF_UNCHECKED),
                    fileGridId,L"Show grid lines in file list") &&
        AppendMenuW(menu,MF_STRING,sizesId,L"Row height and text size...");
}

int waveformMenuPosition() {
    if(!waveformMenu) return -1;
    for(int i=0,count=GetMenuItemCount(explorerMenuBar);i<count;++i)
        if(GetSubMenu(explorerMenuBar,i)==waveformMenu) return i;
    return -1;
}
void updateWaveformMenuCheck() {
    if(waveformMenuPosition()>=0) updateRequiemChecks(waveformMenu);
}
void removeWaveformMenu() {
    const int index=waveformMenuPosition();
    if(index>=0 && DeleteMenu(explorerMenuBar,index,MF_BYPOSITION) &&
       GetMenu(explorer)==explorerMenuBar) DrawMenuBar(explorer);
    explorerMenuBar=waveformMenu=nullptr;
}
void attachWaveformMenu() {
    const HMENU bar=GetMenu(explorer);
    if(bar==explorerMenuBar && waveformMenuPosition()>=0) return;
    removeWaveformMenu();
    // Docked Explorer windows can omit their menu bar. Leave their layout
    // alone and keep the header menu available in Details mode.
    const int count=bar?GetMenuItemCount(bar):0;
    if(count<=0) return;
    int position=count;
    for(int i=0;i<count;++i) {
        wchar_t title[84]{};
        GetMenuStringW(bar,i,title,84,MF_BYPOSITION);
        if(!lstrcmpiW(title,L"Options") || !lstrcmpiW(title,L"&Options")) {
            position=i+1;
            break;
        }
    }
    const HMENU popup=CreatePopupMenu();
    if(!popup) return;
    if(!appendRequiemItems(popup) ||
       !InsertMenuW(bar,position,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(popup),L"&Requiem")) {
        DestroyMenu(popup);
        return;
    }
    explorerMenuBar=bar;
    waveformMenu=popup;
    updateWaveformMenuCheck();
    DrawMenuBar(explorer);
}

void clearExplorerPopup() {
    if(explorerPopup.filter) UnhookWindowsHookEx(explorerPopup.filter);
    explorerPopup={};
}
bool hasImageColumn(){
    return list && Header_GetItemCount(header())>imageSubitem && !extensionAt(imageSubitem);
}
bool addSortItem(HMENU menu) {
    if(!menu || !hasImageColumn())return false;
    for(int i=0;i<GetMenuItemCount(menu);++i)if(GetMenuItemID(menu,i)==nativeSortImage) {
        auto state=GetMenuState(menu,i,MF_BYPOSITION)&(MF_CHECKED|MF_GRAYED);
        if(GetMenuState(menu,sortArtworkId,MF_BYCOMMAND)==UINT(-1))
            InsertMenuW(menu,i+1,MF_BYPOSITION|MF_STRING|state,sortArtworkId,L"Artwork");
        else CheckMenuItem(menu,sortArtworkId,MF_BYCOMMAND|(state&MF_CHECKED));
        return true;
    }
    return false;
}
void addPopupWaveformMenu(HMENU menu) {
    for(int i=0;i<GetMenuItemCount(menu);++i) {
        HMENU sub=GetSubMenu(menu,i);
        if(addSortItem(sub))explorerPopup.sortMenu=sub;
        if(!sub || GetMenuState(sub,10010000,MF_BYCOMMAND)==UINT(-1) ||
                   GetMenuState(sub,10010001,MF_BYCOMMAND)==UINT(-1))continue;
        for(size_t j=0;j<extras.size();++j) {
            auto& c=extras[j];
            if(GetMenuState(sub,c.command,MF_BYCOMMAND)==UINT(-1))
                InsertMenuW(sub,UINT(j),MF_BYPOSITION|MF_STRING,c.command,label(c).c_str());
        }
        updateRequiemChecks(sub);
        explorerPopup.checkboxMenu=sub;
    }
    if(explorerPopup.checkboxMenu){
        // The host offers "Move column" even for unknown subitems and uses
        // a null label for them. Never dispatch that native command for ours.
        for(auto c:listColumns)if(c->index>=0)DeleteMenu(menu,10040000+c->index,MF_BYCOMMAND);
        return;
    }
    // REAPER reuses the context menu across openings, even after redocking.
    // Only the input hook and selection state are local to one menu loop.
    for(int i=0;i<GetMenuItemCount(menu);++i) {
        HMENU sub=GetSubMenu(menu,i);
        if(!sub || GetMenuItemID(sub,0)!=toggleWaveformId ||
           GetMenuState(sub,toggleSegmentsId,MF_BYCOMMAND)==UINT(-1))continue;
        wchar_t title[84]{};
        GetMenuStringW(menu,i,title,84,MF_BYPOSITION);
        if(lstrcmpW(title,extensionTitle))continue;
        if(!explorerPopup.checkboxMenu)explorerPopup.checkboxMenu=sub;
        else if(DeleteMenu(menu,i,MF_BYPOSITION))--i;
    }
    if(explorerPopup.checkboxMenu){
        updateRequiemChecks(explorerPopup.checkboxMenu);
        return;
    }
    // The Explorer's general popup exposes Show and Options as siblings.
    // Insert beside Options, outside its native submenu.
    constexpr UINT startOnBarCommand=42171;
    for(int i=0,count=GetMenuItemCount(menu);i<count;++i) {
        const HMENU options=GetSubMenu(menu,i);
        if(!options) continue;
        wchar_t title[84]{};
        GetMenuStringW(menu,i,title,84,MF_BYPOSITION);
        if(lstrcmpiW(title,L"Options") && lstrcmpiW(title,L"&Options") &&
           GetMenuState(options,startOnBarCommand,MF_BYCOMMAND)==UINT(-1)) continue;
        const HMENU popup=CreatePopupMenu();
        if(!popup) return;
        if(appendRequiemItems(popup) &&
           InsertMenuW(menu,i+1,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(popup),extensionTitle)) {
            explorerPopup.checkboxMenu=popup;
        } else DestroyMenu(popup);
        return;
    }
}
LRESULT CALLBACK explorerPopupInput(int code,WPARAM w,LPARAM l) {
    if(code==MSGF_MENU && explorerPopup.checkboxMenu) {
        const auto& msg=*reinterpret_cast<const MSG*>(l);
        UINT command=msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN ? explorerPopup.selectedCommand : 0;
        if(msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP) {
            for(auto menu:{sound_search::submenu(explorerPopup.checkboxMenu),similarity::submenu(explorerPopup.checkboxMenu),
                           artwork_menu::submenu(explorerPopup.checkboxMenu),ucs_menu::languageMenu(explorerPopup.checkboxMenu),ucs_menu::submenu(explorerPopup.checkboxMenu),
                           gapMenu(explorerPopup.checkboxMenu),thresholdMenu(explorerPopup.checkboxMenu),
                           explorerPopup.sortMenu,explorerPopup.checkboxMenu}) {
                if(!menu) continue;
                int item=MenuItemFromPoint(nullptr,menu,msg.pt);
                if(item>=0) {command=GetMenuItemID(menu,item);break;}
            }
        }
        // REAPER tracks this popup with TPM_RETURNCMD. Handle our item in the
        // menu loop and let REAPER continue to receive its own command IDs.
        if(isRequiemCommand(command) && EndMenu()) {
            PostMessageW(explorer,WM_COMMAND,command,0);
            return 1;
        }
    }
    return CallNextHookEx(explorerPopup.filter,code,w,l);
}
bool bindRows(bool refresh=false) {
    const int count=ListView_GetItemCount(list);
    const int first=std::max(0,ListView_GetTopIndex(list));
    const int last=std::min(count,first+std::clamp(ListView_GetCountPerPage(list)+2,1,512));
    if(!refresh && !dirty && first==boundFirst && last==boundEnd) return false;
    boundFirst=first;
    boundEnd=last;
    std::vector<DisplayRow> next;
    resolver.refresh();
    RECT bounds{}; GetClientRect(list,&bounds);
    bool changed=dirty;
    for(int i=first;i<last;++i) {
        RECT r{};
        if(!ListView_GetItemRect(list,i,&r,LVIR_BOUNDS) || r.top>=bounds.bottom)break;
        std::wstring path=resolver.path(i);
        auto* previous=display(i);
        if (!previous || previous->path!=path) changed=true;
        auto revision=previous && previous->path==path?previous->paintedRevision:0;
        next.push_back({i,std::move(path),revision});
    }
    if(next.size()!=visible.size()) changed=true;
    visible.swap(next); dirty=false;
    peaksNeedRows|=changed;
    return changed;
}
void invalidateColumn(int index) {
    if(index<0)return;
    RECT col{},bounds{};
    if(Header_GetItemRect(header(),index,&col) && GetClientRect(list,&bounds)) {
        MapWindowPoints(header(),list,reinterpret_cast<POINT*>(&col),2);
        col.top=0; col.bottom=bounds.bottom;
        InvalidateRect(list,&col,FALSE);
    }
}
bool samePath(const std::wstring& a,const std::wstring& b) {
    return !a.empty() && !b.empty() && CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
int cursorX(const RECT& r,double f) {
    return r.left+padding+static_cast<int>(std::lround(std::clamp(f,0.,1.)*(r.right-r.left-2*padding-1)));
}
double waveformFraction(const RECT& r,int x) {
    return static_cast<double>(x-r.left-padding)/(r.right-r.left-2*padding-1);
}
void updateCursor() {
    auto current=audition::cursor(explorer);
    for(const auto& row:visible) {
        const bool had=playing && samePath(row.path,playing->path);
        const bool has=current && samePath(row.path,current->path);
        if(!had && !has) continue;
        RECT r{};
        if(!cell(row.index,r)) continue;
        const int before=had?cursorX(r,playing->fraction):0;
        const int after=has?cursorX(r,current->fraction):0;
        if(had && has && before==after) continue;
        if(had) {
            const RECT strip{before-1,r.top,before+2,r.bottom};
            InvalidateRect(list,&strip,FALSE);
        }
        if(has) {
            const RECT strip{after-1,r.top,after+2,r.bottom};
            InvalidateRect(list,&strip,FALSE);
        }
    }
    playing=std::move(current);
    if(playing && !cursorTimerRunning) cursorTimerRunning=SetTimer(list,cursorTimerId,15,nullptr)!=0;
    else if(!playing && cursorTimerRunning) {
        KillTimer(list,cursorTimerId);
        cursorTimerRunning=false;
    }
}
COLORREF listColor(COLORREF color,int fallback) {
    return color==CLR_DEFAULT || color==CLR_NONE ? GetSysColor(fallback) : color;
}
COLORREF selectedInk(COLORREF bg) {
    auto themeInk=[](const char* key,int fallback) {
        const int themed=getThemeColor?getThemeColor(key,0):-1;
        return themed<0?GetSysColor(fallback):COLORREF(themed);
    };
    const auto active=themeInk("genlist_selfg",COLOR_HIGHLIGHTTEXT);
    const auto inactive=themeInk("genlist_seliafg",COLOR_WINDOWTEXT);
    const auto focus=GetFocus();
    if(focus==list) return active;
    if(focus==GetDlgItem(explorer,1046)) return inactive;
    // Transport controls can leave focus outside the list while REAPER
    // paints a muted selection. Choose ink against the background it painted.
    auto brightness=[](COLORREF color) {
        return 299*GetRValue(color)+587*GetGValue(color)+114*GetBValue(color);
    };
    return abs(brightness(bg)-brightness(active))>abs(brightness(bg)-brightness(inactive))?active:inactive;
}
// A scrolled list may retain already-painted pixels in the post-paint
// region. Blend against the row margin once, never against the previous
// waveform. Keep the row border, native grid and cursor out of the mask.
struct WaveSurface {
    std::vector<uint32_t> pixels;
    std::array<uint32_t,256> palette{};
    COLORREF ink{CLR_INVALID},paper{CLR_INVALID};

    void paint(HDC dc,const RECT& r,const requiem::WaveformMask& mask,COLORREF text,bool selected){
        RECT clip{};
        if(GetClipBox(dc,&clip)<=NULLREGION)return;
        const int x=r.left+padding,y=r.top;
        const int left=std::max(0,int(clip.left)-x),right=std::min(mask.width,int(clip.right)-x);
        const int top=std::max(1,int(clip.top)-y),bottom=std::min(mask.height-1,int(clip.bottom)-y);
        if(left>=right || top>=bottom)return;
        // Narrow cursor updates or horizontal scrolling can clip the margins.
        const int middle=y+(top+bottom)/2;
        auto bg=GetPixel(dc,x-1,middle);
        if(bg==CLR_INVALID)bg=GetPixel(dc,x+mask.width,middle);
        if(bg==CLR_INVALID)bg=GetPixel(dc,x+left,y);
        if(bg==CLR_INVALID)bg=listColor(ListView_GetBkColor(list),COLOR_WINDOW);
        if(selected)text=selectedInk(bg);
        if(ink!=text || paper!=bg){
            ink=text;paper=bg;
            for(unsigned a=0;a<256;++a){
                auto mix=[a](unsigned fg,unsigned bg){return (fg*a+bg*(255-a)+127)/255;};
                palette[a]=(mix(GetRValue(ink),GetRValue(paper))<<16)|
                           (mix(GetGValue(ink),GetGValue(paper))<<8)|mix(GetBValue(ink),GetBValue(paper));
            }
        }
        const int w=right-left,h=bottom-top;
        pixels.resize(size_t(w)*h);
        for(int v=0;v<h;++v){
            const auto* alpha=mask.alpha.data()+(v+top)*mask.width+left;
            for(int u=0;u<w;++u)pixels[v*w+u]=palette[alpha[u]];
        }
        BITMAPINFO dib{};
        auto& info=dib.bmiHeader;
        info.biSize=sizeof(info);info.biWidth=w;info.biHeight=-h;
        info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
        SetDIBitsToDevice(dc,x+left,y+top,w,h,0,0,0,h,pixels.data(),&dib,DIB_RGB_COLORS);
    }
} waveSurface;
void draw(HDC dc,int row,const RECT& r,COLORREF text) {
    const int saved=SaveDC(dc);
    if(!saved) return;
    IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);
    auto* item=display(row);
    const auto* wave=item && !item->path.empty()?peaks.find(item->path):nullptr;
    const auto* mask=masks.get(wave,r.right-r.left-2*padding,r.bottom-r.top);
    if(item)item->paintedRevision=wave?wave->revision:0;
    if(mask){
        const bool selected=(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED)!=0;
        waveSurface.paint(dc,r,*mask,text,selected);
    }
    if(mask && playing && std::isfinite(playing->fraction) && samePath(item->path,playing->path)) {
        int x=cursorX(r,playing->fraction);
        SelectObject(dc,GetStockObject(DC_PEN));
        // The native Media Explorer preview uses its grid/markers color
        // for the moving play cursor as well.
        const int themed=getThemeColor?getThemeColor("explorer_grid",0):-1;
        SetDCPenColor(dc,themed<0?GetSysColor(COLOR_HIGHLIGHTTEXT):COLORREF(themed));
        MoveToEx(dc,x,r.top,nullptr); LineTo(dc,x,r.bottom);
    }
    RestoreDC(dc,saved);
}
void drawRow(HDC dc,int row,COLORREF fg,const RECT* clip=nullptr) {
    RECT r{},overlap{};
    if(cell(row,r) && (!clip || IntersectRect(&overlap,clip,&r)))draw(dc,row,r,fg);
    if(artwork.index<0 || !ListView_GetSubItemRect(list,row,artwork.index,LVIR_BOUNDS,&r) ||
       (clip && !IntersectRect(&overlap,clip,&r)))return;
    if(auto item=display(row))if(auto pic=covers::find(item->path))
        covers::paint(dc,*pic,covers::fitCell(r,pic->w,pic->h));
}
// REAPER's Windows dark mode can override the theme's list palette without
// changing genlist_grid. Use the live control colors even on an entirely
// selected list. A clipped or incomplete paint is never a palette sample.
COLORREF fileGridColor() {
    const auto bg=listColor(ListView_GetBkColor(list),COLOR_WINDOW);
    const auto fg=listColor(ListView_GetTextColor(list),COLOR_WINDOWTEXT);
    const int paper=getThemeColor?getThemeColor("genlist_bg",0):-1;
    const int grid=getThemeColor?getThemeColor("genlist_grid",0):-1;
    auto brightness=[](COLORREF c){return 30*GetRValue(c)+59*GetGValue(c)+11*GetBValue(c);};
    if(grid>=0 && (COLORREF(paper)==bg || brightness(bg)>=brightness(fg)))
        return COLORREF(grid);
    // Match the native divider contrast (#2b2b2b / #dddddd -> #4b4b4b).
    auto mix=[](int a,int b){return (82*a+18*b+50)/100;};
    return RGB(mix(GetRValue(bg),GetRValue(fg)),mix(GetGValue(bg),GetGValue(fg)),
               mix(GetBValue(bg),GetBValue(fg)));
}
void drawFileGrid(HDC dc,const RECT& clip,int first,int end) {
    if(first>=end || !details(list) || (ListView_GetExtendedListViewStyle(list)&LVS_EX_GRIDLINES))return;
    RECT row{},last{};
    if(!ListView_GetItemRect(list,first,&row,LVIR_BOUNDS) ||
       !ListView_GetItemRect(list,end-1,&last,LVIR_BOUNDS))return;
    auto brush=CreateSolidBrush(fileGridColor());
    if(!brush)return;
    auto hd=header();
    const int count=Header_GetItemCount(hd);
    for(int i=0;i<count;++i){
        RECT col{};
        if(!Header_GetItemRect(hd,Header_OrderToIndex(hd,i),&col) || col.right-col.left<2)continue;
        // The native divider is two pixels before the exclusive cell end.
        // Keep this position even when selection hides it. The header itself
        // can lag behind the row origin during horizontal scrolling.
        const int x=row.left+col.right-2;
        if(x>=clip.right)break;
        if(x<clip.left)continue;
        RECT line{x,row.top,x+1,last.bottom};
        FillRect(dc,&line,brush);
    }
    for(int i=first;i<end;++i){
        if(!ListView_GetItemRect(list,i,&row,LVIR_BOUNDS) || row.bottom>clip.bottom)break;
        if(row.bottom<=clip.top)continue;
        RECT line{clip.left,row.bottom-1,clip.right,row.bottom};
        FillRect(dc,&line,brush);
    }
    DeleteObject(brush);
}
LRESULT CALLBACK parentProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(m==WM_COMMAND && search_tags::command(w))return 0;
    if(m==WM_NOTIFY && l) {
        auto* hdr=reinterpret_cast<NMHDR*>(l);
        if(hdr->code==NM_CUSTOMDRAW && hdr->idFrom==1000)
            return sizes::drawSidebar(*reinterpret_cast<NMCUSTOMDRAW*>(l),DefSubclassProc(h,m,w,l));
    }
    if(m==WM_NOTIFY && l && computer_tree::notify(*reinterpret_cast<NMHDR*>(l)))return 0;
    if(m==WM_NOTIFY && l && preview_path::notify(reinterpret_cast<NMHDR*>(l)))return TRUE;
    if(m==WM_SIZE){
        auto result=DefSubclassProc(h,m,w,l);
#ifdef REQUIEM_ENABLE_EXPLORER_FRAME
        if(w==SIZE_MINIMIZED)return result;
#endif
        search_tags::relayout(h);
        sidebar::relayout();
        right_sidebar::relayout();
        preview_path::relayout();
        return result;
    }
    if(m==WM_DESTROY) sizes::detach();
    if(m==WM_COMMAND && !l && translate::command(h,UINT(w)))return 0;
    if(m==WM_COMMAND && !l && sound_search::command(h,UINT(w)))return 0;
    if(m==WM_COMMAND && !l && similarity::command(h,UINT(w)))return 0;
    if(m==WM_COMMAND && !l && artwork_menu::command(h,UINT(w)))return 0;
    if(m==WM_COMMAND && !l && ucs_menu::command(h,UINT(w))){
        ucs_menu::checks(waveformMenu);
        return 0;
    }
    if(m==WM_COMMAND && w==sizesId && !l) {
        sizes::show(h);
        dirty=true;
        return 0;
    }
    if (m==WM_CLOSE || m==WM_DESTROY || (m==WM_SHOWWINDOW && !w)) {
        if(browser_tabs::enabled())browser_tabs::detach();
        sound_search::detach();
        right_sidebar::detach();
        computer_tree::detach();
        sidebar::detach();
        search_tags::detach();
        preview_path::detach();
        preview_panel::detach();
        removeColumns();
    }
    if(m==WM_INITMENUPOPUP && w) {
        const auto opening=reinterpret_cast<HMENU>(w);
        for(auto root:{waveformMenu,explorerPopup.checkboxMenu}) {
            if(!root || GetMenuState(root,toggleSegmentsId,MF_BYCOMMAND)==UINT(-1)) continue;
            if(opening==root) { updateRequiemChecks(root); return 0; }
            if(opening==sound_search::submenu(root))return 0;
            // REAPER refreshes command states for every nested popup. Handle
            // our own children here so the host never clears their checkmarks.
            if(opening==ucs_menu::submenu(root) || opening==ucs_menu::languageMenu(root)){
                ucs_menu::checks(root);
                return 0;
            }
            if(opening==gapMenu(root)) {checkPreset(opening,firstGapId);return 0;}
            if(opening==thresholdMenu(root)) {checkPreset(opening,firstThresholdId);return 0;}
        }
        auto result=DefSubclassProc(h,m,w,l);
        addSortItem(opening);
        for(int i=0;i<GetMenuItemCount(opening);++i)addSortItem(GetSubMenu(opening,i));
        return result;
    }
    if(m==WM_COMMAND && !l) {
        for(auto& c:extras)if(w==c.command){toggleColumn(c);return 0;}
        if(w==rightSidebarId){
            right_sidebar::toggle();
            right_sidebar::update(h,list,resolver);
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==savedSearchesId){
            sidebar::toggleSavedSearches();
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==enableTabsId){
            browser_tabs::toggle(h);
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==searchTagsId){
            search_tags::toggleEnabled(h);
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==fileGridId){
            fileGrid=!fileGrid;
            if(setSetting)setSetting(settingsSection,fileGridKey,fileGrid?"1":"0",true);
            updateWaveformMenuCheck();
            InvalidateRect(list,nullptr,FALSE);
            return 0;
        }
        if(w==computer_tree::command){
            computer_tree::enabled=!computer_tree::enabled;
            if(setSetting)setSetting(settingsSection,computer_tree::key,computer_tree::enabled?"1":"0",true);
            if(!computer_tree::enabled)computer_tree::detach();
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==previewArtworkId || w==previewRadarId){
            preview_panel::toggle(unsigned(w));
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==previewPathId){
            preview_path::enabled=!preview_path::enabled;
            if(setSetting)setSetting(settingsSection,previewPathKey,preview_path::enabled?"1":"0",true);
            if(!preview_path::enabled)preview_path::detach();
            updateWaveformMenuCheck();
            return 0;
        }
        if(w==sortArtworkId){resolver.sortByArtwork();return 0;}
    }
    if(m==WM_COMMAND && w==toggleSilenceId && !l) {
        skipSilence=!skipSilence;
        audition::setSkipSilence(skipSilence);
        updatePreviewSegments(h);
        if(setSetting) setSetting(settingsSection,"SkipSilence",skipSilence?"1":"0",true);
        updateWaveformMenuCheck();
        return 0;
    }
    if(m==WM_COMMAND && w==toggleSegmentsId && !l) {
        if(!skipSilence || !segmentDropReady) return 0;
        dragSegments=!dragSegments;
        if(setSetting) setSetting(settingsSection,"DragAudioSegments",dragSegments?"1":"0",true);
        updatePreviewSegments(h);
        updateWaveformMenuCheck();
        return 0;
    }
    if(m==WM_COMMAND && !l && isThresholdCommand(UINT(w))) {
        if(!skipSilence || thresholdIndex==w-firstThresholdId) return 0;
        thresholdIndex=UINT(w)-firstThresholdId;
        const int db=silenceThresholds[thresholdIndex];
        audition::setSilenceThreshold(db);
        if(setSetting) setSetting(settingsSection,thresholdKey,std::to_string(db).c_str(),true);
        updatePreviewSegments(h);
        updateWaveformMenuCheck();
        return 0;
    }
    if(m==WM_COMMAND && !l && skipSilence && isGapCommand(UINT(w))) {
        gapIndex=UINT(w)-firstGapId;
        const int ms=gapIndex?minima[gapIndex-1].ms:0;
        audition::setMinimumSilence(ms);
        updatePreviewSegments(h);
        if(setSetting) setSetting(settingsSection,"MinSilenceMs",std::to_string(ms).c_str(),true);
        updateWaveformMenuCheck();
        return 0;
    }
    if(m==WM_COMMAND && !l && skipSilence && dragSegments && w==toggleFromStartId) {
        fromStart=!fromStart;
        if(setSetting) setSetting(settingsSection,"PlayFromSegmentStart",fromStart?"1":"0",true);
        preview_segments::setFromStart(fromStart);
        updateWaveformMenuCheck();
        return 0;
    }
    if(!explorerPopup.checkboxMenu && m==WM_ENTERIDLE && w==MSGF_MENU && l) {
        // REAPER's return-command popups do not always send WM_INITMENUPOPUP.
        // Inspect the root as soon as its native menu window becomes active.
        MENUBARINFO info{sizeof(info)};
        if(GetMenuBarInfo(reinterpret_cast<HWND>(l),OBJID_CLIENT,0,&info)) {
            explorerPopup.filter=SetWindowsHookExW(WH_MSGFILTER,explorerPopupInput,nullptr,GetCurrentThreadId());
            if(explorerPopup.filter) addPopupWaveformMenu(info.hMenu);
            if(!explorerPopup.checkboxMenu) clearExplorerPopup();
        }
    }
    if(explorerPopup.checkboxMenu && m==WM_MENUSELECT) {
        if(!l && HIWORD(w)==0xffff) clearExplorerPopup();
        else {
            const auto menu=reinterpret_cast<HMENU>(l);
            const bool ours=menu && (menu==explorerPopup.checkboxMenu || menu==explorerPopup.sortMenu
                || menu==gapMenu(explorerPopup.checkboxMenu) || menu==thresholdMenu(explorerPopup.checkboxMenu)
                || menu==sound_search::submenu(explorerPopup.checkboxMenu)
                || menu==similarity::submenu(explorerPopup.checkboxMenu)
                || menu==artwork_menu::submenu(explorerPopup.checkboxMenu)
                || menu==ucs_menu::submenu(explorerPopup.checkboxMenu)
                || menu==ucs_menu::languageMenu(explorerPopup.checkboxMenu));
            explorerPopup.selectedCommand=ours && !(HIWORD(w)&MF_POPUP) && isRequiemCommand(LOWORD(w)) ? LOWORD(w) : 0;
        }
    }
    if(m==WM_COMMAND && !changing) {
        if(auditionReady) audition::observeCommand(h,LOWORD(w));
        // Playback commands can repaint synchronously. Keep the cached waveforms
        // until a list mutation or refresh tells us which rows actually changed.
        refreshPending=true;
    }
    if(m==WM_NOTIFY && l){
        auto hdr=reinterpret_cast<NMHDR*>(l);
        if(!changing && hdr->hwndFrom==list && hdr->code==LVN_COLUMNCLICK)right_sidebar::invalidateRows();
        if(hdr->hwndFrom==list && (hdr->code==LVN_ITEMCHANGED || hdr->code==LVN_ODSTATECHANGED) &&
           (resolver.readingMetadata() || browser_tabs::restoringSelection()))return 0;
    }
    if (m==WM_NOTIFY && l && (anyColumn() || sizes::paintFont() || fileGrid) && !changing) {
        auto* hdr=reinterpret_cast<NMHDR*>(l);
        if(hdr->hwndFrom==list) {
            if(similarity::handleListNotification(hdr))return 0;
            if(anyColumn() && (hdr->code==LVN_GETDISPINFOW || hdr->code==LVN_GETDISPINFOA)) {
                auto* info=reinterpret_cast<NMLVDISPINFOW*>(l);
                if(extensionAt(info->item.iSubItem)) {
                    if((info->item.mask&LVIF_TEXT) && info->item.pszText && info->item.cchTextMax>0) {
                        if(hdr->code==LVN_GETDISPINFOW) info->item.pszText[0]=0;
                        else reinterpret_cast<char*>(info->item.pszText)[0]=0;
                    }
                    return 0;
                }
            }
            if(hdr->code==LVN_COLUMNCLICK) {
                auto item=reinterpret_cast<NMLISTVIEW*>(l);
                if(auto c=extensionAt(item->iSubItem)){
                    if(c==&artwork)resolver.sortByArtwork();
                    return 0;
                }
                forgetRows();
            }
            if (hdr->code==NM_CUSTOMDRAW) {
                auto* cd=reinterpret_cast<NMLVCUSTOMDRAW*>(l);
                const auto stage=cd->nmcd.dwDrawStage;
                const auto answer=DefSubclassProc(h,m,w,l);
                if(stage==CDDS_ITEMPREPAINT && sizes::paintFont()) {
                    SelectObject(cd->nmcd.hdc,sizes::paintFont());
                    return answer|CDRF_NEWFONT;
                }
                if(stage==CDDS_PREPAINT) {
                    // The list can paint newly exposed rows before the host
                    // timer runs. Bind them here and rasterize from RAM in draw().
                    if(anyColumn())bindRows();
                    return answer|((anyColumn() || fileGrid)?CDRF_NOTIFYPOSTPAINT:0)|(sizes::paintFont()?CDRF_NOTIFYITEMDRAW:0);
                }
                if(stage==CDDS_POSTPAINT && (anyColumn() || fileGrid)) {
                    auto dc=cd->nmcd.hdc;
                    RECT clip{}; GetClipBox(dc,&clip);
                    const bool cells=anyColumn() && !(GetWindowLongPtrW(list,GWL_STYLE)&LVS_OWNERDRAWFIXED);
                    const auto fg=listColor(ListView_GetTextColor(list),COLOR_WINDOWTEXT);
                    int first=ListView_GetTopIndex(list), count=ListView_GetItemCount(list);
                    int end=std::min(count,first+std::clamp(ListView_GetCountPerPage(list)+2,1,512));
                    if(cells)for(int i=first;i<end;++i)drawRow(dc,i,fg,&clip);
                    if(fileGrid)drawFileGrid(dc,clip,first,end);
                }
                return answer;
            }
        }
    }
    if(m==WM_DRAWITEM && l && anyColumn() && !changing) {
        auto* di=reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if(di->hwndItem==list && di->itemID!=static_cast<UINT>(-1)) {
            auto result=DefSubclassProc(h,m,w,l);
            bindRows();
            drawRow(di->hDC,di->itemID,
                listColor(ListView_GetTextColor(list),COLOR_WINDOWTEXT));
            return result;
        }
    }
    return DefSubclassProc(h,m,w,l);
}
LRESULT CALLBACK listProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(!changing && (m==LVM_SETITEMCOUNT || m==LVM_SORTITEMS || m==LVM_SORTITEMSEX || m==LVM_DELETEALLITEMS))
        right_sidebar::invalidateRows();
    if(m==LVM_SETITEMCOUNT && !changing)search_tags::submitted();
    if(m==WM_TIMER && w==cursorTimerId) {
        if(cursorTimerRunning && !changing && waveColumn>=0) {
            try { updateCursor(); } catch (...) { audition::reset(); KillTimer(h,cursorTimerId); cursorTimerRunning=false; }
        }
        return 0;
    }
    if((m==WM_LBUTTONDOWN || m==WM_LBUTTONDBLCLK || m==WM_LBUTTONUP) && (w&nativeWaveClick)) {
        const auto result=DefSubclassProc(h,m,w&~nativeWaveClick,l);
        POINT pointer{};
        if(GetCursorPos(&pointer) && ScreenToClient(h,&pointer) && waveformPoint(pointer)) setArrow();
        return result;
    }
    if(!changing) {
        if(m==WM_NOTIFY && l && setSetting && anyColumn()) {
            auto* n=reinterpret_cast<NMHEADERW*>(l);
            if(n->hdr.hwndFrom==header() && extensionAt(n->iItem) &&
                (n->hdr.code==HDN_ENDTRACKW || n->hdr.code==HDN_ENDTRACKA) && n->pitem && (n->pitem->mask&HDI_WIDTH)) {
                auto width=std::to_string(std::clamp(MulDiv(n->pitem->cxy,96,GetDpiForWindow(h)),16,1600));
                auto c=extensionAt(n->iItem);c->width=atoi(width.c_str());
                setSetting(settingsSection,c->widthKey,width.c_str(),true);
            }
        }
        if(m==WM_DESTROY || m==LVM_SETVIEW || (m==WM_SHOWWINDOW && !w)) removeColumns();
        if(m==LVM_SETITEMCOUNT || m==LVM_SORTITEMS || m==LVM_SORTITEMSEX || m==LVM_DELETEALLITEMS
           || m==LVM_DELETEITEM || m==LVM_INSERTITEMW || m==LVM_INSERTITEMA || m==LVM_SETITEMTEXTW
           || m==LVM_SETITEMTEXTA) forgetRows();
        if(m==LVM_SCROLL || m==LVM_ENSUREVISIBLE || m==WM_VSCROLL || m==WM_MOUSEWHEEL
           || m==WM_MOUSEHWHEEL || m==WM_HSCROLL || (m==WM_SIZE && !right_sidebar::dragging())) dirty=true;
    }
    if(waveColumn>=0 && !changing) {
        if(m==WM_SETCURSOR && LOWORD(l)==HTCLIENT && reinterpret_cast<HWND>(w)==h) {
            POINT pointer{};
            if(press.window==h || (GetCursorPos(&pointer) && ScreenToClient(h,&pointer) && waveformPoint(pointer))) {
                setArrow();
                return TRUE;
            }
        }
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        const bool regular=m==WM_LBUTTONDOWN, twice=m==WM_LBUTTONDBLCLK;
        if((regular || twice) && waveformPoint(pt)) {
            LVHITTESTINFO hit{}; hit.pt=pt;
            const int row=ListView_SubItemHitTest(h,&hit);
            bindRows();
            const auto* item=display(row);
            const bool plain=!(w&(MK_SHIFT|MK_CONTROL)) && !(GetKeyState(VK_MENU)&0x8000);
            const bool preview=auditionReady && plain
                && (twice ? audition::doubleClickPreviews() : audition::autoPlayEnabled());
            press={h,pt,row,preview && item && peaks.find(item->path)?item->path:std::wstring{},w,twice,false};
            SetCapture(h);
            setArrow();
            return 0;
        }
        if(press.window==h && m==WM_MOUSEMOVE) {
            press.moved|=abs(pt.x-press.point.x)>=GetSystemMetrics(SM_CXDRAG)
                || abs(pt.y-press.point.y)>=GetSystemMetrics(SM_CYDRAG);
            setArrow();
            return 0;
        }
        if(press.window==h && m==WM_LBUTTONUP) {
            Press down=std::move(press); press.window=h; clearPress();
            if(down.moved) return 0;
            LVHITTESTINFO hit{}; hit.pt=pt; RECT r{};
            if(ListView_SubItemHitTest(h,&hit)!=down.row
                || !cell(down.row,r) || !PtInRect(&r,pt)) return 0;
            if(down.path.empty()) {
                // Deliver native selection and alternate double clicks only
                // after a click is complete, so the list cannot start a marquee.
                PostMessageW(h,down.doubleClick?WM_LBUTTONDBLCLK:WM_LBUTTONDOWN,down.keys|nativeWaveClick,l);
                PostMessageW(h,m,w|nativeWaveClick,l);
                return 0;
            }
            if(samePath(resolver.path(down.row),down.path)) {
                double f=std::clamp(waveformFraction(r,pt.x),0.,1.);
                const bool alreadyPlaying=down.doubleClick && audition::autoPlayEnabled() && lastPlayedClick.window==h
                    && lastPlayedClick.row==down.row && samePath(lastPlayedClick.path,down.path)
                    && GetTickCount64()-lastPlayedClick.when<=GetDoubleClickTime();
                if(!alreadyPlaying && (down.doubleClick ? audition::doubleClickPreviews() : audition::autoPlayEnabled())
                    && preview_panel::seekFromRow(explorer,down.row,down.path,f))
                    lastPlayedClick={h,down.row,down.path,GetTickCount64()};
            }
            setArrow();
            return 0;
        }
        if(m==WM_CAPTURECHANGED) press={};
        if(m==WM_CANCELMODE) clearPress();
    }
    return DefSubclassProc(h,m,w,l);
}
void detach() {
    if(browser_tabs::enabled())browser_tabs::detach();
    sound_search::detach();
    right_sidebar::detach();
    computer_tree::detach();
    sidebar::detach();
    sizes::detach();
    search_tags::detach();
    preview_path::detach();
    preview_panel::detach();
    updatePreviewSegments(nullptr);
    clearExplorerPopup();
    removeWaveformMenu();
    removeColumns();
    if(list && IsWindow(list)) RemoveWindowSubclass(list,listProc,hookId);
    if(explorer && IsWindow(explorer)) RemoveWindowSubclass(explorer,parentProc,hookId);
    explorer=list=nullptr;
    resolver.reset(nullptr,nullptr,resourcePath.c_str());
    playing.reset(); masks.clear(); waveSurface={}; audition::reset();
}
void service() {
    ULONGLONG now=GetTickCount64();
    if(list && (!IsWindow(list) || !IsWindow(explorer) || !IsWindowVisible(explorer))) detach();
    if(!list && now-lastScan>=300) {
        lastScan=now; HWND root{};
        EnumThreadWindows(GetCurrentThreadId(),locateRoot,reinterpret_cast<LPARAM>(&root));
        HWND view=root?GetDlgItem(root,1001):nullptr;
        if(!view || !windowClass(view,WC_LISTVIEWW) || GetParent(view)!=root) return;
        explorer=root; list=view;
        if(!SetWindowSubclass(root,parentProc,hookId,0) || !SetWindowSubclass(view,listProc,hookId,0)) { detach(); return; }
        resolver.reset(root,view,resourcePath.c_str(),toggleState);
        sizes::attach(root,view);
    }
    if(!list) return;
    attachWaveformMenu();
    computer_tree::update(explorer);
    // Consume completed probes before rendering the radar, including when
    // the Waveform column is hidden. Tick the shared cache only once.
    const bool radar=preview_panel::radar();
    const bool radarChanged=radar && peaks.tick();
    if(preview_path::enabled || preview_panel::active()){
        bool reversed=false;
        audition::Timing timing;
        auto path=audition::previewSource(explorer,reversed,nullptr,nullptr,preview_panel::radar()?&timing:nullptr);
        if(preview_path::enabled)preview_path::update(explorer,path);
        if(preview_panel::active())preview_panel::update(explorer,path,reversed,timing);
    }
    similarity::update(explorer);
    search_tags::update(explorer);
    sidebar::update(explorer);
    if(browser_tabs::enabled())browser_tabs::update(explorer);
    sound_search::update(explorer);
    right_sidebar::update(explorer,list,resolver);
    updatePreviewSegments(explorer);
    if(!details(list) || std::all_of(listColumns.begin(),listColumns.end(),[](auto c){return c->hidden;})) {
        if(anyColumn())removeColumns();
        if(auditionReady && skipSilence) audition::cursor(explorer);
        return;
    }
    if(anyColumn() && !columnsMatch([](const auto& c){return tagged(c,c.index);}))removeColumns();
    if(!anyColumn() && !addColumns()) {
        if(auditionReady && skipSilence) audition::cursor(explorer);
        return;
    }
    if(dirty || refreshPending || now-lastRows>=200) {
        refreshPending=false;
        rememberOrder();
        if(bindRows(true))for(auto c:listColumns)invalidateColumn(c->index);
        lastRows=now;
    }
    if(peaksNeedRows) {
        std::vector<std::wstring> paths;
        for(const auto& row:visible) if(!row.path.empty()) paths.push_back(row.path);
        peaksNeedRows=false;
        if(artwork.index>=0)covers::visible(paths);
        if(waveColumn>=0){
            // Queue neighbors after the viewport. PeakCache cancels obsolete
            // work and waits for scrolling to settle before probing new files.
            if(!visible.empty()){
                const int count=ListView_GetItemCount(list);
                for(int i=1;i<=2;++i){
                    if(visible.front().index>=i)paths.push_back(resolver.path(visible.front().index-i));
                    if(visible.back().index+i<count)paths.push_back(resolver.path(visible.back().index+i));
                }
            }
            peaks.setVisible(paths);
        }
    }
    if(covers::changed())invalidateColumn(artwork.index);
    if(waveColumn>=0 && (radar?radarChanged:peaks.tick())) {
        for(auto& row:visible) {
            RECT r{};
            const auto* wave=row.path.empty()?nullptr:peaks.find(row.path);
            if(row.paintedRevision!=(wave?wave->revision:0) && cell(row.index,r))
                InvalidateRect(list,&r,FALSE);
        }
    }
    if(auditionReady && !cursorTimerRunning) {
        if(waveColumn>=0)updateCursor();
        else if(skipSilence)audition::cursor(explorer);
    }
}
void tick() {
    if(disabled) return;
    try { service(); } catch (...) { disabled=true; detach(); }
}
void toggleColumn(ExtraColumn& c) {
    if(disabled || changing)return;
    removeColumns();
    c.hidden=!c.hidden;
    if(setSetting)setSetting(settingsSection,c.visibilityKey,c.hidden?"1":"0",true);
    updateWaveformMenuCheck();
    tick();
}
}

#ifdef REQUIEM_ENABLE_EXPLORER_FRAME
HWND media::explorerWindow(){return explorer;}
#endif
void media::service(){tick();}
void media::refreshExplorer(){lastScan=0; tick();}
void media::shutdown(){
    artwork_menu::shutdown();
    detach(); browser_tabs::shutdown(); sidebar::shutdown(); search_tags::shutdown(); computer_tree::shutdown(); resolver.shutdown(); peaks.shutdown();covers::shutdown();
}
bool media::initialize(reaper_plugin_info_t* info) {
    auto getPath=reinterpret_cast<const char*(*)()>(info->GetFunc("GetResourcePath"));
    if(!getPath || !peaks.init(info->GetFunc)) return 0;
    const char* path=getPath();
    browser_tabs::init(info,path?path:"",resolver);
    saved_searches::init(info,path?path:"",resolver);
    similarity::init(info,path?path:"",resolver);
    sidebar::init(info,path?path:"");
    right_sidebar::init(info);
    int n=path?MultiByteToWideChar(CP_UTF8,0,path,-1,nullptr,0):0;
    if(n>0) { resourcePath.resize(n); MultiByteToWideChar(CP_UTF8,0,path,-1,resourcePath.data(),n); resourcePath.pop_back(); }
    auditionReady=audition::init(info->GetFunc);
    search_tags::init(info,resolver);
    preview_path::init(info->GetFunc,resolver);
    computer_tree::init(info->GetFunc);
    segmentDropReady=auditionReady;
    toggleState=reinterpret_cast<requiem::RowResolver::ToggleState>(info->GetFunc("GetToggleCommandStateEx"));
    getSetting=reinterpret_cast<decltype(getSetting)>(info->GetFunc("GetExtState"));
    setSetting=reinterpret_cast<decltype(setSetting)>(info->GetFunc("SetExtState"));
    sizes::init(getSetting,setSetting);
    getThemeColor=reinterpret_cast<decltype(getThemeColor)>(info->GetFunc("GetThemeColor"));
    loadColumns(getSetting);covers::init(info->GetFunc);
    preview_panel::init(info->GetFunc,peaks);
    const char* showPath=getSetting?getSetting(settingsSection,previewPathKey):nullptr;
    preview_path::enabled=!showPath || *showPath!='0';
    const char* showDrives=getSetting?getSetting(settingsSection,computer_tree::key):nullptr;
    computer_tree::enabled=!showDrives || *showDrives!='0';
    const char* skip=getSetting?getSetting(settingsSection,"SkipSilence"):nullptr;
    skipSilence=!skip || *skip!='0';
    audition::setSkipSilence(skipSilence);
    thresholdIndex=savedThresholdIndex(getSetting?getSetting(settingsSection,thresholdKey):nullptr);
    audition::setSilenceThreshold(silenceThresholds[thresholdIndex]);
    gapIndex=savedGapIndex(getSetting?getSetting(settingsSection,"MinSilenceMs"):nullptr);
    audition::setMinimumSilence(gapIndex?minima[gapIndex-1].ms:0);
    const char* segments=getSetting?getSetting(settingsSection,"DragAudioSegments"):nullptr;
    dragSegments=segmentDropReady && segments && *segments=='1';
    const char* startSetting=getSetting?getSetting(settingsSection,"PlayFromSegmentStart"):nullptr;
    fromStart=!startSetting || *startSetting!='0';
    preview_segments::setFromStart(fromStart);
    return true;
}
