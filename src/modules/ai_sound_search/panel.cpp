#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "panel.hpp"
#include "panel_size.hpp"
#include "choice_view.hpp"
#include "search_button.hpp"
#include "settings.hpp"
#include "polish.hpp"
#include "search_translation.hpp"
#include "search_tags.hpp"
#include "similarity.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include <algorithm>
#include <cstring>

#ifndef _WIN32
struct SWELL_DialogResourceIndex {
    const char* resid;
    const char* title;
    int flags;
    void (*create)(HWND,int);
    int width,height;
    SWELL_DialogResourceIndex* next;
};
#endif

namespace media::sound_search {
namespace {
using ::sound_search::Match;
enum Id { Target=1400,Settings=1402,Description,Analyze,Results,Status,Search=1408,Splitter };
enum Menu { Copy=1,Append,Any,All };
enum class Layout { fit, frame, minimum };
HWND window{},owner{},picker{},edit{};
unsigned colorVersion{};
constexpr char sizeKey[]="AISoundSearchPanelSize";
const char* readPanelSize(){
    using Read=const char*(*)(const char*,const char*);
    auto read=reinterpret_cast<Read>(hostFunction("GetExtState"));
    return read?read("Requiem",sizeKey):nullptr;
}
void savePanelSize(const char* value){
    using Save=void(*)(const char*,const char*,const char*,bool);
    auto save=reinterpret_cast<Save>(hostFunction("SetExtState"));
    if(save)save("Requiem",sizeKey,value,true);
}
translation::Session session;
::sound_search::Counts counts;
std::string requested,statusText;
bool busy{},similarTarget{},polishing{};
int operation=Any;
int baseWidth{},baseHeight{},frameWidth{},frameHeight{};
int inputHeight{},preferredInput{},resultSpace{},lastHeight{};
::sound_search::PanelSize remembered;
bool fitting{},sizeChanged{};
int dx(int x){return x*baseWidth/340;}
int dy(int y){return y*baseHeight/162;}
int footerHeight(){return dy(25);}
int minWidth(){return dx(230);}
int minInput(){return dy(25);}
int rowHeight(){return dy(19);}
int resultsPadding(){return chips::choices.items.empty()?0:dy(3);}
int minHeight(){
    return minInput()+footerHeight()+2*resultsPadding()+(chips::choices.items.empty()?0:rowHeight());
}
#ifdef _WIN32
int editBackground(){
    auto bg=chips::background();
    return chips::dark()?chips::mix(bg,chips::foreground(),4):chips::mix(bg,RGB(255,255,255),50);
}
#endif
void preview();
void contextMenu();
void arrange(Layout mode=Layout::fit);

void drawPreview(HDC dc,RECT area){
    auto text=[&](const std::string& value,RECT& r,int flags){
        flags|=DT_NOPREFIX|DT_SINGLELINE;
        if(!(flags&DT_CALCRECT))flags|=DT_VCENTER|DT_END_ELLIPSIS;
#ifdef _WIN32
        DrawTextW(dc,audition::decode(value.c_str()).c_str(),-1,&r,flags);
#else
        DrawText(dc,value.c_str(),-1,&r,flags);
#endif
    };
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,chips::mix(chips::foreground(),chips::background(),12));
    RECT measured{};
    text(statusText,measured,DT_CALCRECT);
    if(measured.right>area.right-area.left){
        // Prefer a whole alternative on each line to splitting a phrase.
        auto splitAt=[&](const char* separator){
            auto middle=statusText.size()/2;
            auto first=statusText.rfind(separator,middle),last=statusText.find(separator,middle);
            if(first==statusText.npos)return last;
            return last==statusText.npos || middle-first<=last-middle?first:last;
        };
        auto pos=splitAt(" OR ");
        if(pos==statusText.npos)pos=splitAt(", ");
        if(pos==statusText.npos)pos=splitAt(" ");
        if(pos!=statusText.npos){
            RECT top=area;
            area.top=top.bottom=(area.top+area.bottom)/2;
            if(statusText[pos]==',')++pos;
            text(statusText.substr(0,pos),top,0);
            text(statusText.substr(pos+1),area,0);
            return;
        }
    }
    text(statusText,area,0);
}
void drawTool(HDC dc,RECT area,int id,bool pressed){
    if(id==Status){drawPreview(dc,area);return;}
    if(id==Search || id==Target){
        split::draw(dc,area,id==Target,!IsWindowEnabled(GetDlgItem(window,id)),pressed,false);
        return;
    }
    auto bg=chips::background();
    if(id==Splitter){
        auto fill=CreateSolidBrush(bg);
        FillRect(dc,&area,fill);
        DeleteObject(fill);
#ifdef _WIN32
        RECT edge=area;
        edge.bottom=edge.top+dy(1);
        auto paper=CreateSolidBrush(editBackground());
        FillRect(dc,&edge,paper);
        DeleteObject(paper);
#endif
        area.top=area.bottom-1;
        auto rule=CreateSolidBrush(pressed?chips::accent():chips::mix(bg,chips::foreground(),14));
        FillRect(dc,&area,rule);
        DeleteObject(rule);
        return;
    }
    auto glyph=id==Settings?icons::settings:busy?icons::stop:icons::refresh;
    auto ink=pressed?chips::accent():chips::mix(chips::foreground(),bg,25);
    icons::draw(dc,area,glyph,ink,bg);
}

#ifndef _WIN32
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeEditField(Description,10,8,272,24,ES_MULTILINE|ES_WANTRETURN);
}
#else
HWND hovered{};
LRESULT CALLBACK buttonProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_MOUSEMOVE && hovered!=h){
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,h,0};
        TrackMouseEvent(&event);
        hovered=h;
        InvalidateRect(h,nullptr,FALSE);
    }else if((msg==WM_MOUSELEAVE || msg==WM_DESTROY) && hovered==h){
        hovered=nullptr;
        InvalidateRect(h,nullptr,FALSE);
    }
    return DefSubclassProc(h,msg,w,l);
}
void buttonTips(HWND h){
    auto tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
                             CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,h,nullptr,
                             reinterpret_cast<HINSTANCE>(&__ImageBase),nullptr);
    if(!tips)return;
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd=h;
    tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
    tool.lpszText=LPSTR_TEXTCALLBACKW;
    SendMessageW(tips,TTM_SETMAXTIPWIDTH,0,dx(260));
    for(auto id:{Analyze,Settings,Search,Target,Splitter,Status}){
        if(!GetDlgItem(h,id))continue;
        tool.uId=UINT_PTR(GetDlgItem(h,id));
        SendMessageW(tips,TTM_ADDTOOLW,0,LPARAM(&tool));
    }
}
void drawButton(const DRAWITEMSTRUCT& b){
    auto dc=b.hDC;
    auto r=b.rcItem;
    bool pressed=(b.itemState&ODS_SELECTED)!=0;
    SetDCBrushColor(dc,chips::background());
    FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
    if(b.CtlID==Search || b.CtlID==Target || b.CtlID==Status){
        auto save=SaveDC(dc);
        SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
        if(b.CtlID==Status)drawPreview(dc,r);
        else split::draw(dc,r,b.CtlID==Target,(b.itemState&ODS_DISABLED)!=0,pressed,hovered==b.hwndItem);
        RestoreDC(dc,save);
    }else drawTool(dc,r,b.CtlID,pressed);
    if((b.itemState&ODS_FOCUS) && !(b.itemState&ODS_NOFOCUSRECT) && !split::open){
        InflateRect(&r,-3,-3);DrawFocusRect(dc,&r);
    }
}
#endif
void label(int id,const std::string& value){
    if(id==Status){
        statusText=value;
        InvalidateRect(GetDlgItem(window,id),nullptr,FALSE);
#ifndef _WIN32
        return;
#endif
    }
#ifdef _WIN32
    SetDlgItemTextW(window,id,audition::decode(value.c_str()).c_str());
#else
    SetDlgItemText(window,id,value.c_str());
#endif
}
std::string draft(){
#ifdef _WIN32
    wchar_t buf[4098]{};
    GetWindowTextW(edit,buf,4098);
    auto text=silence::utf8(buf);
#else
    char buf[4098]{};
    GetWindowText(edit,buf,sizeof(buf));
    std::string text=buf;
#endif
    auto start=text.find_first_not_of(" \r\n\t");
    return start==text.npos?std::string{}:text.substr(start,text.find_last_not_of(" \r\n\t")-start+1);
}
void setTarget(bool similar){
    similarTarget=split::enabled && similar;
    if(split::enabled)label(Target,similarTarget?"Similarity":"Media Explorer");
}
std::string current(bool similar){
#ifdef REQUIEM_ENABLE_SIMILARITY
    if(similar)return similarity::descriptionText();
#endif
    return search_tags::keywords();
}
RECT workArea(const RECT& bounds){
    RECT work{};
#ifdef _WIN32
    MONITORINFO mi{sizeof(mi)};
    if(GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&mi))work=mi.rcWork;
