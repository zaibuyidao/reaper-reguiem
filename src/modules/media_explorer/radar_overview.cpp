#include "radar_overview.hpp"
#include "artwork.hpp"
#include "peaks.hpp"
#include <array>
#include <cstdio>
#ifdef _WIN32
#include <commctrl.h>
#endif

namespace media::overview {
namespace {
constexpr int bins=360;
void (*formatLength)(double,char*,int,double,int){};
int (*theme)(const char*,int){};
struct State {
    std::wstring path;
    uint64_t revision{};
    bool reversed{};
    audition::Timing time;
    std::array<double,bins> levels{};
    covers::Image ring;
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
    uint32_t bg=(GetRValue(paper)<<16)|(GetGValue(paper)<<8)|GetBValue(paper);
    uint32_t green=dark?0x48e687:0x00804a;
    for(int y=-radius;y<=radius;++y)for(int x=-radius;x<=radius;++x){
        double t=position(x,y);
        double level=state.levels[std::min(bins-1,int(t*bins))];
        double d=std::abs(std::hypot(x,y)-.73*radius);
        bool selected=t>=state.time.in && t<=state.time.out;
        auto ink=selected?green:mix(bg,green,.36);
        auto color=mix(bg,ink,.42*std::clamp(1.2-d,0.,1.));
        ring.pixels[(y+radius)*size+x+radius]=mix(color,ink,level*.22*radius+.5-d);
    }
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
    auto font=CreateFont(-std::min(12,g.row),0,0,0,400,0,0,0,0,0,0,0,0,nullptr);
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
    covers::paint(dc,state.ring,dest);
    auto pointer=dark?RGB(230,255,244):RGB(17,56,45);
    auto pen=CreatePen(PS_SOLID,1,pointer);
    auto prev=SelectObject(dc,pen);
    double angle=turn*t.fraction;
    MoveToEx(dc,g.x,g.y,nullptr);
    LineTo(dc,g.x+int(std::lround(std::sin(angle)*g.radius)),g.y-int(std::lround(std::cos(angle)*g.radius)));
    SelectObject(dc,prev);
    DeleteObject(pen);
    RECT center{g.x-1,g.y-1,g.x+2,g.y+2};
    brush=CreateSolidBrush(pointer);
    FillRect(dc,&center,brush);
    DeleteObject(brush);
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
        for(int i=0;i<bins;++i){
            auto [top,bottom]=requiem::amplitude(wave,reversed?bins-1-i:i,bins,204);
            state.levels[i]=std::max(102-top,bottom-102)*.01;
        }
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
