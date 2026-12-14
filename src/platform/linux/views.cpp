#include "views.hpp"
#include "columns.hpp"
#include "menu_row.hpp"
#include <cstring>
#include <map>
namespace media {
namespace {
HWND list{},wave{};
WNDPROC base{};
bool held{};
// REAPER tracks its header menu with TPM_NONOTIFY. SWELL attaches the
// HMENU to its popup window before it creates the nested menu windows.
HMENU headerMenu{};
int selectedCommand{};
WNDPROC submenuBase{};
LRESULT submenu(HWND h,UINT msg,WPARAM w,LPARAM l){
    // SWELL reports keyboard activation as a row and pointer activation
    // as a client y coordinate. Let SWELL dismiss the menu in both cases.
    if(msg==WM_USER+100 && (w==1 || w==2)){
        auto menu=(HMENU)GetWindowLong(h,GWL_USERDATA);
        int index=w==1?int(l):menuRow(h,menu,int(l));
        int id=index<0?0:GetMenuItemID(menu,index);
        if(id==sortArtworkId)selectedCommand=id;
        for(auto& c:extras)if(int(c.command)==id)selectedCommand=id;
    }
    return submenuBase(h,msg,w,l);
}
void inspectHeader(HWND,UINT,UINT_PTR,DWORD){
    EnumWindows([](HWND h,LPARAM)->BOOL{
        char type[48]{};
        GetClassName(h,type,sizeof(type));
        if(strcmp(type,"__SWELL_MENU"))return TRUE;
        auto menu=(HMENU)GetWindowLong(h,GWL_USERDATA);
        if(!headerMenu && extendHeaderMenu(menu))headerMenu=menu;
        if(!headerMenu || headerMenu==menu)return TRUE;
        for(int i=0;i<GetMenuItemCount(headerMenu);++i)if(GetSubMenu(headerMenu,i)==menu){
            auto proc=(WNDPROC)GetWindowLong(h,GWL_WNDPROC);
            if(proc && proc!=submenu && (!submenuBase || submenuBase==proc)){
                submenuBase=proc;
                SetWindowLong(h,GWL_WNDPROC,LONG_PTR(submenu));
            }
        }
        return TRUE;
    },0);
}
// SWELL provides alpha brushes. Reuse each shade for all runs of the
// same ink during a paint, without caching any theme-dependent bitmaps.
struct WaveBrushes {
    HBRUSH shade[256]{};
    HBRUSH get(int ink,uint8_t alpha){
        auto& brush=shade[alpha];
        if(!brush)brush=CreateSolidBrushAlpha(ink,alpha/255.f);
        return brush;
    }
    ~WaveBrushes(){for(auto brush:shade)if(brush)DeleteObject(brush);}
};
void draw(HWND h,bool preview) {
    auto d=drawing(preview);
    if(!d.gridColor && d.blocks.empty() && d.cells.empty() && d.pictures.empty())return;
    PAINTSTRUCT ps{};
    auto dc=BeginPaint(h,&ps);
    if(!dc)return;
    RECT bounds{};GetClientRect(h,&bounds);
    if(!d.blocks.empty()){
        const auto style=d.silenceStyle;
        const auto ink=RGB(style.gray,style.gray,style.gray);
        auto fill=CreateSolidBrushAlpha(ink,style.fillAlpha/255.f);
        auto edge=CreateSolidBrushAlpha(ink,style.edgeAlpha/255.f);
        for(auto& block:d.blocks){
            RECT rect{block.left,1,block.right,d.height};
            FillRect(dc,&rect,fill);
            if(block.left>0){RECT line{block.left,1,block.left+1,d.height};FillRect(dc,&line,edge);}
            if(block.right<bounds.right && block.right-block.left>1){
                RECT line{block.right-1,1,block.right,d.height};FillRect(dc,&line,edge);
            }
        }
        DeleteObject(fill);DeleteObject(edge);
    }
    int header=preview?0:SWELL_GetListViewHeaderHeight(h);
    for(auto& item:d.pictures) {
        auto r=item.rect;
        if(r.bottom>header && r.top<bounds.bottom && r.right>0 && r.left<bounds.right)
            covers::paint(dc,*item.image,covers::fitCell(r,item.image->w,item.image->h),header);
    }
    std::map<int,WaveBrushes> brushes;
    for(auto& cell:d.cells) {
        auto r=cell.rect;
        if(!cell.data || r.bottom<=header || r.top>=bounds.bottom || r.right<=0 || r.left>=bounds.right)continue;
        auto mask=waveformMasks.get(cell.data,r.right-r.left,r.bottom-r.top);
        if(!mask)continue;
        auto& palette=brushes[cell.color];
        const int left=std::max(0,int(-r.left)),end=std::min(mask->width,int(bounds.right-r.left));
        for(int y=std::max(header,int(r.top));y<std::min(r.bottom,bounds.bottom);++y){
            const auto* line=mask->alpha.data()+(y-r.top)*mask->width;
            for(int x=left;x<end;){
                const int start=x;
                const auto alpha=line[x++];
                while(x<end && line[x]==alpha)++x;
                if(!alpha)continue;
                RECT span{r.left+start,y,r.left+x,y+1};
                FillRect(dc,&span,palette.get(cell.color,alpha));
            }
        }
        if(cell.cursor>=0){
            auto pen=CreatePen(0,1,d.playColor);
            auto old=SelectObject(dc,pen);
            MoveToEx(dc,cell.cursor,std::max(header,int(r.top)),nullptr);LineTo(dc,cell.cursor,r.bottom);
            SelectObject(dc,old);DeleteObject(pen);
        }
    }
    if(d.gridColor && header>0 && ListView_GetItemCount(h)>0){
        // SWELL paints both scrollbars inside the list's client rectangle.
        int width=0,columns=Header_GetItemCount(ListView_GetHeader(h));
        for(int i=0;i<columns && width<=bounds.right;++i)width+=ListView_GetColumnWidth(h,i);
        int count=ListView_GetItemCount(h);
        int first=std::max(0,ListView_GetTopIndex(h));
        int end=std::min(count,first+std::clamp(ListView_GetCountPerPage(h)+2,1,512));
        auto brush=CreateSolidBrush(*d.gridColor);
        int bottom=header;
        for(int i=first;i<end;++i){
            RECT r{};
            if(!ListView_GetItemRect(h,i,&r,LVIR_BOUNDS))break;
            if(i==first){
                int available=bounds.bottom-header-(width>bounds.right?GetSystemMetrics(SM_CYHSCROLL):0);
                if(count>available/std::max(1,int(r.bottom-r.top)))bounds.right-=GetSystemMetrics(SM_CXVSCROLL);
                if(width>bounds.right)bounds.bottom-=GetSystemMetrics(SM_CYHSCROLL);
            }
            bottom=std::min(int(bounds.bottom),int(r.bottom));
            if(r.bottom>bounds.bottom)break;
            if(r.bottom<=header)continue;
            RECT line{0,r.bottom-1,bounds.right,r.bottom};
            FillRect(dc,&line,brush);
        }
        // SWELL returns the entire row for subitem zero (File). Anchor the
        // display order to another cell so horizontal scrolling is included.
        std::vector<int> order(columns);
        if(bottom>header && ListView_GetColumnOrderArray(h,columns,order.data())){
            int x=0;
            for(int col:order){
                RECT cell{};
                if(col && ListView_GetSubItemRect(h,first,col,LVIR_BOUNDS,&cell)){
                    x+=cell.left;
                    break;
                }
                x-=ListView_GetColumnWidth(h,col);
            }
            if(columns==1)x=0;
            for(int col:order){
                int size=ListView_GetColumnWidth(h,col);
                x+=size;
                if(x>bounds.right)break;
                if(x<=0 || size<=0)continue;
                RECT line{x-1,header,x,bottom};
                FillRect(dc,&line,brush);
            }
        }
        DeleteObject(brush);
    }
    EndPaint(h,&ps);
}
LRESULT table(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto next=base;
    if(msg==WM_CONTEXTMENU){
        selectedCommand=0;headerMenu=nullptr;submenuBase=nullptr;
        auto timer=SetTimer(nullptr,0,15,inspectHeader);
        auto result=next(h,msg,w,l);
        if(timer)KillTimer(nullptr,timer);
        headerMenu=nullptr;
        if(selectedCommand && list==h)SendMessage(GetParent(h),WM_COMMAND,selectedCommand,0);
        return result;
    }
    if(msg==WM_LBUTTONUP && held){held=false;return 0;}
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
        held=clickRow(GET_X_LPARAM(l),GET_Y_LPARAM(l),msg==WM_LBUTTONDBLCLK);
        if(held)return 0;
    }
    auto result=next(h,msg,w,l);
    if(msg==WM_PAINT && list==h)draw(h,false);
    return result;
}
}
void installViews(HWND view,HWND preview) {
    list=view;wave=preview;
    base=(WNDPROC)GetWindowLong(list,GWL_WNDPROC);
    if(base)SetWindowLong(list,GWL_WNDPROC,LONG_PTR(table));
}
void removeViews() {
    if(list && IsWindow(list) && GetWindowLong(list,GWL_WNDPROC)==LONG_PTR(table))
        SetWindowLong(list,GWL_WNDPROC,LONG_PTR(base));
    list=wave=nullptr;held=false;
}
void repaint(bool rows,bool preview) {
    if(rows && list)InvalidateRect(list,nullptr,FALSE);
    if(preview && wave)InvalidateRect(wave,nullptr,FALSE);
}
void painted(HWND h){draw(h,true);}
void editsChanged(HWND){}
void columnOrder(std::vector<int>& order,int pos){
    int n=int(order.size())-1;
    std::move_backward(order.begin()+pos,order.end()-1,order.end());
    order[pos]=n;
}
int columnPosition(const std::vector<int>& order,int col){
    return int(std::find(order.begin(),order.end(),col)-order.begin());
}
}
