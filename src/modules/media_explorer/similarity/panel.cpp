#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "waveform_mask.hpp"
#include "artwork.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include <cstdio>
#include <cstdlib>

namespace media::similarity {
std::wstring Reference::label()const{return file.substr(file.find_last_of(L"\\/")+1);}
int Panel::selected() const{
    return int(std::count_if(refs.begin(),refs.end(),[](auto& r){return r.selected;}));
}
void Panel::redraw(){
    if(!window)return;
    syncControls();
    InvalidateRect(window,nullptr,FALSE);
}
void Panel::add(std::vector<Reference> inputs){
    int focus=-1;
    for(auto& input:inputs){
        if(input.file.empty() || input.file.find_first_of(L"\r\n\t")!=input.file.npos)continue;
        auto it=std::find_if(refs.begin(),refs.end(),[&](auto& r){
            return input.file==r.file && input.start==r.start && input.end==r.end;
        });
        if(focus<0)focus=int(it-refs.begin());
        if(it==refs.end())refs.push_back(std::move(input));
    }
    if(focus<0){message="Select audio files first";redraw();return;}
    first=focus;
    select(focus,false,false);
}
void Panel::select(int i,bool ctrl,bool shift){
    if(i<0 || i>=int(refs.size()))return;
    clearPrompt();
    if(shift){
        for(int j=0;j<int(refs.size());++j)refs[j].selected=j>=std::min(anchor,i) && j<=std::max(anchor,i);
    }else{
        if(!ctrl)for(auto& r:refs)r.selected=false;
        refs[i].selected=!refs[i].selected;
        anchor=i;
    }
    redraw();
    search();
}
void Panel::remove(int i){
    if(i<0 || i==playing)stopPlayback();
    else if(i<playing)--playing;
    bool changed=i<0 || refs[i].selected;
    if(i<0){clearPrompt();refs.clear();}
    else refs.erase(refs.begin()+i);
    anchor=std::max(0,std::min(int(refs.size())-1,i));
    if(changed && !refs.empty() && !selected())refs[anchor].selected=true;
    if(changed)search();
    redraw();
}
std::vector<std::string> choose(bool python){
    std::vector<std::string> paths;
#ifdef _WIN32
    std::vector<wchar_t> buffer(65536);
    OPENFILENAMEW picker{};
    picker.lStructSize=sizeof(picker);
    picker.hwndOwner=pane.owner;
    picker.lpstrFile=buffer.data();
    picker.nMaxFile=DWORD(buffer.size());
    picker.lpstrTitle=python?L"Choose Python 3.10–3.12":L"Add reference audio";
    picker.lpstrFilter=python?L"Python executable\0*.exe\0":L"Audio files\0*.wav;*.wave;*.mp3;*.aif;*.aiff;*.flac;*.ogg;*.m4a;*.opus;*.wv;*.caf;*.w64;*.aac;*.wma;*.mp4\0All files\0*.*\0";
    picker.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|(python?0:OFN_ALLOWMULTISELECT);
    if(!GetOpenFileNameW(&picker))return {};
    auto raw=buffer.data();
    auto next=raw+wcslen(raw)+1;
    if(!*next)paths.push_back(silence::utf8(raw));
    else for(;*next;next+=wcslen(next)+1)paths.push_back((fs::path(raw)/next).u8string());
#else
    auto raw=BrowseForFiles(python?"Choose Python 3.10–3.12":"Add reference audio",nullptr,nullptr,!python,"All files\0*.*\0");
    if(!raw)return {};
    auto next=raw+strlen(raw)+1;
    if(python || !*next)paths.emplace_back(raw);
    else for(;*next;next+=strlen(next)+1)paths.push_back((fs::path(raw)/next).string());
    free(raw);
#endif
    return paths;
}
void addFiles(){
    std::vector<Reference> inputs;
    for(auto& path:choose(false))inputs.push_back({audition::decode(path.c_str())});
    if(!inputs.empty())pane.add(std::move(inputs));
}
void handleDrop(HDROP drop){
    std::vector<Reference> inputs;
    auto count=DragQueryFile(drop,UINT(-1),nullptr,0);
    for(unsigned i=0;i<count;++i){
#ifdef _WIN32
        wchar_t file[32768]{};
        if(DragQueryFileW(drop,i,file,32768))inputs.push_back({file});
#else
        char file[8192]{};
        if(DragQueryFile(drop,i,file,8192))inputs.push_back({audition::decode(file)});
#endif
    }
    DragFinish(drop);
    pane.add(std::move(inputs));
}
namespace {
constexpr int panelId=0x72d8;

int mix(int a,int b,int percent){
    auto blend=[&](int x,int y){return x+(y-x)*percent/100;};
    return RGB(blend(GetRValue(a),GetRValue(b)),blend(GetGValue(a),GetGValue(b)),blend(GetBValue(a),GetBValue(b)));
}
void fill(HDC dc,RECT r,int color){
    if(r.right<=r.left || r.bottom<=r.top)return;
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
}
void label(HDC dc,RECT r,const std::string& text,int ink,int align=DT_LEFT){
    if(r.right<=r.left)return;
    SetTextColor(dc,ink);
    int flags=align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS;
#ifdef _WIN32
    DrawTextW(dc,audition::decode(text.c_str()).c_str(),-1,&r,flags);
#else
    DrawText(dc,text.c_str(),-1,&r,flags);
#endif
}
// Cache just the visible strips. Separate selections in the same file
// have the same peak revision but different time bounds.
struct Strip {
    uint64_t revision{};
    double start{},end{};
    requiem::WaveformMask mask;
    covers::Image image;
    int paper{},text{},bar{};
    void draw(HDC dc,RECT r,const requiem::Waveform& wave,double a,double b,int bg,int ink){
        int w=r.right-r.left,h=r.bottom-r.top;
        if(w<1 || h<5 || b<=a || wave.seconds<=0 || wave.bins.empty())return;
        if(mask.width!=w || mask.height!=h || revision!=wave.revision || start!=a || end!=b){
            revision=wave.revision;start=a;end=b;
            image.pixels.clear();
            if(a==0 && b==wave.seconds)mask=requiem::WaveformMask::render(wave,w,h);
            else{
                const auto count=wave.bins.size();
                size_t first=std::min(count-1,size_t(std::max(0.,a)*count/wave.seconds));
                size_t last=std::clamp(size_t(std::ceil(b*count/wave.seconds)),first+1,count);
                requiem::Waveform clip;
                clip.seconds=b-a;
                clip.bins.assign(wave.bins.begin()+first,wave.bins.begin()+last);
                mask=requiem::WaveformMask::render(clip,w,h);
            }
        }
        if(mask.alpha.empty())return;
        if(image.pixels.empty() || paper!=bg || text!=ink || bar!=pane.bar){
            paper=bg;text=ink;bar=pane.bar;
            image.w=w;image.h=h;
#ifdef _WIN32
            image.opaque=true;
#endif
            image.pixels.resize(mask.alpha.size());
            // Keep the full peak envelope behind the title and transport.
            // Reduce contrast near the edges so the foreground stays legible.
            for(int y=0;y<h;++y){
                int edge=std::min(y,h-1-y);
                int opacity=20+28*std::clamp(2*edge-bar,0,bar)/bar;
                for(int x=0;x<w;++x){
                    size_t i=size_t(y)*w+x;
                    auto color=mix(bg,ink,mask.alpha[i]*opacity/255);
                    image.pixels[i]=0xff000000u|(GetRValue(color)<<16)|(GetGValue(color)<<8)|GetBValue(color);
                }
            }
        }
        covers::paint(dc,image,r);
    }
};
std::vector<Strip> strips;
std::string clockText(double seconds){
    int ticks=int(std::round(seconds*100));
    char buf[32];
    snprintf(buf,sizeof(buf),"%d:%02d.%02d",ticks/6000,ticks/100%60,ticks%100);
    return buf;
}
struct CardButtons {
    static constexpr int iconSize=8,radius=iconSize/2,side=16;
    int play,stop,close,upper,lower;
    CardButtons(const Metrics& m,int y)
        :play(4+m.b/2),stop(play+side),close(m.w-4-m.b/2),
         upper(y+m.b/2),lower(y+m.pitch-3-m.b+(m.b-2)/2){}
    bool hit(int x,int y,int cx,int cy) const{
        return x>=cx-side/2 && x<cx-side/2+side && y>=cy-side/2 && y<cy-side/2+side;
    }
    void drawClose(HDC dc,int ink) const{
        int d=radius;
        auto stroke=CreatePen(0,1,ink);
        auto old=SelectObject(dc,stroke);
        MoveToEx(dc,close-d,upper-d,nullptr);LineTo(dc,close+d,upper+d);
        MoveToEx(dc,close+d-1,upper-d,nullptr);LineTo(dc,close-d-1,upper+d);
        SelectObject(dc,old);DeleteObject(stroke);
    }
    void drawTransport(HDC dc,bool playing,int ink,int stopInk) const{
        int r=radius,top=lower-r,bottom=lower+r;
        if(playing){
            int gap=1;
            fill(dc,{play-r,top,play-gap,bottom},ink);
            fill(dc,{play+gap,top,play+r,bottom},ink);
        }else{
            for(int x=-r;x<r;++x){
                int half=(r-x+1)/2;
                fill(dc,{play+x,lower-half,play+x+1,lower+half},ink);
            }
        }
        fill(dc,{stop-r,top,stop+r,bottom},stopInk);
    }
};
void transport(HDC dc,const Metrics& m,const CardButtons& buttons,int i,int bottom,double length,int bg,int ink){
    bool active=i==pane.playing;
    int b=m.b,top=bottom-b;
    buttons.drawTransport(dc,active && !pane.paused,ink,active?ink:mix(bg,ink,40));
    std::string time=length>0?clockText(length):"";
    if(active){
        time=clockText(pane.elapsed);
        if(m.w>=9*b)time+=" / "+clockText(pane.duration);
        int width=m.w-7;
        fill(dc,{3,bottom-2,m.w-4,bottom},mix(bg,ink,24));
        int x=3+int(width*std::clamp(pane.elapsed/pane.duration,0.,1.));
        fill(dc,{3,bottom-2,x,bottom},ink);
    }else if(pane.refs[i].end>pane.refs[i].start && m.w>=9*b)time="Selection · "+time;
    label(dc,{buttons.stop+b/2,top,m.w-8,bottom-2},time,active?ink:mix(bg,ink,78),DT_RIGHT);
}
void paint(HWND h,HDC dc,const RECT& dirty){
    Metrics m(h);
    int w=m.w,b=m.b;
    int bg=GetSysColor(COLOR_WINDOW),ink=GetSysColor(COLOR_BTNTEXT),accent=mix(bg,ink,60);
#ifdef _WIN32
    accent=GetSysColor(COLOR_HIGHLIGHT);
    auto tree=GetDlgItem(pane.owner,1000);
    auto paper=TreeView_GetBkColor(tree),text=TreeView_GetTextColor(tree);
    if(paper!=CLR_NONE)bg=paper;
    if(text!=CLR_NONE)ink=text;
    auto font=SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0);
    auto old=SelectObject(dc,font?HFONT(font):GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc,TRANSPARENT);
#elif defined(__linux__)
    // On macOS keep the matching SWELL window and text colors. REAPER's
    // main text color can stay dark even in a dark Cocoa window.
    if(theme){
        int paper=theme("col_main_bg",0),text=theme("col_main_text",0);
        if(paper>=0)bg=paper&0xffffff;
        if(text>=0)ink=text&0xffffff;
        accent=mix(bg,ink,60);
    }
#endif
    int soft=mix(bg,ink,72),highlight=mix(bg,accent,35);
    fill(dc,dirty,bg);
    if(pane.refs.empty())
        label(dc,{4,m.top,w-4,m.bottom},w<155?"Drop audio here":"Drop reference audio here",ink,DT_CENTER);
    strips.resize(std::min(m.count,int(pane.refs.size())));
    for(int i=pane.first;i<int(pane.refs.size()) && i<pane.first+m.count;++i){
        int y=m.top+(i-pane.first)*m.pitch,bottom=y+m.pitch-3;
        if(m.pitch<2*b+3 || bottom>m.bottom)break;
        if(dirty.bottom<=y || dirty.top>=bottom)continue;
        auto& ref=pane.refs[i];
        int card=ref.selected?highlight:mix(bg,ink,5);
        fill(dc,{3,y,w-4,bottom},card);
        auto wave=pane.peaks.find(ref.file);
        double end=ref.end>ref.start?ref.end:wave?wave->seconds:0.;
        if(wave)end=std::min(end,wave->seconds);
        if(wave)strips[i-pane.first].draw(dc,{3,y,w-4,bottom},*wave,ref.start,end,card,ink);
        CardButtons buttons(m,y);
        if(dirty.top<bottom-b){
            label(dc,{8,y,w-b-4,y+b},silence::utf8(ref.label()),ink);
            buttons.drawClose(dc,ink);
        }
        transport(dc,m,buttons,i,bottom,end-ref.start,card,ink);
    }
    int total=int(pane.refs.size());
    if(total>m.count){
        int span=std::max(1,m.bottom-m.top);
        fill(dc,{w-3,m.top+span*pane.first/total,w,m.top+span*(pane.first+m.count)/total},soft);
    }
    if(m.bottom!=m.footer)label(dc,{4,m.bottom,w-4,m.footer},pane.message,soft);
    else label(dc,{m.retry()?m.audioSearchRight()+3:4,m.footer+3,m.divider-3,m.h-3},pane.message,soft);
#ifdef _WIN32
    if(old)SelectObject(dc,old);
#endif
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    if(msg==WM_COMMAND){controlCommand(w);return 0;}
    if(msg==WM_RBUTTONUP || msg==WM_CONTEXTMENU)return 0;
#ifdef _WIN32
    if(msg==WM_CTLCOLORLISTBOX || msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLOREDIT)
        return SendMessage(GetParent(h),WM_CTLCOLOREDIT,w,l);
#endif
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);
#ifdef _WIN32
        auto r=ps.rcPaint;
        int width=r.right-r.left,height=r.bottom-r.top;
        auto buffer=CreateCompatibleDC(dc);
        auto bitmap=CreateCompatibleBitmap(dc,width,height);
        auto old=SelectObject(buffer,bitmap);
        SetViewportOrgEx(buffer,-r.left,-r.top,nullptr);
        paint(h,buffer,r);
        BitBlt(dc,r.left,r.top,width,height,buffer,r.left,r.top,SRCCOPY);
        SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);
