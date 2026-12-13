#include "radar_overview.hpp"
#include "artwork.hpp"
#include "waveform_mask.hpp"
#include <cstdio>
#ifdef _WIN32
#include <commctrl.h>
#endif

namespace media::overview {
namespace {
constexpr double halfWidth=.65; // shared by the baseline and playback hand
void (*formatLength)(double,char*,int,double,int){};
int (*theme)(const char*,int){};
struct State {
    std::wstring path;
    uint64_t revision{};
    bool reversed{};
    audition::Timing time;
    requiem::WaveformMask strip;
    covers::Image ring,frame;
    int paper{-1};
} state;

struct Layout {
    int row,x,y,radius;
};
Layout layout(HWND panel){
    RECT r{};
    GetClientRect(panel,&r);
    int w=r.right,h=r.bottom;
    int row=std::clamp((h-36)/4,10,16);
    int top=4*row+2;
    return {row,w/2,(top+h)/2,std::max(0,std::min(w,h-top)/2-2)};
}
uint32_t mix(uint32_t a,uint32_t b,double amount){
    unsigned n=unsigned(std::clamp(amount,0.,1.)*256);
    auto channel=[&](unsigned mask){return (((a&mask)*(256-n)+(b&mask)*n)>>8)&mask;};
    return 0xff000000u|channel(0xff00ff)|channel(0xff00);
}
double strokeCoverage(double distance){
    return std::clamp(halfWidth+.5-distance,0.,1.);
}
// Wrap the host bitmap clockwise, with positive samples facing out.
// Skip its straight silence line so the blue circular baseline stays visible.
double sampleRing(int x,int y,double center,double scale){
    const auto& strip=state.strip;
    if(strip.alpha.empty())return 0;
    const int mid=strip.height/2,skip=strip.axisRadius+1;
    if(skip>mid)return 0;
    unsigned sum=0;
    // Area sample the polar transform once when building the cached ring.
    for(int v=-1;v<=1;++v)for(int u=-1;u<=1;++u){
        const double dx=x+u/3.,dy=y+v/3.;
        const double offset=(std::sqrt(dx*dx+dy*dy)-center)/scale;
        if(std::abs(offset)>=1)continue;
        int col=std::min(strip.width-1,int(position(dx,dy)*strip.width));
        if(state.reversed)col=strip.width-1-col;
        const int distance=skip+int(std::abs(offset)*(mid-skip+1));
        const int row=offset>=0?mid-distance:mid+distance;
        sum+=strip.alpha[row*strip.width+col];
    }
    return sum/(9.*255);
}
// Cache the polar projection. A transport tick only moves the hand and updates text.
void project(int radius,int paper,bool dark){
    auto& ring=state.ring;
    int size=2*radius+1;
    if(ring.w==size && state.paper==paper)return;
    state.paper=paper;
    ring.w=ring.h=size;
#ifdef _WIN32
    ring.opaque=true;
#endif
    ring.pixels.resize(size*size);
    const uint32_t bg=0xff000000u|(GetRValue(paper)<<16)|(GetGValue(paper)<<8)|GetBValue(paper);
    const uint32_t green=dark?0x48e687:0x00804a;
    const uint32_t baseline=dark?0x7899b9:0x496b90;
    const auto mutedGreen=mix(bg,green,.36),mutedLine=mix(bg,baseline,.55);
    // Align the four extrema to pixel centers so the long, almost horizontal
    // or vertical sections never split evenly across two faint rows.
    const double center=std::round(.73*radius),scale=.22*radius;
    for(int y=-radius;y<=radius;++y)for(int x=-radius;x<=radius;++x){
        auto& pixel=ring.pixels[(y+radius)*size+x+radius];
        const double r=std::sqrt(double(x*x+y*y)),d=std::abs(r-center);
        if(d>=scale+.5){pixel=bg;continue;}
        const double t=position(x,y);
        const bool selected=t>=state.time.in && t<=state.time.out;
        const auto line=mix(bg,selected?baseline:mutedLine,strokeCoverage(d));
        pixel=mix(line,selected?green:mutedGreen,sampleRing(x,y,center,scale));
    }
}
// Keep the axis and tip at subpixel precision. Only the bounds of the
// raster loop are rounded, so a shallow slope never snaps to a pixel row.
const covers::Image& withHand(int radius,double fraction,bool dark){
    auto& frame=state.frame;
    frame=state.ring;
    const uint32_t ink=dark?0xe6fff4:0x11382d;
    const double angle=turn*fraction,dx=std::sin(angle),dy=-std::cos(angle);
    constexpr double dotRadius=1.6;
    const double length=radius-halfWidth;
    const int pad=int(std::ceil(dotRadius+.5));
    auto limit=[&](double component){
        return std::clamp(int(std::ceil(component*length+halfWidth+.5)),pad,radius);
    };
    const int left=-limit(-dx),right=limit(dx),top=-limit(-dy),bottom=limit(dy);
    for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x){
        // Blend the hand and solid center dot once, including their overlap.
        const double along=std::clamp(x*dx+y*dy,0.,length);
        const double u=x-along*dx,v=y-along*dy;
        double coverage=strokeCoverage(std::sqrt(u*u+v*v));
        if(std::abs(x)<=pad && std::abs(y)<=pad)
            coverage=std::max(coverage,dotRadius+.5-std::sqrt(double(x*x+y*y)));
        if(coverage<=0)continue;
        auto& pixel=frame.pixels[(y+radius)*frame.w+x+radius];
        pixel=mix(pixel,ink,coverage);
    }
    return frame;
}
void stamp(char* buf,int size,double seconds){
    if(formatLength){
        formatLength(seconds,buf,size,0,5);
        return;
    }
    int ms=int(std::lround(seconds*1000));
    std::snprintf(buf,size,"%d:%02d.%03d",ms/60000,ms/1000%60,ms%1000);
}
void render(HWND panel,HDC dc,RECT r){
    auto g=layout(panel);
    int bg=GetSysColor(COLOR_3DFACE);
#ifdef _WIN32
    auto paper=ListView_GetBkColor(GetDlgItem(GetParent(panel),1001));
    if(paper!=CLR_NONE)bg=paper;
#else
    int paper=theme?theme("col_main_bg",0):-1;
    if(paper>=0)bg=paper&0xffffff;
#endif
    bool dark=GetGValue(bg)<128;
    auto brush=CreateSolidBrush(bg);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
    auto& t=state.time;
    const char* names[]={"Current","In","Out","Duration"};
    double values[]={t.fraction,t.in,t.out,t.out-t.in};
#ifdef _WIN32
    auto font=CreateFontA(-std::min(12,g.row),0,0,0,400,0,0,0,0,0,0,0,0,"Segoe UI");
#else
    // SWELL on macOS copies the face name even for the default font.
    auto font=CreateFont(-std::min(12,g.row),0,0,0,400,0,0,0,0,0,0,0,0,"");
#endif
    auto old=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    for(int i=0;i<4;++i){
        char text[64]="--:--:--:--";
        if(t.seconds>0)stamp(text,sizeof(text),values[i]*t.seconds);
        RECT label{4,i*g.row,51,(i+1)*g.row},value{51,label.top,r.right-4,label.bottom};
        const int flags=DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX;
#ifdef _WIN32
        auto print=DrawTextA;
#else
        auto print=DrawText;
#endif
        SetTextColor(dc,dark?RGB(180,188,189):RGB(80,90,95));
        print(dc,names[i],-1,&label,flags|DT_LEFT);
        SetTextColor(dc,dark?RGB(240,245,243):RGB(24,35,32));
        print(dc,text,-1,&value,flags|DT_RIGHT);
    }
    SelectObject(dc,old);
    DeleteObject(font);
    if(g.radius<4)return;
    project(g.radius,bg,dark);
    RECT dest{g.x-g.radius,g.y-g.radius,g.x+g.radius+1,g.y+g.radius+1};
    covers::paint(dc,withHand(g.radius,t.fraction,dark),dest);
}
}
void init(void* (*get)(const char*)){
    formatLength=reinterpret_cast<decltype(formatLength)>(get("format_timestr_len"));
    theme=reinterpret_cast<decltype(theme)>(get("GetThemeColor"));
}
void reset(){state={};}
bool update(const std::wstring& path,const requiem::Waveform* wave,bool reversed,audition::Timing timing){
    auto revision=wave?wave->revision:0;
    bool changed=path!=state.path || reversed!=state.reversed || revision!=state.revision;
    if(changed){
        state.path=path;
        state.reversed=reversed;
        state.revision=revision;
        state.strip=wave?requiem::WaveformMask::render(*wave,360,33):requiem::WaveformMask{};
    }
    if(timing.seconds<=0 && wave)timing.seconds=wave->seconds;
    auto& last=state.time;
    if(changed || last.in!=timing.in || last.out!=timing.out){
        state.ring.w=0;
        changed=true;
    }
    changed=changed || last.fraction!=timing.fraction || last.seconds!=timing.seconds;
    last=timing;
    return changed;
}
void click(HWND panel,int x,int y){
    auto g=layout(panel);
    double dx=x-g.x,dy=y-g.y,d=std::hypot(dx,dy);
    if(g.radius<4 || d<2 || d>g.radius+1)return;
    auto explorer=GetParent(panel);
    bool reversed{};
    if(audition::previewSource(explorer,reversed)==state.path && !state.path.empty())
        audition::seekOverview(explorer,position(dx,dy));
}
void draw(HWND panel,HDC dc){
    RECT r{};
    GetClientRect(panel,&r);
#ifdef _WIN32
    auto buffer=CreateCompatibleDC(dc);
    auto bitmap=CreateCompatibleBitmap(dc,r.right,r.bottom);
    auto old=SelectObject(buffer,bitmap);
    render(panel,buffer,r);
    BitBlt(dc,0,0,r.right,r.bottom,buffer,0,0,SRCCOPY);
    SelectObject(buffer,old);
    DeleteObject(bitmap);
    DeleteDC(buffer);
#else
    render(panel,dc,r);
#endif
}
}
