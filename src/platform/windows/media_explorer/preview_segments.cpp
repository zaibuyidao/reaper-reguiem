#include "segments.hpp"
#include "preview_segments.hpp"
#include "audition.hpp"
#include "segment_drop.hpp"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace preview_segments {
namespace {
constexpr UINT_PTR subclassId=0x524d5347;
HWND preview{}, overlay{};
int minimumMs=1000;
bool dirty=true,fromStart=true,showSegments{};
std::wstring source;
silence::Result analysis;
bool reversed{};
std::optional<silence::Span> selected;
struct Gesture {
    POINT start;
    WPARAM keys;
    bool discarded{};
};
std::optional<Gesture> gesture;

// The lower time ruler shares MEpeaks' client area. The themed scrollbars
// are already outside the client rectangle.
struct View {
    RECT area{};
    double origin{}, width{};
};
std::vector<media::Block> visible;
std::optional<View> renderedView;
std::optional<View> viewport(HWND wave) {
    audition::PreviewLayout layout;
    if(!audition::previewLayout(GetParent(wave),wave,layout)) return {};
    auto area=layout.client;
    area.top=1;
    area.bottom-=MulDiv(20,GetDpiForWindow(wave),96)+1;
    if(area.bottom-area.top<4) return {};
    return View{area,layout.origin,layout.width};
}
void cancelGesture() {
    if(!gesture) return;
    gesture.reset();
    if(preview && GetCapture()==preview) ReleaseCapture();
}
void hideOverlay() {
    if(overlay && (GetWindowLongPtrW(overlay,GWL_STYLE)&WS_VISIBLE)) ShowWindow(overlay,SW_HIDE);
    renderedView.reset();
    visible.clear();
}
DWORD premultiplied(COLORREF color,unsigned alpha) {
    auto channel=[alpha](unsigned value){return (value*alpha+127)/255;};
    return (alpha<<24) | (channel(GetRValue(color))<<16) | (channel(GetGValue(color))<<8)
        | channel(GetBValue(color));
}
// Keep the segment pixels in their own transparent child. Native peak and
// playhead repaints can then never present an intermediate, untinted frame.
bool compose(HWND wave,const View& view) {
    const int width=view.area.right, height=view.area.bottom;
    if(!overlay) {
        overlay=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,
            L"STATIC",L"",WS_CHILD|WS_DISABLED,0,0,width,height,wave,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!overlay) return false;
    }
    HDC memory=CreateCompatibleDC(nullptr);
    if(!memory) return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    void* data{};
    HBITMAP bitmap=CreateDIBSection(memory,&info,DIB_RGB_COLORS,&data,nullptr,0);
    if(!bitmap) {DeleteDC(memory);return false;}
    auto old=SelectObject(memory,bitmap);
    auto* pixels=static_cast<DWORD*>(data);
    std::fill_n(pixels,size_t(width)*height,0);
    const COLORREF accent=GetSysColor(COLOR_HIGHLIGHT);
    const DWORD outline=premultiplied(GetSysColor(COLOR_WINDOWFRAME),255);
    const DWORD contrast=premultiplied(GetSysColor(COLOR_HIGHLIGHTTEXT),255);
    auto blocks=media::project(analysis.get(),minimumMs,reversed,view.origin,view.width,view.area.right);
    for(const auto& [span,left,right]:blocks) {
        const bool chosen=selected && selected->begin==span.begin;
        const DWORD fill=premultiplied(accent,chosen?110:40);
        const DWORD edge=chosen?premultiplied(accent,255):outline;
        for(int y=view.area.top;y<height;++y) {
            DWORD* row=pixels+size_t(y)*width;
            const bool outer=y==view.area.top || y==height-1;
            std::fill(row+left,row+right,outer?edge:fill);
            if(left>0) row[left]=edge;
            if(right<width) row[right-1]=edge;
            if(chosen && !outer && right-left>3) {
                if(y==view.area.top+1 || y==height-2) std::fill(row+left+1,row+right-1,contrast);
                else {
                    if(left>0) row[left+1]=contrast;
                    if(right<width) row[right-2]=contrast;
                }
            }
        }
    }
    POINT origin{};
    SIZE size{width,height};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    const bool ok=UpdateLayeredWindow(overlay,nullptr,nullptr,&size,memory,&origin,0,&blend,ULW_ALPHA)!=FALSE;
    SelectObject(memory,old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    if(ok) visible=std::move(blocks);
    if(ok && !(GetWindowLongPtrW(overlay,GWL_STYLE)&WS_VISIBLE)) ShowWindow(overlay,SW_SHOWNOACTIVATE);
    return ok;
}
void render(HWND wave) {
    if(!analysis) {hideOverlay();return;}
    auto view=viewport(wave);
    if(!view) return;
    if(!dirty && renderedView && EqualRect(&renderedView->area,&view->area) &&
       renderedView->origin==view->origin && renderedView->width==view->width) return;
    if(compose(wave,*view)) {
        renderedView=view;
        dirty=false;
    }
}
void refresh(HWND wave) {
    if(!showSegments || audition::forwardingClick(wave)) return;
    bool reverse{};
    auto path=audition::previewSource(GetParent(wave),reverse);
    silence::setPreview(path);
    auto result=path.empty()?silence::Result{}:silence::find(path);
    if(path!=source || reverse!=reversed || result!=analysis) {
        cancelGesture();
        selected.reset();
        reversed=reverse;
        source=std::move(path);
        analysis=std::move(result);
        dirty=true;
    }
    render(wave);
}
LRESULT CALLBACK procedure(HWND wave,UINT message,WPARAM keys,LPARAM param,UINT_PTR,DWORD_PTR) {
    if(message==WM_NCDESTROY) {
        visible.clear();
        cancelGesture();
        preview=overlay=nullptr;
        renderedView.reset();
        analysis.reset();
        selected.reset();
        source.clear();
        RemoveWindowSubclass(wave,procedure,subclassId);
        return DefSubclassProc(wave,message,keys,param);
    }
    if(message==WM_PAINT || message==WM_SIZE || message==WM_SYSCOLORCHANGE ||
       message==WM_HSCROLL || message==WM_MOUSEWHEEL || message==WM_MOUSEHWHEEL) {
        const auto result=DefSubclassProc(wave,message,keys,param);
        if(message==WM_SYSCOLORCHANGE) dirty=true;
        if(wave==preview && !audition::forwardingClick(wave)) refresh(wave);
        return result;
    }
    // Programmatic seeks for skip-silence and list clicks belong to REAPER.
    if(audition::forwardingClick(wave)) return DefSubclassProc(wave,message,keys,param);
    const POINT point{GET_X_LPARAM(param),GET_Y_LPARAM(param)};
    if(message==WM_LBUTTONDOWN && !(keys&(MK_SHIFT|MK_CONTROL)) && !(GetKeyState(VK_MENU)&0x8000)) {
        refresh(wave);
        auto view=viewport(wave);
        if(analysis && view && PtInRect(&view->area,point)) {
            selected.reset();
            for(const auto& block:visible) {
                if(point.x>=block.left && point.x<block.right) { selected=block.span; break; }
            }
            dirty=true;
            render(wave);
            SetFocus(wave);
            gesture=Gesture{point,keys};
            SetCapture(wave);
            return 0;
        }
    }
    if(gesture) {
        if(message==WM_CAPTURECHANGED || message==WM_CANCELMODE || message==WM_KILLFOCUS ||
           (message==WM_KEYDOWN && keys==VK_ESCAPE)) {
            cancelGesture();
            if(message==WM_KEYDOWN) return 0;
        } else if(message==WM_MOUSEMOVE) {
            if(gesture->discarded) return 0;
            if(abs(point.x-gesture->start.x)<GetSystemMetrics(SM_CXDRAG) &&
               abs(point.y-gesture->start.y)<GetSystemMetrics(SM_CYDRAG)) return 0;
            if(!selected || !analysis || !(keys&MK_LBUTTON)) {
                gesture->discarded=true;
                return 0;
            }
            const auto down=*gesture;
            cancelGesture();
            auto held=analysis;
            const auto path=source;
            const auto span=*selected;
            if(!segment_drop::prepare(wave,path,*held,span,reversed) || wave!=preview) return 0;
            // The Explorer now owns the exact time selection. Hand the press
            // and movement back to MEpeaks; it owns capture, cursor and drop.
            DefSubclassProc(wave,WM_LBUTTONDOWN,down.keys,MAKELPARAM(down.start.x,down.start.y));
            if(wave!=preview) return 0;
            return DefSubclassProc(wave,message,keys,param);
        } else if(message==WM_LBUTTONUP) {
            const auto down=*gesture;
            cancelGesture();
            if(down.discarded) return 0;
            if(fromStart && selected &&
               audition::playSegment(GetParent(wave),reversed?1-selected->end:selected->begin)) return 0;
            // Replay an ordinary click only after distinguishing it from a drag.
            const auto position=MAKELPARAM(down.start.x,down.start.y);
            DefSubclassProc(wave,WM_LBUTTONDOWN,down.keys,position);
            return DefSubclassProc(wave,WM_LBUTTONUP,keys,position);
        }
    }
    return DefSubclassProc(wave,message,keys,param);
}
}

void setFromStart(bool enabled) { fromStart=enabled; }
void setMinimum(int milliseconds) {
    if(minimumMs==milliseconds) return;
    minimumMs=milliseconds;
    cancelGesture();
    selected.reset();
    dirty=true;
    if(preview) render(preview);
}
void update(HWND explorer,bool enabled) {
    HWND wave=enabled && explorer?GetDlgItem(explorer,1046):nullptr;
    wchar_t type[64]{};
    if(wave && (GetParent(wave)!=explorer || !GetClassNameW(wave,type,64) || wcscmp(type,L"MEpeaks")))
        wave=nullptr;
    if(wave!=preview || enabled!=showSegments) {
        visible.clear();
        showSegments=enabled;
        cancelGesture();
        if(preview) {
            RemoveWindowSubclass(preview,procedure,subclassId);
            if(overlay) DestroyWindow(overlay);
            overlay=nullptr;
            renderedView.reset();
        }
        preview=nullptr;
        selected.reset();
        source.clear();
        analysis.reset();
        if(wave && SetWindowSubclass(wave,procedure,subclassId,0)) preview=wave;
    }
    if(preview) refresh(preview);
}
}