#else
    SWELL_GetViewPort(&work,&bounds,true);
#endif
    return work;
}
#ifdef _WIN32
void insetDescription(){
    RECT content{};
    GetClientRect(edit,&content);
    InflateRect(&content,-dx(2),-dy(2));
    // Keep partially visible lines out of the padding while dragging.
    if(auto dc=GetDC(edit)){
        auto old=SelectObject(dc,HFONT(SendMessageW(edit,WM_GETFONT,0,0)));
        TEXTMETRICW metrics{};
        if(GetTextMetricsW(dc,&metrics) && metrics.tmHeight>0 && content.bottom-content.top>=metrics.tmHeight)
            content.bottom-=(content.bottom-content.top)%metrics.tmHeight;
        if(old)SelectObject(dc,old);
        ReleaseDC(edit,dc);
    }
    SendMessageW(edit,EM_SETRECT,0,LPARAM(&content));
}
#endif
// Fit new results to the screen. During a native resize the window manager
// owns the frame, including the position of the opposite edge.
void arrange(Layout mode){
    if(fitting || !picker || !edit)return;
    RECT client{};
    GetClientRect(window,&client);
    int panelWidth=client.right,height=client.bottom;
    if(panelWidth<=0 || height<=0)return;
    fitting=true;
    const bool resizing=mode==Layout::frame;
    if(mode==Layout::minimum){
        panelWidth=minWidth();
        inputHeight=preferredInput=minInput();
        // Collapse the current results but restore automatic sizing for the next query.
        resultSpace=0;
        remembered={panelWidth,inputHeight,0};
        sizeChanged=true;
    }
    int width=std::max(1,panelWidth-2*dx(10));
    int natural=chips::layout(width);
    int gap=resultsPadding();
    int fixed=footerHeight()+2*gap;
    int flags=SWP_NOZORDER|SWP_NOACTIVATE;
    if(!resizing || height<minHeight()){
        RECT bounds{};
        GetWindowRect(window,&bounds);
        auto work=workArea(bounds);
        int room=work.bottom-work.top-frameHeight;
        int needed=mode==Layout::fit?inputHeight+fixed+(natural?(resultSpace?resultSpace:natural):0):minHeight();
        height=std::max(minHeight(),room>0?std::min(needed,room):needed);
        int outer=height+frameHeight;
        int outerWidth=panelWidth+frameWidth;
        if(outer!=bounds.bottom-bounds.top || outerWidth!=bounds.right-bounds.left){
            int top=bounds.top;
#ifdef __APPLE__
            top=bounds.bottom-outer;
#endif
            if(work.bottom>work.top)
                top=std::clamp(top,int(work.top),std::max(int(work.top),int(work.bottom)-outer));
            SetWindowPos(window,nullptr,bounds.left,top,outerWidth,outer,flags);
            GetClientRect(window,&client);
            height=client.bottom;
        }
    }
    int footer=height-footerHeight();
    int available=height-fixed;
    if(natural){
        // Reveal more rows first, then give spare vertical space to the description.
        if(resizing && height!=lastHeight)
            inputHeight=std::max(preferredInput,available-chips::choices.lines*rowHeight());
        inputHeight=std::max(minInput(),std::min(inputHeight,available-rowHeight()));
        if(resizing && height!=lastHeight)resultSpace=available-inputHeight;
    }else{
        inputHeight=footer;
        if(resizing && height!=lastHeight)preferredInput=inputHeight;
    }
    if(resizing && (panelWidth!=remembered.width || height!=lastHeight)){
        remembered.width=panelWidth;
        if(height!=lastHeight){
            remembered.input=inputHeight;
            remembered.results=resultSpace;
        }
        sizeChanged=true;
    }
    lastHeight=height;
    int visible=natural?available-inputHeight:0;
    auto move=[&](int id,int x,int y,int w,int h){
        SetWindowPos(GetDlgItem(window,id),nullptr,x,y,w,h,flags);
    };
    int toolWidth=dx(17);
    int x=dx(10),y=dy(8),w=panelWidth-dx(51);
    int h=dy(23)+inputHeight-dy(34);
#ifdef _WIN32
    x-=dx(2);y-=dy(2);w+=2*dx(2);
#endif
    move(Description,x,y,w,h);
    int edge=y+h;
#ifdef _WIN32
    insetDescription();
    // Include the last pixel of the edit's padding in the drag target.
    edge-=dy(1);
#endif
    move(Splitter,x,edge,w,inputHeight-edge+1);
    move(Analyze,panelWidth-2*toolWidth,dy(4),toolWidth,dy(17));
    move(Settings,panelWidth-toolWidth,dy(4),toolWidth,dy(17));
    if(visible>0){
        // Give the native scrollbar the full space between the two dividers,
        // including the padding around a single row in the compact layout.
        int top=inputHeight+1;
        SetWindowPos(picker,nullptr,dx(10),top,panelWidth-dx(10),footer-top,flags);
        chips::setViewport(visible,gap-1);
    }
    ShowWindow(picker,visible>0?SW_SHOWNA:SW_HIDE);
    int right=panelWidth-dx(10),arrowWidth=split::enabled?dx(19):0;
    int buttonWidth=dx(41)+arrowWidth;
    auto centered=[&](int h){return footer+(footerHeight()-h+1)/2;};
    move(Search,right-buttonWidth,centered(dy(16)),dx(41),dy(16));
    if(split::enabled)move(Target,right-arrowWidth,centered(dy(16)),arrowWidth,dy(16));
    move(Status,dx(10),centered(dy(20)),width-buttonWidth-dx(8),dy(20));
    fitting=false;
#ifdef _WIN32
    RedrawWindow(window,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
#else
    InvalidateRect(window,nullptr,TRUE);
#endif
}

// Resize in place while there is room for at least one complete results row.
// In the compact empty panel the bottom of the window follows the input.
void resizeInput(int height,int originalHeight){
    height=std::max(minInput(),height);
    preferredInput=height;
    if(height==inputHeight)return;
    inputHeight=height;
    if(!chips::choices.items.empty())
        resultSpace=std::max(rowHeight(),originalHeight-footerHeight()-2*resultsPadding()-height);
    arrange();
    remembered.input=inputHeight;
    remembered.results=resultSpace;
    sizeChanged=true;
}

#ifdef _WIN32
LRESULT CALLBACK toolProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){
        RECT r{};GetClientRect(h,&r);
        drawTool(HDC(w),r,Splitter,GetCapture()==h);
        return 0;
    }
