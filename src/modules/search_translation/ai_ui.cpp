#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#endif
#include "ai_ui.hpp"
#include "preview_io.hpp"
#include "toolbar_icon.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace media::sound_search::chips {
namespace {
struct Palette { int bg{},ink{},accent{},button{},buttonText{}; } colors;
int themed(const char* name,int fallback){
    int color=themeColor?themeColor(name,0):-1;
    // col_main_bg can include a high byte of 0xff, e.g. 0xff2d2d2d.
    return color==-1?fallback:color&0xffffff;
}
double luminance(int color){
    auto linear=[](double n){
        n/=255;
        return n<=.04045?n/12.92:std::pow((n+.055)/1.055,2.4);
    };
    return .2126*linear(GetRValue(color))+.7152*linear(GetGValue(color))+.0722*linear(GetBValue(color));
}
double contrast(int a,int b){
    auto x=luminance(a)+.05,y=luminance(b)+.05;
    return std::max(x,y)/std::min(x,y);
}
int readable(int ink,int bg){
    if(contrast(ink,bg)>=4.5)return ink;
    return luminance(bg)>.179?RGB(20,20,20):RGB(250,250,250);
}
}
int background(){return colors.bg;}
int foreground(){return colors.ink;}
int accent(){return colors.accent;}
int button(){return colors.button;}
int buttonText(){return colors.buttonText;}
bool dark(){return luminance(colors.bg)<.179;}
bool refreshColors(HWND explorer,unsigned& version){
    static unsigned revision{};
    // Respect the host's dialog appearance even when its list uses the opposite polarity.
    int bg=GetSysColor(COLOR_WINDOW),fg=GetSysColor(COLOR_BTNTEXT);
#ifndef __APPLE__
    int panel=themed("col_main_bg",bg);
    int list=themed("genlist_bg",panel);
    bool same=(luminance(panel)<.179)==(luminance(list)<.179);
    bg=same?list:panel;
    fg=themed(same?"genlist_fg":"col_main_text",fg);
#ifdef _WIN32
    // Media Explorer can follow REAPER's dark window mode independently of the theme file.
    if(auto tree=explorer?GetDlgItem(explorer,1000):nullptr){
        auto paper=TreeView_GetBkColor(tree),ink=TreeView_GetTextColor(tree);
        if(paper!=CLR_NONE && paper!=CLR_DEFAULT && luminance(paper)<.179){
            bg=paper;
            if(ink!=CLR_NONE && ink!=CLR_DEFAULT)fg=ink;
        }
    }else if(luminance(bg)>=.179){
        // Standalone generation actions can run with Media Explorer closed.
        // REAPER still draws native faders, checkboxes and edits in dark mode.
        auto config=reinterpret_cast<bool(*)(const char*,char*,int)>(hostFunction("get_config_var_string"));
        char mode[16]{};
        if(config && config("win32_darkmode",mode,sizeof(mode)) && !std::strcmp(mode,"1")){
            bg=RGB(42,42,42);
            fg=RGB(255,255,255);
        }
    }
#endif
#endif
    fg=readable(fg,bg);
    auto fill=themed("genlist_selbg",mix(bg,fg,65));
    auto text=themed("genlist_selfg",bg);
    for(int i=0;i<5 && contrast(fill,bg)<2.1;++i)fill=mix(fill,fg,14);
    text=readable(text,fill);
    auto highlight=themed("toolbararmed_color",fill);
    for(int i=0;i<5 && contrast(highlight,bg)<4.5;++i)highlight=mix(highlight,fg,22);
    if(bg==colors.bg && fg==colors.ink && fill==colors.button &&
       text==colors.buttonText && highlight==colors.accent){
        if(version==revision)return false;
    }else{
        colors={bg,fg,highlight,fill,text};
        ++revision;
    }
    version=revision;
    return true;
}
int mix(int a,int b,int percent){
    auto channel=[percent](int x,int y){return (x*(100-percent)+y*percent)/100;};
    return RGB(channel(GetRValue(a),GetRValue(b)),channel(GetGValue(a),GetGValue(b)),
               channel(GetBValue(a),GetBValue(b)));
}
void pill(HDC dc,RECT r,bool selected,bool over,bool focus){
    auto bg=background(),fg=foreground();
    auto color=selected?mix(accent(),fg,over?12:0):mix(bg,fg,over?23:15);
    auto ink=readable(selected?bg:mix(fg,bg,8),color);
    // Share antialiased ends across all keyword lengths in each state.
    static ToolbarIcon ends[2][2];
    auto& cap=ends[selected][over];
    int h=r.bottom-r.top;
    auto circle=[](double x,double y){x-=10;y-=10;return x*x+y*y<=100;};
    cap.draw(dc,{r.left,r.top,r.left+h,r.bottom},h,color,bg,circle);
    cap.draw(dc,{r.right-h,r.top,r.right,r.bottom},h,color,bg,circle);
    RECT center{r.left+h/2,r.top,r.right-h/2,r.bottom};
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&center,brush);
    DeleteObject(brush);
    if(focus){
        int x=(r.left+r.right)/2,y=r.bottom-h/6;
        RECT mark{x-h/5,y,x+h/5,y+std::max(1,h/14)};
        auto cue=CreateSolidBrush(ink);
        FillRect(dc,&mark,cue);
        DeleteObject(cue);
    }
    SetTextColor(dc,ink);
}
}

namespace media::sound_search {
void topmostButton(HWND window,bool attach){
    using Pin=void(*)(HWND);
    auto name=attach?"AttachWindowTopmostButton":"DetachWindowTopmostButton";
    if(auto fn=reinterpret_cast<Pin>(hostFunction(name)))fn(window);
}
bool copyText(HWND window,const std::string& value){
#ifdef _WIN32
    auto text=audition::decode(value.c_str());
    auto size=(text.size()+1)*sizeof(wchar_t);
    auto mem=GlobalAlloc(GMEM_MOVEABLE,size);
#else
    auto& text=value;
    auto size=text.size()+1;
    auto mem=GlobalAlloc(0,int(size));
#endif
    if(!mem)return false;
    auto p=GlobalLock(mem);
    if(!p){GlobalFree(mem);return false;}
    memcpy(p,text.c_str(),size);
    GlobalUnlock(mem);
    if(!OpenClipboard(window)){GlobalFree(mem);return false;}
    EmptyClipboard();
#ifdef _WIN32
    bool ok=SetClipboardData(CF_UNICODETEXT,mem)!=nullptr;
    if(!ok)GlobalFree(mem);
#else
    SetClipboardData(CF_TEXT,mem);
    bool ok=true;
#endif
    CloseClipboard();
    return ok;
}
}
