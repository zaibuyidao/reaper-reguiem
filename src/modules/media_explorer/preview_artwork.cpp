#include "preview_artwork.hpp"
#include "artwork.hpp"
#ifdef _WIN32
#include <commctrl.h>
#elif defined(__linux__)
#include <array>
#endif

namespace media::preview_artwork {
namespace {
constexpr int width=130;
HWND wave{},panel{};
int shiftedLeft{};
bool arranging{};
covers::Picture picture;

void draw(HWND h,HDC dc){
    if(!dc || !picture)return;
    RECT r{};
    GetClientRect(h,&r);
    // Alpha blending needs a fresh background on every paint. The pixels
    // behind this child can still contain the waveform or the last cover.
#ifdef _WIN32
    if(!picture->opaque){
        auto state=SaveDC(dc);
        auto brush=reinterpret_cast<HBRUSH>(SendMessageW(GetParent(h),WM_CTLCOLORSTATIC,WPARAM(dc),LPARAM(h)));
        if(!brush || brush==GetStockObject(NULL_BRUSH))brush=GetSysColorBrush(COLOR_3DFACE);
        FillRect(dc,&r,brush);
        if(state)RestoreDC(dc,state);
    }
#elif defined(__APPLE__)
    SWELL_FillDialogBackground(dc,&r,0);
#endif
#ifdef __linux__
    // SWELL's StretchBltFromMem copies RGB without blending alpha. Composite
    // the premultiplied thumbnail without changing the shared list image.
    const int bg=backgroundColor();
    std::array<uint32_t,covers::edge*covers::edge> pixels;
    for(size_t i=0;i<picture->pixels.size();++i){
        auto pixel=picture->pixels[i];
        auto inverse=255-(pixel>>24);
        auto blend=[inverse](unsigned channel){return (channel*inverse+127)/255;};
        pixels[i]=(pixel|0xff000000u)+(blend(GetRValue(bg))<<16)+
                  (blend(GetGValue(bg))<<8)+blend(GetBValue(bg));
    }
    StretchBltFromMem(dc,0,0,r.right,r.bottom,pixels.data(),picture->w,picture->h,picture->w);
#else
    covers::paint(dc,*picture,r);
#endif
}

#ifdef _WIN32
LRESULT CALLBACK windowProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){
        draw(h,reinterpret_cast<HDC>(w));return 0;
    }
#else
LRESULT windowProc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        draw(h,dc);
        EndPaint(h,&ps);
        return 0;
    }
    if(msg==WM_DESTROY && h==panel)panel=nullptr;
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
HWND createPanel(HWND owner){
#ifdef _WIN32
    auto h=CreateWindowExW(0,L"Static",L"",WS_CHILD|WS_DISABLED,0,0,0,0,owner,nullptr,nullptr,nullptr);
    if(h && !SetWindowSubclass(h,windowProc,1,0)){DestroyWindow(h);return nullptr;}
    return h;
#else
    return SWELL_CreateDialog(nullptr,nullptr,owner,(DLGPROC)windowProc,0);
#endif
}
RECT bounds(HWND child){
    RECT r{};
    if(!GetWindowRect(child,&r))return {};
    auto parent=GetParent(child);
    POINT start{r.left,r.top},end{r.right,r.bottom};
    ScreenToClient(parent,&start);ScreenToClient(parent,&end);
    return {start.x,std::min(start.y,end.y),end.x,std::max(start.y,end.y)};
}
void place(HWND h,RECT r){
    SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
                 SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
}
// Layout changes run inside the host's resize loop. Keep file access and
// image decoding out of this path, including during nested size messages.
void layout(bool changed=false){
    if(arranging || !wave || !panel || !picture)return;
    auto r=bounds(wave);
    if(r.bottom<=r.top || r.right<=r.left)return;
    bool inset=r.left==shiftedLeft;
    auto full=r;
    if(inset)full.left-=width;
    arranging=true;
    if(full.right-full.left<=width+2){
        if(IsWindowVisible(panel))ShowWindow(panel,SW_HIDE);
        if(inset)place(wave,full);
    }else{
        if(!inset){
            r.left+=width;
            shiftedLeft=r.left;
            place(wave,r);
        }
        full.right=full.left+width;
        auto dest=covers::fit(full,picture->w,picture->h);
        auto old=bounds(panel);
        bool moved=old.left!=dest.left || old.top!=dest.top || old.right!=dest.right || old.bottom!=dest.bottom;
        if(moved)place(panel,dest);
        if(!IsWindowVisible(panel))ShowWindow(panel,SW_SHOWNA);
        if(changed || moved)InvalidateRect(panel,nullptr,TRUE);
    }
    arranging=false;
}

#ifdef _WIN32
constexpr UINT_PTR layoutId=0x524d5741;
LRESULT CALLBACK waveProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_NCDESTROY){
        RemoveWindowSubclass(h,waveProc,layoutId);
        if(wave==h)wave=nullptr;
    }
    if(h==wave && !arranging && picture && panel){
        if(msg==WM_WINDOWPOSCHANGING && l){
            // REAPER proposes a full-width child on every splitter or window
            // resize. Reserve the cover before Windows commits that rectangle.
            auto& pos=*reinterpret_cast<WINDOWPOS*>(l);
            if(!(pos.flags&SWP_NOMOVE) && pos.x!=shiftedLeft &&
               ((pos.flags&SWP_NOSIZE) || pos.cx>width+2)){
                pos.x+=width;
                shiftedLeft=pos.x;
                if(!(pos.flags&SWP_NOSIZE))pos.cx-=width;
                pos.flags|=SWP_NOCOPYBITS;
            }
        }else if(msg==WM_WINDOWPOSCHANGED){
            // Also covers SWP_NOSENDCHANGING and synchronizes the cover
            // before the native waveform gets a chance to paint.
            layout();
        }
    }
    return DefSubclassProc(h,msg,w,l);
}
#endif
// Only undo our own inset. REAPER may already have laid the preview out
// again after docking, moving the splitter or resizing the window.
void restore(){
#ifdef _WIN32
    if(wave && IsWindow(wave))RemoveWindowSubclass(wave,waveProc,layoutId);
#endif
    if(panel && IsWindow(panel))DestroyWindow(panel);
    panel=nullptr;
    if(wave && IsWindow(wave)){
        auto r=bounds(wave);
        if(r.left==shiftedLeft && r.right>r.left){
            r.left-=width;
            place(wave,r);
        }
    }
    wave=nullptr;
    picture.reset();
}
}
void relayout(){
    layout();
}
void detach(){
    covers::preview({});
    restore();
}
void update(HWND explorer,const std::wstring& path){
    auto current=enabled && explorer && !path.empty()?GetDlgItem(explorer,1046):nullptr;
    if(!current || !IsWindowVisible(current) || GetParent(current)!=explorer){
        if(wave || enabled)detach();
        return;
    }
    if(wave && current!=wave)restore();
    covers::preview(path);
    auto image=covers::find(path);
    if(!image){restore();return;}

    if(!panel)panel=createPanel(explorer);
    if(!panel){restore();return;}
    if(!wave){
#ifdef _WIN32
        if(!SetWindowSubclass(current,waveProc,layoutId,0)){restore();return;}
#endif
        wave=current;
        shiftedLeft=bounds(wave).left+width;
    }
    bool changed=picture!=image;
    picture=std::move(image);
    layout(changed);
}
}
