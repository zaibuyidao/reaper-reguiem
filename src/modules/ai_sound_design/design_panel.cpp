#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "design_panel.hpp"
#include "design.hpp"
#include "ai_ui.hpp"
#include "settings.hpp"
#include "polish.hpp"
#include "search_tags.hpp"
#include "similarity.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include <algorithm>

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

namespace media::sound_design {
namespace {
namespace ui=media::sound_search;
namespace colors=ui::chips;
using ::sound_design::sections;
enum Control { Input=1500,Generate,Status=1503,NewPlan,CopyPlan,Output,Destination,Target,
               Tab=1510,Term=1520 };
constexpr int termCount=::sound_design::maxSteps*::sound_design::maxTerms;
constexpr int tabs=int(sections.size());
bool panelButton(int id){
    return id==Generate || id==NewPlan || id==CopyPlan ||
           (id>=Tab && id<Tab+tabs) || (id>=Term && id<Term+termCount);
}
HWND window{},owner{};
unsigned colorVersion{};
int widthUnit{},heightUnit{},frameWidth{},frameHeight{},tab{};
bool busy{},polishing{};
translation::Session session{translation::postLong};
translation::Provider provider{};
::sound_design::Conversation conversation;
std::string pending;
std::vector<std::string> terms;
int dx(int units){return widthUnit*units/340;}
int dy(int units){return heightUnit*units/232;}
int minimumHeight(){return dy(conversation.plan?202:60);}
HWND item(int id){return GetDlgItem(window,id);}
void label(int id,const std::string& text){
#ifdef _WIN32
    SetDlgItemTextW(window,id,audition::decode(text.c_str()).c_str());
#else
    SetDlgItemText(window,id,text.c_str());
#endif
}
std::string draft(){
#ifdef _WIN32
    wchar_t buf[4098]{};
    GetDlgItemTextW(window,Input,buf,4098);
    auto text=silence::utf8(buf);
#else
    char buf[4098]{};
    GetDlgItemText(window,Input,buf,sizeof(buf));
    std::string text=buf;
#endif
    auto first=text.find_first_not_of(" \t\r\n");
    return first==text.npos?std::string{}:text.substr(first,text.find_last_not_of(" \t\r\n")-first+1);
}
void status(){
    if(busy)label(Status,"Designing...");
    else if(conversation.plan){
        auto& title=conversation.plan->title;
        label(Status,title.empty()?"Enter to refine the plan":title+"    ·    Enter to refine");
    }else label(Status,"Describe a sound and press Enter. Shift+Enter adds a line.");
}

#ifndef _WIN32
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeEditField(Input,9,7,268,27,ES_MULTILINE|ES_WANTRETURN);
    SWELL_MakeButton(0,"Design",Generate,283,12,48,17,0);
    SWELL_MakeLabel(-1,"",Status,9,209,193,13,0);
    for(int i=0;i<tabs;++i)SWELL_MakeButton(0,sections[i],Tab+i,9+42*i,42,41,18,0);
    SWELL_MakeButton(0,"New",NewPlan,250,42,31,18,0);
    SWELL_MakeButton(0,"Copy plan",CopyPlan,282,42,49,18,0);
    SWELL_MakeEditField(Output,9,68,322,95,ES_MULTILINE|ES_READONLY|WS_VSCROLL);
    for(int i=0;i<termCount;++i)SWELL_MakeButton(0,"",Term+i,9,169,42,16,0);
    SWELL_MakeLabel(-1,"Search in",Destination,209,209,40,13,0);
    SWELL_MakeCombo(Target,251,207,80,13,CBS_DROPDOWNLIST);
}
#else
HWND hovered{};
LRESULT CALLBACK buttonProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_MOUSEMOVE && h!=hovered){
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};
        TrackMouseEvent(&track);
        hovered=h;
        InvalidateRect(h,nullptr,FALSE);
    }else if((msg==WM_MOUSELEAVE || msg==WM_DESTROY) && h==hovered){
        hovered=nullptr;
        InvalidateRect(h,nullptr,FALSE);
    }else if(msg==WM_SETCURSOR){
        SetCursor(LoadCursor(nullptr,IDC_HAND));
        return TRUE;
    }
    return DefSubclassProc(h,msg,w,l);
}
int inputColor(){
    int bg=colors::background();
    return colors::dark()?colors::mix(bg,colors::foreground(),5):colors::mix(bg,RGB(255,255,255),60);
}
void fill(HDC dc,RECT r,int color){
    SetDCBrushColor(dc,color);
    FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
}
void drawButton(const DRAWITEMSTRUCT& b){
    int id=int(b.CtlID);
    auto dc=b.hDC;
    auto r=b.rcItem;
    bool pressed=b.itemState&ODS_SELECTED,hot=hovered==b.hwndItem;
    bool focus=(b.itemState&ODS_FOCUS) && !(b.itemState&ODS_NOFOCUSRECT);
    int bg=colors::background(),ink=colors::foreground();
    auto saved=SaveDC(dc);
    SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
    SetBkMode(dc,TRANSPARENT);
    fill(dc,r,bg);
    if(id==Generate || id>=Term){
        colors::pill(dc,r,id==Generate,pressed || hot,focus);
        focus=false;
        InflateRect(&r,-dx(4),0);
    }else{
        bool current=id==Tab+tab;
        if(current || pressed)ink=colors::accent();
        else if(!hot)ink=colors::mix(ink,bg,24);
        if(current)fill(dc,{r.left+dx(3),r.bottom-dy(1)-1,r.right-dx(3),r.bottom},ink);
        SetTextColor(dc,ink);
    }
    wchar_t caption[128]{};
    GetWindowTextW(b.hwndItem,caption,128);
    DrawTextW(dc,caption,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    if(focus){InflateRect(&r,-2,-2);DrawFocusRect(dc,&r);}
    RestoreDC(dc,saved);
}
void insetInput(){
    RECT r{};
    GetClientRect(item(Input),&r);
    InflateRect(&r,-dx(4),-dy(3));
    SendMessage(item(Input),EM_SETRECT,0,LPARAM(&r));
}
void fitOutput(){
    auto box=item(Output);
    auto dc=GetDC(box);
    if(!dc)return;
    auto old=SelectObject(dc,HFONT(SendMessage(box,WM_GETFONT,0,0)));
    TEXTMETRICW tm{};
    GetTextMetricsW(dc,&tm);
    if(old)SelectObject(dc,old);
    ReleaseDC(box,dc);
    if(tm.tmHeight<1)return;
    RECT area{};
    GetClientRect(box,&area);
    int rows=std::max(1,int(area.bottom-2)/int(tm.tmHeight));
    bool overflow=SendMessage(box,EM_GETLINECOUNT,0,0)>rows;
    if(overflow!=bool(GetWindowLong(box,GWL_STYLE)&WS_VSCROLL))
        ShowScrollBar(box,SB_VERT,overflow);
    GetClientRect(box,&area);
    area.bottom=rows*tm.tmHeight;
    SendMessage(box,EM_SETRECT,0,LPARAM(&area));
}
#endif

void updateColors(bool force){
    if(!colors::refreshColors(owner,colorVersion) && !force)return;
#ifdef _WIN32
    BOOL dark=colors::dark();
    DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    SetTimer(window,3,1,nullptr);
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
#else
    InvalidateRect(window,nullptr,TRUE);
#endif
}
void move(int id,int x,int y,int w,int h){
    SetWindowPos(item(id),nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
}
void show(int id,bool visible){ShowWindow(item(id),visible?SW_SHOWNA:SW_HIDE);}
int termWidth(HDC dc,const std::string& value){
    RECT r{};
#ifdef _WIN32
    DrawTextW(dc,audition::decode(value.c_str()).c_str(),-1,&r,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
#else
    DrawText(dc,value.c_str(),-1,&r,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
#endif
    return std::max(dx(32),int(r.right)+dx(14));
}
// Limit each chip to half a row. Even the narrowest panel fits all eight choices.
int placeTerms(int width,int bottom){
    if(terms.empty())return bottom;
    auto dc=GetDC(window);
#ifdef _WIN32
    auto old=dc?SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0))):nullptr;
#endif
    int gap=dx(4),height=dy(15),left=dx(9),right=width-left,x=left,y=0;
    RECT boxes[termCount]{};
    for(size_t i=0;i<terms.size();++i){
        int w=std::min((right-left-gap)/2,dc?termWidth(dc,terms[i]):dx(72));
        if(x+w>right){x=left;y+=height+dy(3);}
        boxes[i]={x,y,x+w,y+height};
        x+=w+gap;
    }
#ifdef _WIN32
    if(old)SelectObject(dc,old);
#endif
    if(dc)ReleaseDC(window,dc);
    int top=bottom-y-height;
    for(int i=0;i<int(terms.size());++i){
        auto r=boxes[i];
        move(Term+i,r.left,top+r.top,r.right-r.left,height);
    }
    return top-dy(6);
}
void layout(){
    RECT r{};GetClientRect(window,&r);
    int width=r.right,height=r.bottom;
    if(!widthUnit || width<1 || height<1)return;
    bool ready=conversation.plan.has_value();
    int margin=dx(9),right=width-margin,footer=height-dy(25);
    int header=ready?dy(41):footer;
    int buttonWidth=dx(48),buttonX=right-buttonWidth,center=(header-dy(17))/2;
    move(Input,margin,dy(7),buttonX-margin-dx(6),std::max(dy(15),header-2*dy(7)));
    move(Generate,buttonX,center,buttonWidth,dy(17));
#ifdef _WIN32
    insetInput();
#endif
    bool destination=false;
#ifdef REQUIEM_ENABLE_SIMILARITY
    destination=ready;
#endif
    show(Destination,destination);show(Target,destination);
    int end=destination?right-dx(132):right;
    move(Status,margin,footer+dy(8),end-margin,dy(14));
    if(destination){
        move(Destination,right-dx(122),footer+dy(8),dx(38),dy(14));
#ifdef _WIN32
        move(Target,right-dx(82),footer+dy(6),dx(82),dy(70));
#else
        move(Target,right-dx(82),footer+dy(5),dx(82),dy(15));
#endif
    }
    for(int i=0;i<tabs;++i)show(Tab+i,ready);
    for(int id:{Output,NewPlan,CopyPlan})show(id,ready);
    for(int i=0;i<termCount;++i)show(Term+i,i<int(terms.size()));
    if(ready){
        int x=margin;
        for(int i=0;i<tabs;++i){
            int w=dx(i==1 || i==3?44:36);
            move(Tab+i,x,header,w,dy(20));x+=w+dx(2);
        }
        move(NewPlan,right-dx(83),header,dx(31),dy(20));
        move(CopyPlan,right-dx(50),header,dx(50),dy(20));
        int bottom=placeTerms(width,footer-dy(6)),top=header+dy(27);
        move(Output,margin,top,width-2*margin,std::max(dy(20),bottom-top));
#ifdef _WIN32
        fitOutput();
#endif
    }
    InvalidateRect(window,nullptr,TRUE);
}
void resize(bool initial){
    RECT r{},work{};
    GetWindowRect(initial?owner:window,&r);
#ifdef _WIN32
    MONITORINFO mi{sizeof(mi)};
    if(GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&mi))work=mi.rcWork;
#else
    SWELL_GetViewPort(&work,&r,true);
#endif
    int w=initial?widthUnit+frameWidth:int(r.right-r.left);
    int h=(conversation.plan?heightUnit:dy(66))+frameHeight;
    int x=initial?r.left+dx(16):r.left,y=initial?r.top+dy(20):r.top;
    if(conversation.plan)h=std::max(h,int(r.bottom-r.top));
    if(work.right>work.left && work.bottom>work.top){
        w=std::min(w,int(work.right-work.left));
        h=std::min(h,int(work.bottom-work.top));
        x=std::clamp(x,int(work.left),int(work.right)-w);
        y=std::clamp(y,int(work.top),int(work.bottom)-h);
    }
    SetWindowPos(window,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
    layout();
}
void switchTab(int index){
    if(!conversation.plan || index<0 || index>=tabs)return;
    tab=index;
    terms=conversation.plan->keywords(tab);
    label(Output,conversation.plan->page(tab));
    SendMessage(item(Output),EM_SETSEL,0,0);
    for(int i=0;i<int(terms.size());++i)label(Term+i,terms[i]);
    for(int i=0;i<tabs;++i){
#ifdef _WIN32
        InvalidateRect(item(Tab+i),nullptr,FALSE);
#else
        EnableWindow(item(Tab+i),tab!=i);
#endif
    }
    layout();
    status();
}
void running(bool active){
    busy=active;
    label(Generate,busy?"Stop":conversation.plan?"Update":"Design");
    if(busy)SetTimer(window,1,60,nullptr);
    else KillTimer(window,1);
    status();
}
void cancel(){
    session.cancel();
    pending.clear();
    running(false);
}
void reset(){
    conversation={};
    terms.clear();
    tab=0;
    cancel();
    label(Output,"");
    label(Input,"");
    resize(false);
    SetFocus(item(Input));
}
void generate(){
    if(busy)return;
    auto text=draft();
    if(text.empty()){label(Status,"Describe a sound or enter a follow-up.");SetFocus(item(Input));return;}
    if(text.size()>4096){label(Status,"Description exceeds 4096 UTF-8 bytes.");return;}
    auto req=translate::configuredRequest();
    if(req.key.empty()){label(Status,"Set an API key in Requiem > AI > AI settings.");return;}
    if(!conversation.prepare(req)){
        label(Status,"Provider changed. Click New or restore the previous provider.");
        return;
    }
    provider=req.provider;
    req.text=std::move(text);
    pending=req.text;
    auto system=::sound_design::prompt(req.target);
    polishing=translate::polishDescriptions();
    if(polishing)translation::polish::includeIn(system);
    session.start(std::move(req),std::move(system));
    running(true);
}
void poll(){
    if(!busy)return;
    auto result=session.poll();
    if(!result)return;
    auto question=std::move(pending);
    bool first=!conversation.plan;
    running(false);
    if(!result->error.empty()){label(Status,result->error);return;}
    if(!conversation.accept(question,provider,result->text)){
        label(Status,"Incomplete design. Try again or choose a different model.");
        return;
    }
    // Keep a new draft if the user typed while the previous request was running.
    if(draft()==question){
        auto& polished=conversation.plan->polished;
        if(!polishing)label(Input,"");
        else if(!polished.empty()){
            label(Input,polished);
            // Let typing a follow-up replace the last description in one step.
            SendMessage(item(Input),EM_SETSEL,0,-1);
        }
    }
    if(first)resize(false);
    label(Generate,"Update");
    switchTab(tab);
}
void search(int index){
    if(index<0 || index>=int(terms.size()))return;
    auto term=terms[index];
    const char* error=nullptr;
#ifdef REQUIEM_ENABLE_SIMILARITY
    if(SendMessage(item(Target),CB_GETCURSEL,0,0)==1){
        translate::cancel(translate::Field::similarity);
        error=similarity::searchDescription(term);
    }else
#endif
    {
        translate::cancel(translate::Field::main);
        if(!search_tags::searchKeywords(owner,term))error="Search unavailable or too long.";
    }
    if(window)label(Status,error?error:"Search  ·  "+term);
}
void setup(HWND h){
    window=h;
    RECT r{},client{};
    GetWindowRect(h,&r);
    GetClientRect(h,&client);
    widthUnit=client.right>0?client.right:680;
    heightUnit=client.bottom>0?client.bottom:464;
    frameWidth=std::max(0,int(r.right-r.left)-widthUnit);
    frameHeight=std::max(0,int(r.bottom-r.top)-heightUnit);
#ifdef _WIN32
    for(int i=Generate;i<Term+termCount;++i)
        if(panelButton(i))SetWindowSubclass(item(i),buttonProc,1,0);
    SendMessage(item(Input),EM_SETLIMITTEXT,4097,0);
#endif
#ifdef REQUIEM_ENABLE_SIMILARITY
    for(auto value:{"Media Explorer","Similarity"}){
#ifdef _WIN32
        SendMessageW(item(Target),CB_ADDSTRING,0,LPARAM(audition::decode(value).c_str()));
#else
        SendMessage(item(Target),CB_ADDSTRING,0,LPARAM(value));
#endif
    }
#endif
    updateColors(true);
    SetTimer(h,2,600,nullptr);
    status();
}
INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM w,LPARAM l){
    switch(msg){
        case WM_INITDIALOG:setup(h);return TRUE;
        case WM_SIZE:if(h==window && w!=SIZE_MINIMIZED)layout();return TRUE;
        case WM_GETMINMAXINFO:
            if(h==window && widthUnit && l){
                auto m=reinterpret_cast<MINMAXINFO*>(l);
                m->ptMinTrackSize.x=dx(280)+frameWidth;
                m->ptMinTrackSize.y=minimumHeight()+frameHeight;
                return TRUE;
            }
            break;
#ifdef _WIN32
        case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:case WM_CTLCOLOREDIT:case WM_CTLCOLORBTN:case WM_CTLCOLORDLG:{
            auto dc=HDC(w);
            int bg=HWND(l)==item(Input)?inputColor():colors::background();
            int fg=colors::foreground();
            if(HWND(l)==item(Status) || HWND(l)==item(Destination))fg=colors::mix(fg,bg,22);
            SetTextColor(dc,fg);SetBkColor(dc,bg);SetDCBrushColor(dc,bg);
            return INT_PTR(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            if(l && panelButton(int(w))){
                drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
                return TRUE;
            }
            break;
        case WM_ERASEBKGND:{
            auto dc=HDC(w);
            RECT r{};GetClientRect(h,&r);
            auto bg=colors::background();
            fill(dc,r,bg);
            auto rule=colors::mix(bg,colors::foreground(),14);
            int footer=r.bottom-dy(25);
            fill(dc,{0,footer,r.right,footer+1},rule);
            if(conversation.plan){
                int base=dy(41)+dy(20);
                fill(dc,{dx(9),base,r.right-dx(9),base+1},rule);
            }
            return TRUE;
        }
#endif
        case WM_TIMER:
            if(w==1)poll();
            else if(w==2)updateColors(false);
#ifdef _WIN32
            else if(w==3){
                KillTimer(h,3);
                SetWindowTheme(item(Output),colors::dark()?L"DarkMode_Explorer":L"Explorer",nullptr);
                SetWindowTheme(item(Target),colors::dark()?L"DarkMode_CFD":L"Explorer",nullptr);
                insetInput();
                if(conversation.plan)fitOutput();
            }
#endif
            return TRUE;
        case WM_COMMAND:{
            int id=LOWORD(w);
            if(id==IDCANCEL){closePanel();return TRUE;}
            if(HIWORD(w)!=0)return FALSE;
            if(id==Generate || id==IDOK){
                if(busy)cancel();else generate();
                SetFocus(item(Input));
            }else if(id==NewPlan)reset();
            else if(id==CopyPlan && conversation.plan)
                label(Status,ui::copyText(h,conversation.plan->copy())?"Plan copied.":"Could not open the clipboard.");
            else if(id>=Tab && id<Tab+tabs)switchTab(id-Tab);
            else if(id>=Term && id<Term+termCount)search(id-Term);
            else return FALSE;
            return TRUE;
        }
        case WM_CLOSE:closePanel();return TRUE;
        case WM_DESTROY:
            ui::topmostButton(h,false);
            KillTimer(h,1);KillTimer(h,2);KillTimer(h,3);
            session.cancel();
            conversation={};terms.clear();pending.clear();
            window=owner=nullptr;
            busy=false;
            tab=0;
            return TRUE;
    }
    return FALSE;
}
}
int panelKey(MSG* msg,HWND focus){
    if(!window || !focus || (focus!=window && !IsChild(window,focus)))return 0;
    auto key=msg->wParam;
#ifdef _WIN32
    if(focus==item(Target) && SendMessage(focus,CB_GETDROPPEDSTATE,0,0))return -1;
#endif
    if(key==VK_ESCAPE){if(busy)cancel();else closePanel();return 1;}
    if(key==VK_TAB)return 0;
    if(key==VK_RETURN && !ui::down(VK_SHIFT) && !ui::down(VK_MENU)){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        if(focus==item(Input)){generate();return 1;}
        int id=int(GetWindowLong(focus,GWL_ID));
        if(panelButton(id)){
            SendMessage(window,WM_COMMAND,id,LPARAM(focus));
            return 1;
        }
    }
    if(focus!=item(Input) && focus!=item(Output))return 0;
#ifdef __APPLE__
    return -10;
#else
    return -1;
#endif
}
void showPanel(HWND explorer,bool similar){
    if(!window){
        owner=explorer;
#ifdef _WIN32
        CreateDialogW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(306),owner,dialog);
#else
        constexpr int resizable=2,flipped=4;
        static SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(306),"AI sound design",
            resizable|flipped,controls,680,464,nullptr};
        SWELL_CreateDialog(&resource,resource.resid,owner,dialog,0);
#endif
        if(!window)return;
        SendMessage(item(Target),CB_SETCURSEL,similar?1:0,0);
        resize(true);
        ui::topmostButton(window,true);
    }
    ShowWindow(window,SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(item(Input));
}
void closePanel(){if(window)DestroyWindow(window);}
void stopPanel(){session.shutdown();}
}
