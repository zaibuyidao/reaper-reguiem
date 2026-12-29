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
#include <array>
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
    if(!combine)clearPrompt();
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
    if(playing>=0 && (i<0 || i==playing))stopPlayback();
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
void captionTint(HDC dc,RECT r,int paper,int ink){
    const int color=mix(paper,ink,7);
    constexpr unsigned char opacity=166; // 65% tint, 35% waveform
#ifdef _WIN32
    auto src=CreateCompatibleDC(dc);
    if(!src)return;
    auto pixel=CreateCompatibleBitmap(dc,1,1);
    if(pixel){
        auto old=SelectObject(src,pixel);
        SetPixelV(src,0,0,color);
        AlphaBlend(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,src,0,0,1,1,
                   {AC_SRC_OVER,0,opacity,0});
        SelectObject(src,old);
        DeleteObject(pixel);
    }
    DeleteDC(src);
#else
    auto brush=CreateSolidBrushAlpha(color,opacity/255.f);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
#endif
}
void label(HDC dc,RECT r,const std::string& text,int ink,int align=DT_LEFT,std::optional<int> paper={}){
    if(text.empty() || r.right<=r.left)return;
    SetTextColor(dc,ink);
#ifdef _WIN32
    auto wide=audition::decode(text.c_str());
    auto draw=[&](RECT& box,int flags){DrawTextW(dc,wide.c_str(),-1,&box,flags);};
#else
    auto draw=[&](RECT& box,int flags){DrawText(dc,text.c_str(),-1,&box,flags);};
#endif
    constexpr int flags=DT_SINGLELINE|DT_NOPREFIX;
    if(paper){
        // Pad only the actual caption, leaving the rest of the waveform visible.
        RECT size{};
        draw(size,flags|DT_CALCRECT);
        int width=std::min(int(r.right-r.left),int(size.right-size.left));
        int pad=std::max(0,int(r.bottom-r.top-size.bottom+size.top-2)/2);
        int left=align==DT_RIGHT?r.right-width:r.left;
        captionTint(dc,{left-3,r.top+pad,left+width+3,r.bottom-pad},*paper,ink);
    }
    draw(r,flags|align|DT_VCENTER|DT_END_ELLIPSIS);
}
// Cache just the visible strips. Separate selections in the same file
// have the same peak revision but different time bounds.
struct Strip {
    uint64_t revision{};
    double start{},end{};
    requiem::WaveformMask mask;
    covers::Image image;
    int paper{},text{};
    const requiem::WaveformMask* draw(HDC dc,RECT r,const requiem::Waveform& wave,double a,double b,int bg,int ink){
        int w=r.right-r.left,h=r.bottom-r.top;
        if(w<1 || h<5 || b<=a || wave.seconds<=0 || wave.bins.empty())return nullptr;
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
        if(mask.alpha.empty())return nullptr;
        if(image.pixels.empty() || paper!=bg || text!=ink){
            paper=bg;text=ink;
            image.w=w;image.h=h;
#ifdef _WIN32
            image.opaque=true;
#endif
            image.pixels.resize(mask.alpha.size());
            // Use GetPeaksBitmap coverage at full contrast, just like the file list.
            std::array<uint32_t,256> palette;
            for(unsigned alpha=0;alpha<palette.size();++alpha){
                auto blend=[alpha](unsigned x,unsigned y){return (x*(255-alpha)+y*alpha+127)/255;};
                palette[alpha]=0xff000000u|(blend(GetRValue(bg),GetRValue(ink))<<16)|
                           (blend(GetGValue(bg),GetGValue(ink))<<8)|blend(GetBValue(bg),GetBValue(ink));
            }
            std::transform(mask.alpha.begin(),mask.alpha.end(),image.pixels.begin(),
                           [&](uint8_t alpha){return palette[alpha];});
        }
        covers::paint(dc,image,r);
        return &mask;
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
    void drawClose(HDC dc,int paper,int ink) const{
        constexpr int d=side/2-1;
        captionTint(dc,{close-d,upper-d,close+d,upper+d},paper,ink);
        // GDI and SWELL disagree on whether a line includes its last pixel.
        const int left=close-radius,top=upper-radius;
        auto brush=CreateSolidBrush(ink);
        for(int row=0;row<iconSize;++row){
            for(int x:{left+row,left+iconSize-1-row}){
                RECT pixel{x,top+row,x+1,top+row+1};
                FillRect(dc,&pixel,brush);
            }
        }
        DeleteObject(brush);
    }
    // Sample the cached waveform only, so the moving cursor cannot change an icon's color.
    int transportInk(int cx,const RECT& bounds,const requiem::WaveformMask* mask,int paper,int ink,bool enabled) const{
        int coverage=0;
        if(mask){
            const int x=cx-bounds.left,y=lower-bounds.top;
            for(int row=std::max(0,y-radius);row<std::min(mask->height,y+radius);++row)
                for(int col=std::max(0,x-radius);col<std::min(mask->width,x+radius);++col)
                    coverage+=mask->alpha[row*mask->width+col];
        }
        const bool dense=coverage>255*iconSize*iconSize/2;
        const int contrast=enabled?85:40;
        return mix(paper,ink,dense?100-contrast:contrast);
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
void timeLabel(HDC dc,const Metrics& m,const CardButtons& buttons,int i,int bottom,double length,int bg,int ink){
    bool active=i==pane.playing;
    int b=m.b,top=bottom-b;
    std::string time=length>0?clockText(length):"";
    if(active){
        time=clockText(pane.elapsed);
        if(m.w>=9*b)time+=" / "+clockText(pane.duration);
    }else if(pane.refs[i].end>pane.refs[i].start && m.w>=9*b)time="Selection · "+time;
    label(dc,{buttons.stop+b/2,top,m.w-8,bottom-2},time,ink,DT_RIGHT,bg);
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
    SetBkMode(dc,TRANSPARENT);
    int soft=mix(bg,ink,72),highlight=mix(bg,accent,35);
    fill(dc,dirty,bg);
    if(pane.combine){
        int y=m.sliderTop(),side=m.weightLabelWidth();
        bool compact=side<3*b;
        label(dc,{5,y,side+2,y+b},(compact?"":"Audio ")+std::to_string(100-pane.textWeight)+"%",ink);
        label(dc,{w-side-2,y,w-5,y+b},(compact?"":"Text ")+std::to_string(pane.textWeight)+"%",ink,DT_RIGHT);
    }
    if(pane.refs.empty())
        label(dc,{4,m.top,w-4,m.bottom},w<155?"Drop audio here":"Drop reference audio here",ink,DT_CENTER);
    strips.resize(std::min(m.count,int(pane.refs.size())));
    for(int i=pane.first;i<int(pane.refs.size()) && i<pane.first+m.count;++i){
        const auto bounds=m.strip(i-pane.first);
        int y=bounds.top,bottom=bounds.bottom;
        if(m.pitch<2*b+3 || bottom>m.bottom)break;
        if(dirty.bottom<=y || dirty.top>=bottom)continue;
        auto& ref=pane.refs[i];
        int card=ref.selected?highlight:mix(bg,ink,5);
        fill(dc,bounds,card);
        auto wave=pane.peaks.find(ref.file);
        double end=ref.end>ref.start?ref.end:wave?wave->seconds:0.;
        if(wave)end=std::min(end,wave->seconds);
        const auto* mask=wave?strips[i-pane.first].draw(dc,bounds,*wave,ref.start,end,card,ink):nullptr;

        // Keep the cursor above the waveform and beneath the captions and icons.
        const bool active=i==pane.playing;
        const int width=bounds.right-bounds.left;
        if(active && pane.duration>0 && width>0){
            const int x=bounds.left+std::clamp(int(width*pane.elapsed/pane.duration),0,width-1);
            // Media Explorer uses its grid/markers color for the 1 px play cursor.
            const int cursor=theme?theme("explorer_grid",0):-1;
            fill(dc,{x,y,x+1,bottom},cursor<0?ink:cursor);
        }

        CardButtons buttons(m,y);
        if(dirty.top<bottom-b){
            label(dc,{8,y,w-b-4,y+b},silence::utf8(ref.label()),ink,DT_LEFT,card);
            buttons.drawClose(dc,card,ink);
        }
        buttons.drawTransport(dc,active && !pane.paused,
                              buttons.transportInk(buttons.play,bounds,mask,card,ink,true),
                              buttons.transportInk(buttons.stop,bounds,mask,card,ink,active));
        timeLabel(dc,m,buttons,i,bottom,end-ref.start,card,ink);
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
    if(msg==WM_HSCROLL){weightChanged();return 0;}
    if(msg==WM_RBUTTONUP || msg==WM_CONTEXTMENU)return 0;
#ifdef _WIN32
    if(msg==WM_CTLCOLOREDIT)
        return SendMessage(pane.owner,msg,w,l);
    // REAPER's horizontal fader asks its parent for the dialog background.
    if(msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORLISTBOX || msg==WM_CTLCOLORSTATIC)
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
        if(msg==WM_MOUSEMOVE || GetCapture()==h)return 0;
    }
    if(msg==WM_MOUSEWHEEL){
        pane.first+=short(HIWORD(w))>0?-1:1;
        pane.redraw();return 0;
    }
    if(msg==WM_SETCURSOR){
        if(reinterpret_cast<HWND>(w)!=h)return 0; // Let native children choose their cursors.
        SetCursor(LoadCursor(nullptr,IDC_ARROW));
        return 1;
    }
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONUP){
        if(GetCapture()==h){ReleaseCapture();return 0;}
        // Releasing a seek over a button or filename must not trigger a second action.
        const bool wasSeeking=pane.wavePressed;
        pane.wavePressed=false;
        if(msg==WM_LBUTTONUP && wasSeeking)return 0;
        Metrics m(h);
        int x=short(LOWORD(l)),y=short(HIWORD(l));
        if(y>=m.top && y<m.bottom && m.pitch>=2*m.b+3){
            const int slot=(y-m.top)/m.pitch;
            const int i=pane.first+slot;
            const auto bounds=m.strip(slot);
            const POINT point{x,y};
            if(i<int(pane.refs.size()) && slot<m.count && PtInRect(&bounds,point)){
                CardButtons buttons(m,bounds.top);
                const bool close=buttons.hit(x,y,buttons.close,buttons.upper);
                const bool play=buttons.hit(x,y,buttons.play,buttons.lower);
                const bool stop=buttons.hit(x,y,buttons.stop,buttons.lower);
#ifdef _WIN32
                const bool ctrl=(w&MK_CONTROL)!=0,shift=(w&MK_SHIFT)!=0;
#else
                const bool ctrl=(GetAsyncKeyState(VK_CONTROL)&0x8000)!=0,shift=(GetAsyncKeyState(VK_SHIFT)&0x8000)!=0;
#endif
                const bool titleRow=y<bounds.top+m.b;
                if(msg==WM_LBUTTONDOWN){
                    pane.wavePressed=!close && !play && !stop && !titleRow && !ctrl && !shift;
                    if(pane.wavePressed)
                        pane.togglePlayback(i,double(x-bounds.left)/(bounds.right-bounds.left));
                }else if(close)pane.remove(i);
                else if(play)pane.togglePlayback(i);
                else if(stop){
                    if(i==pane.playing)pane.stopPlayback();
                }else if(titleRow || ctrl || shift){
                    pane.select(i,ctrl,shift);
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
    top=(pane.combine?sliderTop()+b:3*b+12+b)+4;footer=h-b-6;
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
    RECT strip=m.strip(playing-first);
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