#else
        RECT r=ps.rcPaint;
        if(r.right<=r.left || r.bottom<=r.top)GetClientRect(h,&r);
        paint(h,dc,r);
#endif
        EndPaint(h,&ps);
        return 0;
    }
    if(msg==WM_DROPFILES){handleDrop(HDROP(w));return 0;}
    if(msg==WM_LBUTTONDOWN || (msg==WM_MOUSEMOVE && GetCapture()==h)){
        Metrics m(h);
        int x=short(LOWORD(l)),y=short(HIWORD(l));
        if(msg==WM_LBUTTONDOWN && x>=m.w-6 && y>=m.top && y<m.bottom && int(pane.refs.size())>m.count)
            SetCapture(h);
        if(GetCapture()==h){
            int n=int(pane.refs.size());
            pane.first=std::clamp((y-m.top)*n/std::max(1,m.bottom-m.top)-m.count/2,0,std::max(0,n-m.count));
            pane.redraw();
        }
        return 0;
    }
    if(msg==WM_MOUSEWHEEL){
        pane.first+=short(HIWORD(w))>0?-1:1;
        pane.redraw();return 0;
    }
    if(msg==WM_SETCURSOR){
        SetCursor(LoadCursor(nullptr,IDC_ARROW));
        return 1;
    }
    if(msg==WM_LBUTTONUP){
        if(GetCapture()==h){ReleaseCapture();return 0;}
        Metrics m(h);
        int x=short(LOWORD(l)),y=short(HIWORD(l));
        if(y>=m.top && y<m.bottom && x>=3 && x<m.w-4 && m.pitch>=2*m.b+3){
            int i=pane.first+(y-m.top)/m.pitch;
            int offset=(y-m.top)%m.pitch;
            if(i<int(pane.refs.size()) && i<pane.first+m.count && offset<m.pitch-3){
                CardButtons buttons(m,y-offset);
                if(buttons.hit(x,y,buttons.close,buttons.upper))pane.remove(i);
                else if(buttons.hit(x,y,buttons.play,buttons.lower))pane.togglePlayback(i);
                else if(buttons.hit(x,y,buttons.stop,buttons.lower)){
                    if(i==pane.playing)pane.stopPlayback();
                }else{
#ifdef _WIN32
                    pane.select(i,(w&MK_CONTROL)!=0,(w&MK_SHIFT)!=0);
#else
                    pane.select(i,(GetAsyncKeyState(VK_CONTROL)&0x8000)!=0,(GetAsyncKeyState(VK_SHIFT)&0x8000)!=0);
#endif
                }
            }
        }
        return 0;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
}
Metrics::Metrics(HWND window){
    RECT r{};GetClientRect(window,&r);
    w=r.right;h=r.bottom;b=pane.bar;
    top=3*b+13;footer=h-b-6;
    bottom=footer-((w<240 && h>=8*b+18)?b:0);
    int available=bottom-top;
    count=std::max(1,available/(2*b+std::max(10,b/2)));
    pitch=std::max(1,std::min(3*b+b/2,available/count));
    divider=std::max(w/2,w-7*b/2);
    pane.first=std::clamp(pane.first,0,std::max(0,int(pane.refs.size())-count));
}
void Panel::redrawTransport(){
    if(!window)return;
    Metrics m(window);
    if(playing<first || playing>=first+m.count)return;
    int bottom=m.top+(playing-first+1)*m.pitch-3;
    RECT strip{3,bottom-m.b,m.w-4,bottom};
    InvalidateRect(window,&strip,FALSE);
}
void Panel::tick(){
    if(!window || !IsWindowVisible(window))return;
    syncControls();
    Metrics m(window);
    std::vector<std::wstring> visible;
    for(int i=first;i<int(refs.size()) && i<first+m.count;++i)visible.push_back(refs[i].file);
    peaks.setVisible(visible);
    if(peaks.tick())redraw();
}
void layout(HWND parent,bool visible,int width,int height,int bar){
    pane.bar=bar;
    if(!visible){
        if(pane.playing>=0)pane.stopPlayback();
        if(pane.window)ShowWindow(pane.window,SW_HIDE);
        strips.clear();
        pane.peaks.setVisible({});
        return;
    }
    if(!pane.window){
#ifdef _WIN32
        pane.window=CreateWindowExW(WS_EX_ACCEPTFILES,L"Static",L"",WS_CHILD|SS_NOTIFY|WS_CLIPSIBLINGS|WS_CLIPCHILDREN,
            0,0,0,0,parent,HMENU(INT_PTR(panelId)),nullptr,nullptr);
        if(pane.window)SetWindowSubclass(pane.window,proc,1,0);
#else
        pane.window=SWELL_CreateDialog(nullptr,nullptr,parent,(DLGPROC)proc,0);
        if(pane.window){
            SetWindowLong(pane.window,GWL_ID,panelId);
            SetWindowLong(pane.window,GWL_EXSTYLE,GetWindowLong(pane.window,GWL_EXSTYLE)|WS_EX_ACCEPTFILES);
        }
#endif
        if(pane.window)createControls();
    }
    if(!pane.window)return;
    SetWindowPos(pane.window,HWND_TOP,1,1,std::max(1,width),std::max(1,height),SWP_NOACTIVATE);
    ShowWindow(pane.window,SW_SHOW);
    pane.redraw();
}
}