#else
LRESULT toolProc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    int id=int(GetWindowLong(h,GWL_ID));
    static int startY{},startInput{},startHeight{};
    auto mouseY=[&](){
        POINT p{short(LOWORD(l)),short(HIWORD(l))};
        ClientToScreen(h,&p);
        return int(p.y);
    };
    switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            auto dc=BeginPaint(h,&ps);
            RECT r{};GetClientRect(h,&r);
            if(dc){
                if(id!=Splitter){
                    auto brush=CreateSolidBrush(chips::background());
                    FillRect(dc,&r,brush);DeleteObject(brush);
                }
                drawTool(dc,r,id,GetCapture()==h);
            }
            EndPaint(h,&ps);return 0;
        }
        case WM_SETCURSOR:
            if(id==Status)break;
            SetCursor(LoadCursor(nullptr,id==Splitter?IDC_SIZENS:IDC_HAND));
            return TRUE;
        case WM_LBUTTONDBLCLK:
            if(id==Splitter)arrange(Layout::minimum);
            return 0;
        case WM_LBUTTONDOWN:
            if(id==Status)return 0;
            if(id==Splitter){
                startY=mouseY();
                startInput=inputHeight;
                startHeight=lastHeight;
            }
            SetCapture(h);
            InvalidateRect(h,nullptr,FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if(id==Splitter && GetCapture()==h){
#ifdef _WIN32
                if(!(w&MK_LBUTTON))return 0;
#endif
#ifdef __APPLE__
                int delta=startY-mouseY();
#else
                int delta=mouseY()-startY;
#endif
                resizeInput(startInput+delta,startHeight);
            }
            return 0;
        case WM_LBUTTONUP:
            if(GetCapture()==h){
                ReleaseCapture();
                RECT r{};GetClientRect(h,&r);
                int x=short(LOWORD(l)),y=short(HIWORD(l));
                if(id!=Splitter && x>=0 && x<r.right && y>=0 && y<r.bottom)
                    SendMessage(window,WM_COMMAND,id,LPARAM(h));
            }
            return 0;
        case WM_CAPTURECHANGED:InvalidateRect(h,nullptr,FALSE);return 0;
        case WM_DESTROY:if(GetCapture()==h)ReleaseCapture();break;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
std::string expression(){
    auto terms=chips::choices.selected();
    if(terms.empty())return {};
    auto text=::sound_search::combine(terms,similarTarget?Match::description:operation==All?Match::all:Match::any);
    if(operation==Append){
        auto before=current(similarTarget);
        if(!before.empty()){
            if(!similarTarget && terms.size()>1)text="( "+text+" )";
            text=before+(similarTarget?", ":" ")+text;
        }
    }
    return text;
}
void preview(){
    auto text=expression();
    EnableWindow(GetDlgItem(window,Search),!text.empty());
    if(text.empty())text=chips::choices.items.empty()?"Enter to analyze":"Select keywords";
    label(Status,text);
}
void analyzing(bool on){
    busy=on;
#ifdef _WIN32
    label(Analyze,on?"Cancel":"Analyze");
#endif
    InvalidateRect(GetDlgItem(window,Analyze),nullptr,FALSE);
}
void reset(){
    session.cancel();
    KillTimer(window,1);
    analyzing(false);
    requested.clear();
    operation=Any;
    chips::populate({});
    arrange();
    preview();
}
void chooseTarget(){
    HWND panel=window;
    int selected=split::choose(panel,GetDlgItem(panel,Target),similarTarget);
    if(!window || window!=panel || (selected!=split::explorer && selected!=split::similarity))return;
    bool next=selected==split::similarity;
    if(next==similarTarget)return;
    setTarget(next);
    operation=Any;
    if(draft().empty()){
        label(Description,current(similarTarget));
        reset();
    }else if(!busy)preview();
}
void generate(){
    if(busy)return;
    auto text=draft();
    if(text.empty()){label(Status,"Describe a sound first.");SetFocus(edit);return;}
    if(text.size()>4096){label(Status,"Description exceeds 4096 UTF-8 bytes.");return;}
    auto req=translate::configuredRequest();
    if(req.key.empty()){label(Status,"Set an API key in AI settings.");return;}
    reset();
    requested=text;
    req.text=std::move(text);
    counts=translate::configuredCounts();
    auto prompt=::sound_search::prompt(req.target,counts);
    polishing=translate::polishDescriptions();
    if(polishing)translation::polish::includeIn(prompt);
    session.start(std::move(req),std::move(prompt));
    analyzing(true);
    label(Status,"Analyzing...");
    SetTimer(window,1,50,nullptr);
}
void tick(){
    if(!busy)return;
    // Programmatic writes to multiline edits can bypass EN_CHANGE.
    if(draft()!=requested){reset();return;}
    auto result=session.poll();
    if(!result)return;
    KillTimer(window,1);
    analyzing(false);
    if(!result->error.empty()){label(Status,result->error);return;}
    std::string polished;
    auto rows=::sound_search::parse(result->text,counts,polishing?&polished:nullptr);
    if(rows.empty()){label(Status,"No keywords returned. Try again.");return;}
    if(!polished.empty() && polished!=requested){
        // The edit notification must not discard the suggestions for this rewrite.
        requested=std::move(polished);
        label(Description,requested);
    }
    chips::populate(std::move(rows));
    arrange();
    preview();
}
void apply(){
    if(busy || chips::choices.items.empty())return;
    if(draft()!=requested){reset();return;}
    auto text=expression();
    if(text.empty()){label(Status,"Select keywords first.");return;}
    const char* error=nullptr;
#ifdef REQUIEM_ENABLE_SIMILARITY
    if(similarTarget)error=similarity::searchDescription(text);
    else
#endif
    if(!search_tags::searchKeywords(owner,text))error="Search unavailable or too long.";
    if(window)label(Status,error?error:text);
}
void copy(){
    auto terms=chips::choices.selected();
    if(!terms.empty())copyText(window,::sound_search::combine(terms,Match::description));
}
void contextMenu(){
    if(chips::choices.items.empty())return;
    auto menu=CreatePopupMenu();
    if(!menu)return;
    auto add=[&](int id,const char* title){
        int flags=MF_STRING|(operation==id?MF_CHECKED:0);
#ifdef _WIN32
        AppendMenuW(menu,flags,id,audition::decode(title).c_str());
#else
        InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|flags,id,title);
#endif
    };
    add(Copy,"Copy selected keywords");
    add(Append,"Append to current search");
    add(Any,similarTarget?"One description":"Match any (OR)");
    if(!similarTarget)add(All,"Match all (AND)");
    POINT p{};GetCursorPos(&p);
    auto id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,window,nullptr);
    DestroyMenu(menu);
    if(!window || !id)return;
    if(id==Copy)copy();
    else{operation=id;preview();}
}
void place(HWND anchor){
    RECT a{};
    GetWindowRect(anchor?anchor:owner,&a);
    auto work=workArea(a);
    remembered=::sound_search::PanelSize::restore(readPanelSize(),baseWidth,baseHeight,
        minWidth(),minInput(),work.right-work.left-frameWidth,
        work.bottom-work.top-frameHeight-footerHeight());
    inputHeight=preferredInput=remembered.input;
    resultSpace=remembered.results;
    int width=remembered.width+frameWidth,height=inputHeight+footerHeight()+frameHeight;
    int x=a.left,y=a.bottom+4;
#ifdef __APPLE__
    y=std::min(a.top,a.bottom)-height-4;
#endif
    x=std::clamp(x,int(work.left),std::max(int(work.left),int(work.right)-width));
    y=std::clamp(y,int(work.top),std::max(int(work.top),int(work.bottom)-height));
    SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
}
void updateColors(HWND h,bool force){
    if(!chips::refreshColors(owner,colorVersion) && !force)return;
#ifdef _WIN32
    BOOL dark=chips::dark();
    DwmSetWindowAttribute(h,20,&dark,sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    // Apply both the scrollbar theme and the edit inset after REAPER styles the dialog.
    SetTimer(h,3,1,nullptr);
    RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
#else
    InvalidateRect(h,nullptr,TRUE);
    for(int id:{Results,Search,Target,Status,Analyze,Settings,Splitter}){
        if(auto child=GetDlgItem(h,id))InvalidateRect(child,nullptr,TRUE);
    }
#endif
}
INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM w,LPARAM l){
    switch(msg){
        case WM_INITDIALOG:{
            window=h;
            edit=GetDlgItem(h,Description);
            RECT client{},bounds{};
            GetClientRect(h,&client);GetWindowRect(h,&bounds);
            baseWidth=client.right>0?client.right:680;
            baseHeight=client.bottom>0?client.bottom:324;
            inputHeight=preferredInput=minInput();
            sizeChanged=false;
            resultSpace=lastHeight=0;
            frameWidth=std::max(0,int(bounds.right-bounds.left)-baseWidth);
            frameHeight=std::max(0,int(bounds.bottom-bounds.top)-baseHeight);
            picker=chips::attach(h,Results,rowHeight(),preview,contextMenu);
#ifdef _WIN32
            SetWindowSubclass(GetDlgItem(h,Splitter),toolProc,1,0);
            for(int id:{Search,Target})
                if(auto button=GetDlgItem(h,id))SetWindowSubclass(button,buttonProc,1,0);
            buttonTips(h);
#else
            for(int id:{Analyze,Settings,Splitter,Search,Target,Status}){
                if(id==Target && !split::enabled)continue;
                auto child=SWELL_CreateDialog(nullptr,nullptr,h,(DLGPROC)toolProc,0);
                if(child){SetWindowLong(child,GWL_ID,id);ShowWindow(child,SW_SHOWNA);}
            }
#endif
            updateColors(h,true);
            SetTimer(h,2,600,nullptr);
            return TRUE;
        }
        case WM_GETMINMAXINFO:
            if(h==window && baseWidth && l){
                auto sizes=reinterpret_cast<MINMAXINFO*>(l);
                sizes->ptMinTrackSize.x=minWidth()+frameWidth;
                sizes->ptMinTrackSize.y=minHeight()+frameHeight;
                return TRUE;
            }
            return FALSE;
        case WM_SIZE:
            if(h==window && lastHeight && w!=SIZE_MINIMIZED)arrange(Layout::frame);
            return TRUE;
#ifdef _WIN32
        case WM_NOTIFY:{
            auto info=reinterpret_cast<NMTTDISPINFOW*>(l);
            if(!info || info->hdr.code!=TTN_GETDISPINFOW)return FALSE;
            switch(GetDlgCtrlID(HWND(info->hdr.idFrom))){
                case Analyze:wcscpy_s(info->szText,busy?L"Cancel analysis":L"Analyze (Enter)");break;
                case Splitter:wcscpy_s(info->szText,L"Drag to change input height. Double-click for minimum window size.");break;
                case Settings:wcscpy_s(info->szText,L"AI settings");break;
                case Search:wcscpy_s(info->szText,similarTarget?L"Search Similarity (Ctrl+Enter)":L"Search Media Explorer (Ctrl+Enter)");break;
                case Target:wcscpy_s(info->szText,similarTarget?L"Search in Similarity":L"Search in Media Explorer");break;
                case Status:{
                    static wchar_t fullText[4096];
                    GetDlgItemTextW(h,Status,fullText,4096);
                    info->lpszText=fullText;
                    break;
                }
                default:return FALSE;
            }
            return TRUE;
        }
        case WM_CTLCOLORDLG:case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{
            int bg=msg==WM_CTLCOLOREDIT?editBackground():chips::background();
            SetTextColor(HDC(w),chips::foreground());
            SetBkColor(HDC(w),bg);
            SetDCBrushColor(HDC(w),bg);
            return INT_PTR(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            if((w==Settings || w==Analyze || w==Search || w==Target || w==Status) && l){
                drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
                return TRUE;
            }
            return FALSE;
        case WM_ERASEBKGND:{
            auto dc=HDC(w);
            RECT r{};GetClientRect(h,&r);
            SetDCBrushColor(dc,chips::background());
            FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
            auto line=CreateSolidBrush(chips::mix(chips::background(),chips::foreground(),14));
            int bottom=r.bottom-footerHeight();
            RECT rule{0,inputHeight,r.right,inputHeight+1};
            FillRect(dc,&rule,line);
            if(bottom>rule.bottom){
                rule.top=bottom;rule.bottom=bottom+1;
                FillRect(dc,&rule,line);
            }
            DeleteObject(line);
            return TRUE;
        }
#endif
        case WM_TIMER:
            if(w==1)tick();
            else if(w==2)updateColors(h,false);
#ifdef _WIN32
            else if(w==3){
                KillTimer(h,3);
                if(picker)SetWindowTheme(picker,chips::dark()?L"DarkMode_Explorer":L"Explorer",nullptr);
                insetDescription();
            }
#endif
            return TRUE;
        case WM_COMMAND:
            switch(LOWORD(w)){
                case Description:
                    if(HIWORD(w)==EN_CHANGE && (busy || !requested.empty()) && draft()!=requested)reset();
                    break;
                case Analyze:if(busy)reset();else generate();break;
                case Search:apply();break;
                case IDOK:
                    if(control())apply();
                    else if(GetFocus()==edit)generate();
                    break;
                case Settings:
                    if(busy)reset();
                    translate::command(h,translate::settingsId);
                    break;
                case Target:if(HIWORD(w)==BN_CLICKED)chooseTarget();break;
                case IDCANCEL:closePanel();break;
                default:return FALSE;
            }
            return TRUE;
        case WM_CLOSE:closePanel();return TRUE;
        case WM_DESTROY:
            topmostButton(h,false);
            if(sizeChanged)savePanelSize(remembered.encode(baseWidth,baseHeight).c_str());
            chips::detach();
            KillTimer(h,1);
            KillTimer(h,2);
            session.cancel();
            requested.clear();
            statusText.clear();
            chips::choices={};
            busy=false;
            window=picker=edit=owner=nullptr;
            return TRUE;
    }
    return FALSE;
}
}
int panelKey(MSG* msg,HWND focus){
    if(!window || split::open || !focus || (focus!=window && !IsChild(window,focus)))return 0;
    auto key=msg->wParam;
    if(key==VK_ESCAPE){closePanel();return 1;}
    bool target=focus==GetDlgItem(window,Target),search=focus==GetDlgItem(window,Search);
    if(split::enabled && (target || search) && key==VK_DOWN){chooseTarget();return 1;}
    if(key==VK_RETURN && !down(VK_SHIFT) && !down(VK_MENU)){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        if(control() || search){apply();return 1;}
        if(target){chooseTarget();return 1;}
        if(focus==edit){generate();return 1;}
        if(focus==picker){chips::key(VK_SPACE);return 1;}
    }
    if(focus==picker){
        if(control() && key=='C'){copy();return 1;}
        if(chips::key(int(key)))return 1;
    }
    if(focus==edit && key==VK_DOWN && !down(VK_SHIFT) && !chips::choices.items.empty()){
        SetFocus(picker);
        chips::key(VK_HOME);
        return 1;
    }
    if(focus!=edit || key==VK_TAB)return 0;
#ifdef __APPLE__
    return -10;
#else
    return -1;
#endif
}
void showPanel(HWND explorer,bool similar,bool run){
    bool creating=!window;
    if(creating){
        owner=explorer;
#ifdef _WIN32
        CreateDialogW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(305),owner,dialog);
#else
        constexpr int resizable=2,flipped=4;
        static SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(305),"AI sound search",resizable|flipped,
                                                   controls,680,324,nullptr};
        SWELL_CreateDialog(&resource,resource.resid,owner,dialog,0);
#endif
        if(!window)return;
        if(!picker){closePanel();return;}
        HWND anchor=GetDlgItem(owner,1015);
#ifdef REQUIEM_ENABLE_SIMILARITY
        if(similar && similarity::descriptionBox())anchor=similarity::descriptionBox();
#endif
        place(anchor);
        topmostButton(window,true);
    }
    if(creating || run){
        if(run)translate::cancel(similar?translate::Field::similarity:translate::Field::main);
        setTarget(similar);
        label(Description,current(similar));
        reset();
    }
    ShowWindow(window,SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(edit);
    SendMessage(edit,EM_SETSEL,0,-1);
    if(run && !draft().empty())generate();
}
void closePanel(){if(window)DestroyWindow(window);}
void stopPanel(){session.shutdown();}
}
