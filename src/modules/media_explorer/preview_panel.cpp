#include "preview_panel.hpp"
#include "artwork.hpp"
#include "options.hpp"
#include "radar_overview.hpp"
#include "peaks.hpp"
#ifdef _WIN32
#include <commctrl.h>
#elif defined(__linux__)
#include <array>
#endif

namespace media::preview_panel {
namespace {
constexpr int width=130,panelId=0x72f0;
unsigned mode{};
void (*save)(const char*,const char*,const char*,bool){};
requiem::PeakCache* peaks{};
HWND wave{},panel{};
int shiftedLeft{};
bool arranging{};
covers::Picture picture;

void draw(HWND h,HDC dc){
    if(!dc)return;
    if(radar()){overview::draw(h,dc);return;}
    if(!picture)return;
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
    if(radar()){
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
            overview::click(h,short(LOWORD(l)),short(HIWORD(l)));
            return 0;
        }
        if(msg==WM_LBUTTONUP)return 0;
    }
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
    auto h=CreateWindowExW(0,L"Static",L"",WS_CHILD|(radar()?SS_NOTIFY:WS_DISABLED),
                           0,0,0,0,owner,HMENU(INT_PTR(panelId)),nullptr,nullptr);
    if(h && !SetWindowSubclass(h,windowProc,1,0)){DestroyWindow(h);return nullptr;}
    return h;
#else
    auto h=SWELL_CreateDialog(nullptr,nullptr,owner,(DLGPROC)windowProc,0);
    if(h)SetWindowLong(h,GWL_ID,panelId);
    return h;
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
    if(arranging || !wave || !panel || (!picture && !radar()))return;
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
        auto dest=radar()?full:covers::fit(full,picture->w,picture->h);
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
    if(h==wave && !arranging && (picture || radar()) && panel){
        if(msg==WM_WINDOWPOSCHANGING && l){
            // REAPER proposes a full-width child on every splitter or window
            // resize. Reserve the panel before Windows commits that rectangle.
            auto& pos=*reinterpret_cast<WINDOWPOS*>(l);
            if(!(pos.flags&SWP_NOMOVE) && pos.x!=shiftedLeft &&
               ((pos.flags&SWP_NOSIZE) || pos.cx>width+2)){
                pos.x+=width;
                shiftedLeft=pos.x;
                if(!(pos.flags&SWP_NOSIZE))pos.cx-=width;
                pos.flags|=SWP_NOCOPYBITS;
            }
        }else if(msg==WM_WINDOWPOSCHANGED){
            // Also covers SWP_NOSENDCHANGING and synchronizes the panel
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
void init(void* (*get)(const char*),requiem::PeakCache& cache){
    peaks=&cache;
    overview::init(get);
    auto read=reinterpret_cast<const char* (*)(const char*,const char*)>(get("GetExtState"));
    save=reinterpret_cast<decltype(save)>(get("SetExtState"));
    auto on=[&](const char* key){
        auto value=read?read("Requiem",key):nullptr;
        return value && *value=='1';
    };
    mode=on(previewRadarKey)?previewRadarId:on(previewArtworkKey)?previewArtworkId:0;
}
bool artwork(){return mode==previewArtworkId;}
bool radar(){return mode==previewRadarId;}
bool active(){return mode!=0;}
void toggle(unsigned command){
    detach();
    mode=mode==command?0:command;
    if(save){
        save("Requiem",previewArtworkKey,artwork()?"1":"0",true);
        save("Requiem",previewRadarKey,radar()?"1":"0",true);
    }
}
void relayout(){
    layout();
}
void detach(){
    if(radar()){
        if(peaks)peaks->setPreview({});
        overview::reset();
    }else if(artwork())covers::preview({});
    restore();
}
bool seekFromRow(HWND explorer,int row,const std::wstring& path,double fraction){
    if(!audition::seek(explorer,row,path,fraction))return false;
    if(radar()){
        // Paint from the clicked row's cached peaks on this input event.
        bool reversed=false;
        audition::Timing timing;
        audition::previewSource(explorer,reversed,nullptr,nullptr,&timing);
        timing.fraction=reversed?1.-fraction:fraction;
        update(explorer,path,reversed,timing);
    }
    return true;
}
void update(HWND explorer,const std::wstring& path,bool reversed,const audition::Timing& timing){
    auto current=active() && explorer && (radar() || !path.empty())?GetDlgItem(explorer,1046):nullptr;
    if(!current || !IsWindowVisible(current) || GetParent(current)!=explorer){
        if(wave || panel)detach();
        return;
    }
    if(wave && current!=wave)detach();
    bool changed=false;
    if(radar()){
        // Until REAPER finishes switching files its last-played API can
        // still report the previous file. Use the live seek request only.
        auto pending=audition::pendingSeek(explorer);
        const auto& source=pending?pending->path:path;
        auto clock=timing;
        if(pending){
            clock={};
            clock.fraction=reversed?1.-pending->fraction:pending->fraction;
        }
        peaks->setPreview(source);
        changed=overview::update(source,source.empty()?nullptr:peaks->find(source),reversed,clock);
    }else{
        covers::preview(path);
        auto image=covers::find(path);
        if(!image){restore();return;}
        changed=picture!=image;
        picture=std::move(image);
    }

    if(!panel)panel=createPanel(explorer);
    if(!panel){detach();return;}
    if(!wave){
#ifdef _WIN32
        if(!SetWindowSubclass(current,waveProc,layoutId,0)){detach();return;}
#endif
        wave=current;
        shiftedLeft=bounds(wave).left+width;
    }

    layout(changed);
}
}
