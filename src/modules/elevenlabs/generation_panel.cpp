#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "audio.hpp"
#include "credentials.hpp"
#include "settings.hpp"
#include "input_icons.hpp"
#include "silence.hpp"
#include "preview_io.hpp"
#include <chrono>
#include <sstream>
#include <cstdio>

#ifndef _WIN32
struct SWELL_DialogResourceIndex {
    const char *resid,*title;
    int flags;
    void (*create)(HWND,int);
    int width,height;
    SWELL_DialogResourceIndex* next;
};
#endif

namespace media::generation {
namespace {
namespace ui=media::sound_search;
namespace colors=ui::chips;
enum Id { Input=1600,Grip,First,Choice,Custom,Loop,SpeedTitle,Speed,More,Generate,
          RangeTitle,Range,Percent,Polish,Model,Refresh,Wave,Play,Time,Prev,History,Next,Save,Insert,Arrow };
constexpr const char* targets[]={"Insert","New track","New take"};
constexpr double lengths[]={0,0,1,3,5,10,20};
constexpr int customDuration=int(std::size(lengths));
constexpr int baseW=304,baseH=143,minW=284,minH=119;
enum class Job { idle,list,audio };
#ifndef _WIN32
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeEditField(Input,8,6,288,35,ES_MULTILINE|ES_WANTRETURN);
    for(int id:{First,SpeedTitle,RangeTitle,Percent,Time})
        SWELL_MakeLabel(-1,"",id,0,0,30,12,0);
    for(int id:{Choice,Speed,Model})SWELL_MakeCombo(id,0,0,70,14,CBS_DROPDOWNLIST);
    SWELL_MakeEditField(Custom,0,0,33,14,ES_AUTOHSCROLL);
    SWELL_MakeCheckBox("Loop",Loop,0,0,45,14,BS_AUTOCHECKBOX);
    SWELL_MakeCheckBox("Auto-polish description",Polish,0,0,138,14,BS_AUTOCHECKBOX);
    if(!SWELL_MakeControl("",Range,"REAPERhfader",0,0,0,80,16,0))
        SWELL_MakeControl("",Range,"msctls_trackbar32",0,0,0,80,16,0);
    for(int id:{More,Generate,Refresh,Play,Prev,History,Next,Save,Insert,Arrow})
        SWELL_MakeButton(0,"",id,0,0,55,16,0);
}
#endif
void setText(HWND h,const std::string& s){
#ifdef _WIN32
    SetWindowTextW(h,audition::decode(s.c_str()).c_str());
#else
    SetWindowText(h,s.c_str());
#endif
}
std::string text(HWND h){
#ifdef _WIN32
    wchar_t value[16386]{};
    GetWindowTextW(h,value,int(std::size(value)));
    return silence::utf8(value);
#else
    char value[16386]{};
    GetWindowText(h,value,sizeof(value));
    return value;
#endif
}
void add(HWND h,const std::string& value){
#ifdef _WIN32
    SendMessageW(h,CB_ADDSTRING,0,LPARAM(audition::decode(value.c_str()).c_str()));
#else
    SendMessage(h,CB_ADDSTRING,0,LPARAM(value.c_str()));
#endif
}
std::string formatTime(double time){
    auto t=int(std::round(time*10));
    char buf[40]{};
    snprintf(buf,sizeof(buf),"%d:%02d.%d",t/600,t/10%60,t%10);
    return buf;
}
int popup(HWND parent,HWND anchor,const std::vector<std::string>& titles,int current){
    auto menu=CreatePopupMenu();
    if(!menu)return -1;
    for(int i=0;i<int(titles.size());++i){
        int flags=MF_STRING|(current==i?MF_CHECKED:0);
#ifdef _WIN32
        AppendMenuW(menu,flags,i+1,audition::decode(titles[i].c_str()).c_str());
#else
        InsertMenu(menu,i,MF_BYPOSITION|flags,i+1,titles[i].c_str());
#endif
    }
    RECT r{};GetWindowRect(anchor,&r);
    int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTALIGN|TPM_BOTTOMALIGN|TPM_NONOTIFY,
                          r.right,r.top-3,0,parent,nullptr);
    DestroyMenu(menu);
    return id-1;
}
struct Panel {
    explicit Panel(const eleven::Module& m):module(m){}
    const eleven::Module& module;
    HWND window{},owner{};
    int unitW{},unitH{},frameW{},frameH{},inputHeight{},destination{},index{-1};
    int startX{},startY{},oldHeight{};
    unsigned revision{};
    bool expanded{},ready{},menuOpen{},wasPlaying{};
    Audio audio;
    std::string message,pending,voiceId;
    std::vector<eleven::Voice> voices;
    std::vector<fs::path> files;
    Job job{};
    std::future<eleven::Result> worker;
    std::atomic_bool cancelled{false};
    bool voice()const{return module.voices!=nullptr;}
    int dx(int u)const{return unitW*u/baseW;}
    int dy(int u)const{return unitH*u/baseH;}
    int minimum()const{return dy(minH+(expanded?22:0))+frameH;}
    HWND item(int id)const{return GetDlgItem(window,id);}
    void label(int id,const std::string& value){setText(item(id),value);}
    int selection(int id)const{return int(SendMessage(item(id),CB_GETCURSEL,0,0));}
    void select(int id,int i){SendMessage(item(id),CB_SETCURSEL,i,0);}
    void show(int id,bool on){ShowWindow(item(id),on?SW_SHOWNA:SW_HIDE);}
    void invalidate(int id){InvalidateRect(item(id),nullptr,FALSE);}
    void status(std::string s){message=std::move(s);invalidate(Wave);}
    std::string name()const{return std::string("AI")+module.name+"Generation";}
    fs::path directory()const{
        auto root=api<const char*(*)()>("GetResourcePath");
        if(!root || !root())return {};
        return fs::u8path(root())/"Requiem"/"Data"/"Generated"/module.name;
    }
    void setup(HWND);
    void place();
    void remember();
    void layout();
    void more();
    void theme(bool);
    void start(Job);
    void cancel();
    void poll();
    void refresh();
    void choose(int);
    void action(int);
    void paint(HDC,RECT);
    void drawButton(HDC,RECT,int,bool,bool);
    LRESULT mouse(HWND,UINT,WPARAM,LPARAM);
    INT_PTR event(UINT,WPARAM,LPARAM);
};
#ifdef _WIN32
LRESULT CALLBACK childProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR ref){
    return reinterpret_cast<Panel*>(ref)->mouse(h,msg,w,l);
}
#else
LRESULT childProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto p=reinterpret_cast<Panel*>(GetWindowLong(GetParent(h),GWL_USERDATA));
    return p?p->mouse(h,msg,w,l):0;
}
#endif
void Panel::layout(){
    if(!ready)return;
    RECT c{};GetClientRect(window,&c);
    int right=c.right-dx(8),left=dx(8),footer=c.bottom-dy(22);
    int h=std::clamp(inputHeight,dy(18),std::max(dy(18),footer-dy(expanded?88:66)));
    int row=dy(11)+h,extra=row+dy(21);
    auto move=[&](int id,int x,int y,int width,int height){
#ifdef _WIN32
        if(id==Choice || id==Speed || id==Model)height=dy(145);
#endif
        SetWindowPos(item(id),nullptr,x,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
    };
    auto at=[&](int id,int x,int y,int width,int height=16){move(id,dx(x),y,dx(width),dy(height));};
    move(Input,left,dy(6),right-left,h);
    move(Grip,left,dy(6)+h,right-left,dy(5));
#ifdef _WIN32
    RECT edit{};GetClientRect(item(Input),&edit);
    InflateRect(&edit,-dx(4),-dy(3));
    SendMessage(item(Input),EM_SETRECT,0,LPARAM(&edit));
#endif
    bool custom=!voice() && selection(Choice)==customDuration;
    show(Loop,!voice());show(Custom,custom);show(Speed,voice());show(SpeedTitle,voice());
    at(First,8,row+dy(3),voice()?22:31,12);
    at(Choice,voice()?31:40,row+dy(1),voice()?70:62,14);
    at(Custom,104,row+dy(1),29,14);
    at(Loop,custom?137:109,row+dy(1),35,14);
    at(SpeedTitle,105,row+dy(3),23,12);at(Speed,130,row+dy(1),40,14);
    at(More,174,row,36);move(Generate,right-dx(65),row,dx(65),dy(16));
    for(int id:{RangeTitle,Range,Percent})show(id,expanded);
    show(Polish,expanded && !voice());show(Model,expanded && voice());show(Refresh,expanded && voice());
    at(RangeTitle,8,extra+dy(3),36,12);at(Range,44,extra,60);at(Percent,106,extra+dy(3),20,12);
    at(Polish,133,extra+dy(1),135,14);
    at(Model,129,extra+dy(1),77,14);move(Refresh,right-dx(65),extra,dx(65),dy(16));
    int top=extra+dy(expanded?22:0);
    move(Wave,left,top,right-left,std::max(dy(21),footer-dy(5)-top));
    at(Play,8,footer,17);at(Time,28,footer+dy(3),68,12);
    at(Prev,96,footer,15);at(History,112,footer,39);at(Next,152,footer,15);
    move(Save,right-dx(107),footer,dx(28),dy(16));
    move(Insert,right-dx(74),footer,dx(57),dy(16));
    move(Arrow,right-dx(17),footer,dx(17),dy(16));
#ifdef _WIN32
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
#else
    InvalidateRect(window,nullptr,TRUE);
#endif
}
void Panel::more(){
    expanded=!expanded;
    RECT r{};GetWindowRect(window,&r);
    label(More,expanded?"Less":"More");
    SetWindowPos(window,nullptr,0,0,r.right-r.left,std::max(minimum(),int(r.bottom-r.top)+dy(expanded?22:-22)),
                 SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER);
    layout();
}
void Panel::theme(bool force){
    if(!colors::refreshColors(ui::activeExplorer(),revision) && !force)return;
#ifdef _WIN32
    BOOL dark=colors::dark();
    DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    SetTimer(window,3,1,nullptr);
    for(int id:{Choice,Speed,Model})SetWindowTheme(item(id),dark?L"DarkMode_CFD":L"Explorer",nullptr);
    RedrawWindow(window,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
#else
    InvalidateRect(window,nullptr,TRUE);
    invalidate(Wave);
#endif
}
void Panel::place(){
    RECT bounds{},work{};
    GetWindowRect(owner,&bounds);
#ifdef _WIN32
    MONITORINFO info{sizeof(info)};
    if(GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&info))work=info.rcWork;
#else
    SWELL_GetViewPort(&work,&bounds,true);
#endif
    int width=baseW,height=baseH;
    auto read=api<const char*(*)(const char*,const char*)>("GetExtState");
    int input=35;
    if(auto value=read?read("Requiem",name().c_str()):nullptr){
        std::istringstream data(value);
        int range{},selected{},speed{},model{},loop{},dest{},open{},w{},h{},in{};
        if(data>>w>>h>>in>>dest>>open>>range>>selected>>speed>>model>>loop){
            width=std::clamp(w,minW,2000);
            height=std::clamp(h,minH,1400);
            input=std::clamp(in,18,1300);
            destination=std::clamp(dest,0,2);
            expanded=open==1;
            SendMessage(item(Range),TBM_SETPOS,TRUE,std::clamp(range,0,100));
            if(!voice())select(Choice,std::clamp(selected,0,customDuration));
            select(Speed,std::clamp(speed,0,5));
            select(Model,model==1?1:0);
            CheckDlgButton(window,Loop,loop?BST_CHECKED:BST_UNCHECKED);
            std::string duration;
            if(data>>duration && duration.size()<=6)label(Custom,duration);
            data>>voiceId;
        }
    }
    inputHeight=dy(input);
    int w=dx(width)+frameW,h=std::max(minimum(),dy(height)+frameH);
    int x=(bounds.left+bounds.right-w)/2+dx(voice()?12:-12);
    int y=(bounds.top+bounds.bottom-h)/2+dy(voice()?12:-12);
    if(work.right>work.left && work.bottom>work.top){
        w=std::min(w,int(work.right-work.left));h=std::min(h,int(work.bottom-work.top));
        x=std::clamp(x,int(work.left),int(work.right)-w);
        y=std::clamp(y,int(work.top),int(work.bottom)-h);
    }
    ready=true;
    SetWindowPos(window,nullptr,x,y,w,h,SWP_NOACTIVATE|SWP_NOZORDER);
    layout();
}
void Panel::remember(){
    if(!ready)return;
    auto save=api<void(*)(const char*,const char*,const char*,bool)>("SetExtState");
    RECT r{};GetClientRect(window,&r);
    if(!save || r.right<1 || r.bottom<1)return;
    auto duration=text(item(Custom));
    if(duration.empty() || duration.size()>6 || duration.find_first_not_of("0123456789.,")!=duration.npos)duration="5.0";
    int i=selection(Choice);
    if(voice() && i>=0 && i<int(voices.size()))voiceId=voices[i].id;
    std::ostringstream s;
    s<<(r.right*baseW+unitW/2)/unitW<<' '<<(r.bottom*baseH+unitH/2)/unitH<<' '
     <<(inputHeight*baseH+unitH/2)/unitH<<' '<<destination<<' '<<expanded<<' '
     <<SendMessage(item(Range),TBM_GETPOS,0,0)<<' '<<i<<' '<<selection(Speed)<<' '<<selection(Model)
     <<' '<<(IsDlgButtonChecked(window,Loop)==BST_CHECKED)<<' '<<duration<<' '<<voiceId;
    save("Requiem",name().c_str(),s.str().c_str(),true);
}

void Panel::setup(HWND h){
    window=h;
    setText(h,module.title);
    RECT r{},c{};
    GetWindowRect(h,&r);GetClientRect(h,&c);
    unitW=c.right>0?c.right:baseW*2;
    unitH=c.bottom>0?c.bottom:baseH*2;
    frameW=std::max(0,int(r.right-r.left)-unitW);
    frameH=std::max(0,int(r.bottom-r.top)-unitH);
#ifdef _WIN32
    for(int id:{Grip,Wave})SetWindowSubclass(item(id),childProc,1,DWORD_PTR(this));
    SendMessage(item(Input),EM_SETLIMITTEXT,16000,0);
    SendMessage(item(Custom),EM_SETLIMITTEXT,6,0);
    SendMessage(item(Choice),CB_SETDROPPEDWIDTH,dx(voice()?160:95),0);
#else
    SetWindowLong(h,GWL_USERDATA,LONG_PTR(this));
    for(int id:{Grip,Wave}){
        auto child=SWELL_CreateDialog(nullptr,nullptr,h,(DLGPROC)childProc,0);
        SetWindowLong(child,GWL_ID,id);ShowWindow(child,SW_SHOWNA);
    }
#endif
    label(First,voice()?"Voice":"Duration");label(Custom,"5.0");
    label(SpeedTitle,"Speed");label(RangeTitle,voice()?"Stability":"Influence");
    label(Refresh,"Refresh voices");
    label(Prev,"<");label(Next,">");label(Save,"Save");label(Arrow,"v");
    SendMessage(item(Range),TBM_SETRANGE,TRUE,MAKELONG(0,100));
    SendMessage(item(Range),TBM_SETPOS,TRUE,voice()?50:30);
    CheckDlgButton(h,Polish,!voice() && translate::polishDescriptions()?BST_CHECKED:BST_UNCHECKED);
    for(auto s:{"0.70x","0.80x","0.90x","1.00x","1.10x","1.20x"})add(item(Speed),s);
    select(Speed,3);
    for(auto s:{"Multilingual v2","Flash v2.5"})add(item(Model),s);
    select(Model,0);
    if(!voice())for(auto s:{"Auto","Time selection","1.0 s","3.0 s","5.0 s","10.0 s","20.0 s","Custom (s)"})add(item(Choice),s);
    select(Choice,0);
    expanded=false;
    destination=0;
    message.clear();voices.clear();voiceId.clear();
    audio.init();
    files=eleven::history(directory());
    index=-1;
    place();
    label(More,expanded?"Less":"More");
    label(Percent,std::to_string(SendMessage(item(Range),TBM_GETPOS,0,0))+"%");
    theme(true);
    choose(int(files.size())-1);
    SetTimer(h,1,40,nullptr);
    SetTimer(h,2,700,nullptr);
    if(voice())start(Job::list);
}
void Panel::choose(int i){
    if(i>=int(files.size()) || i<0){refresh();return;}
    index=i;
    status(audio.load(files[i])?"":"Cannot open this version in REAPER.");
    refresh();
}
void Panel::refresh(){
    bool available=!audio.file.empty();
    label(Generate,job!=Job::idle?"Stop":voice() && voices.empty()?"Load voices":module.button);
    label(Play,audio.playing?"Pause":"Play");
    label(History,files.empty()?"History":std::to_string(index+1)+" / "+std::to_string(files.size()));
    label(Insert,targets[destination]);
    label(Time,formatTime(audio.position)+" / "+formatTime(audio.seconds));
    for(int id:{Play,Save,Insert})EnableWindow(item(id),available);
    EnableWindow(item(History),!files.empty());
    EnableWindow(item(Prev),index>0);
    EnableWindow(item(Next),index+1<int(files.size()));
    EnableWindow(item(Refresh),job==Job::idle);
    if(voice())EnableWindow(item(Choice),!voices.empty() && job!=Job::list);
    wasPlaying=audio.playing;
    invalidate(Wave);
}
void Panel::start(Job mode){
    if(job!=Job::idle)return;
    if(worker.valid()){
        if(worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
            status("Stopping previous request. Please wait.");return;
        }
        worker={};
    }
    eleven::Request request;
    request.key=translation::elevenKey();
    if(request.key.empty()){status("Set the ElevenLabs API key in Requiem > AI > AI settings.");return;}
    if(mode==Job::audio && voice() && voices.empty())mode=Job::list;
    if(mode==Job::audio){
        request.directory=directory();
        request.text=text(item(Input));
        if(request.text.find_first_not_of(" \r\n\t")==std::string::npos){
            status(voice()?"Enter a script.":"Describe the sound to generate.");SetFocus(item(Input));return;
        }
        if(request.text.size()>16000){status("Input exceeds 16000 UTF-8 bytes.");return;}
        request.percent=int(SendMessage(item(Range),TBM_GETPOS,0,0));
        int i=selection(Choice);
        if(voice()){
            if(i<0 || i>=int(voices.size())){start(Job::list);return;}
            request.voice=voiceId=voices[i].id;
            request.model=selection(Model)==1?"eleven_flash_v2_5":"eleven_multilingual_v2";
            request.speed=(7+selection(Speed))/10.;
        }else{
            if(i==1){
                auto range=api<void(*)(bool,bool,double*,double*,bool)>("GetSet_LoopTimeRange");
                double begin=0,end=0;
                if(range)range(false,false,&begin,&end,false);
                if(!(end-begin>=.5 && end-begin<=30)){status("Select 0.5–30 seconds in REAPER first.");return;}
                request.seconds=end-begin;
            }else if(i==customDuration){
                auto value=text(item(Custom));
                std::replace(value.begin(),value.end(),',','.');
                std::istringstream input(value);
                double seconds{};
                if(!(input>>seconds) || !input.eof() || !(seconds>=.5 && seconds<=30)){
                    status("Enter a duration from 0.5 to 30 seconds.");return;
                }
                request.seconds=seconds;
            }else if(i>1 && i<customDuration)request.seconds=lengths[i];
            request.loop=IsDlgButtonChecked(window,Loop)==BST_CHECKED;
            if(IsDlgButtonChecked(window,Polish)==BST_CHECKED){
                request.polish=translate::configuredRequest();
                if(request.polish->key.empty()){
                    status("Set a text provider key or turn off Auto-polish under More.");return;
                }
            }
        }
        pending=request.text;
    }else{
        int i=selection(Choice);
        if(i>=0 && i<int(voices.size()))voiceId=voices[i].id;
    }
    auto run=mode==Job::audio?module.generate:module.voices;
    if(!run)return;
    cancelled=false;
    try{
        worker=std::async(std::launch::async,[this,run,r=std::move(request)]{
            return run(r,cancelled,eleven::send);
        });
    }catch(...){status("Could not start the ElevenLabs request.");return;}
    job=mode;
    status(mode==Job::audio?"Generating audio…":"Loading voices…");
    refresh();
}
void Panel::cancel(){
    cancelled=true;
    pending.clear();
    job=Job::idle;
    status("Stopped. A submitted request may still use credits.");
    refresh();
}
void Panel::poll(){
    if(job==Job::idle || worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    eleven::Result result;
    try{result=worker.get();}
    catch(...){result.error="ElevenLabs request failed.";}
    auto mode=job;job=Job::idle;
    status(result.error);
    if(mode==Job::list){
        voices=std::move(result.voices);
        SendMessage(item(Choice),CB_RESETCONTENT,0,0);
        int selected=0;
        for(int i=0;i<int(voices.size());++i){
            add(item(Choice),voices[i].name);
            if(voices[i].id==voiceId)selected=i;
        }
        if(!voices.empty())select(Choice,selected);
    }else{
        bool unchanged=pending==text(item(Input));
        if(!result.polished.empty() && unchanged)label(Input,result.polished);
        if(!result.file.empty()){
            files.push_back(std::move(result.file));
            if(files.size()>50)files.erase(files.begin());
            choose(int(files.size())-1);
            if(GetForegroundWindow()==window && unchanged &&
               (GetFocus()==item(Generate) || GetFocus()==item(Input)))SetFocus(item(Play));
        }
        pending.clear();
    }
    refresh();
}
void Panel::action(int id){
    if(id==Generate){if(job!=Job::idle)cancel();else start(Job::audio);}
    else if(id==More)more();
    else if(id==Refresh && voice())start(Job::list);
    else if(id==Play){
        if(audio.file.empty())return;
        if(job==Job::idle)status("");
        if(audio.playing)audio.pause();
        else if(!audio.play())status("Could not start REAPER preview.");
        refresh();
    }else if(id==Prev || id==Next)choose(index+(id==Next?1:-1));
    else if(id==Arrow || id==History){
        std::vector<std::string> rows;
        if(id==Arrow)rows={"Insert on current track","Insert on new track","Add as take to selected items"};
        else for(auto& file:files)rows.push_back(file.stem().u8string());
        menuOpen=true;
        int i=popup(window,item(id),rows,id==Arrow?destination:index);
        menuOpen=false;
        if(!window || i<0)return;
        if(id==Arrow && i<3){destination=i;refresh();}
        else if(id==History)choose(i);
    }else if(id==Insert || id==Save){
        auto error=id==Insert?audio.insert(destination):audio.save(window);
        if(window && job==Job::idle)status(error?error:"");
    }
}

void fill(HDC dc,RECT r,int color){
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&r,brush);DeleteObject(brush);
}
void Panel::paint(HDC dc,RECT r){
    int w=r.right,h=r.bottom,bg=colors::background(),ink=colors::foreground();
    if(w<1 || h<1)return;
    int paper=colors::mix(bg,colors::dark()?RGB(0,0,0):RGB(255,255,255),colors::dark()?23:68);
    fill(dc,r,paper);
    if(!message.empty() || audio.file.empty()){
        std::string hint=message;
        if(hint.empty()){
#ifdef __APPLE__
            hint="Cmd+Enter to generate";
#else
            hint="Ctrl+Enter to generate";
#endif
            hint+="  ·  Uses ElevenLabs credits";
        }
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,colors::mix(ink,paper,15));
        r.left+=dx(3);r.right-=dx(3);
#ifdef _WIN32
        SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
        DrawTextW(dc,audition::decode(hint.c_str()).c_str(),-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
#else
        DrawText(dc,hint.c_str(),-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
#endif
        return;
    }
    int mid=h/2;
    int pos=int(std::clamp(audio.position/audio.seconds,0.,1.)*(w-1));
    int grid=colors::mix(paper,ink,10);
    int divisions=std::clamp(int(std::round(audio.seconds)),3,10);
    for(int i=1;i<divisions*5;++i){
        int x=w*i/(divisions*5);
        fill(dc,{x,0,x+1,i%5?dy(2):h},grid);
    }
    fill(dc,{0,mid,w,mid+1},colors::mix(paper,ink,24));
    if(auto wave=audio.peaks.find(audio.decoded)){
        int shade=colors::mix(colors::button(),ink,45);
        for(int part=0;part<2;++part){
            auto brush=CreateSolidBrush(part?colors::mix(shade,paper,17):colors::mix(shade,ink,27));
            for(int x=part?pos:0;x<(part?w:pos);++x){
                auto peak=requiem::peakRange(*wave,x,w);
                RECT bar{x,mid-int(peak.high*mid),x+1,mid-int(peak.low*mid)+1};
                FillRect(dc,&bar,brush);
            }
            DeleteObject(brush);
        }
    }
    fill(dc,{pos,0,pos+1,h},ink);
    for(int i=0;i<4;++i)fill(dc,{pos-3+i,i,pos+4-i,i+1},ink);
}
#ifdef _WIN32
void Panel::drawButton(HDC dc,RECT r,int id,bool pressed,bool focus){
    int bg=colors::background(),ink=colors::foreground(),face=bg;
    int saved=SaveDC(dc);
    SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
    SetBkMode(dc,TRANSPARENT);
    fill(dc,r,bg);
    if(id==Insert || id==Arrow || id==Generate){
        face=colors::button();ink=colors::buttonText();
        if(pressed)face=colors::mix(face,ink,14);
        auto brush=CreateSolidBrush(face);
        auto old=SelectObject(dc,brush);
        auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
        RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,dx(5),dx(5));
        SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(brush);
        if(id==Insert)fill(dc,{r.right-dx(4),0,r.right,r.bottom},face);
        if(id==Arrow){
            fill(dc,{0,0,dx(4),r.bottom},face);
            fill(dc,{0,r.bottom/4,1,r.bottom*3/4},colors::mix(face,ink,50));
        }
    }else if(pressed)fill(dc,r,face=colors::mix(bg,ink,12));
    if(!IsWindowEnabled(item(id)))ink=colors::mix(face,ink,44);
    if(id==Arrow || id==More){
        RECT a=r;
        if(id==More)a.left=a.right-dx(13);
        ui::icons::draw(dc,a,id==More && expanded?ui::icons::up:ui::icons::down,ink,face);
        if(id==More)r.right=a.left;
    }
    if(id==Play || id==Prev || id==Next || id==Save){
        static ToolbarIcon icons[5];
        int glyph=id==Play?(audio.playing?1:0):id==Prev?2:id==Next?3:4;
        icons[glyph].draw(dc,r,std::min(dx(10),dy(10)),ink,face,[glyph](double x,double y){
            if(glyph==0)return x>4 && x<18 && std::abs(y-10)<(18-x)*.55;
            if(glyph==1)return y>3 && y<17 && std::abs(std::abs(x-10)-4)<1.9;
            if(glyph==2 || glyph==3){
                if(glyph==3)x=20-x;
                return std::abs(y-10)<6 && std::abs(x-6-std::abs(y-10))<1.2;
            }
            if(x<2 || x>18 || y<2 || y>18 || x-y>12)return false;
            return x<3.6 || x>16.4 || y<3.6 || y>16.4 ||
                (x>5 && x<15 && ((y<8 && (x>13.5 || y>6.5)) ||
                (y>10 && (x<6.5 || x>13.5 || y<11.5))));
        });
    }else if(id!=Arrow){
        wchar_t buf[64]{};GetWindowTextW(item(id),buf,64);
        SetTextColor(dc,ink);
        DrawTextW(dc,buf,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    }
    if(focus){InflateRect(&r,-2,-2);DrawFocusRect(dc,&r);}
    RestoreDC(dc,saved);
}
#endif
LRESULT Panel::mouse(HWND h,UINT msg,WPARAM w,LPARAM l){
    bool grip=h==item(Grip);
    int x=short(LOWORD(l)),y=short(HIWORD(l));
    POINT pt{x,y};
    switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);
            RECT r{};GetClientRect(h,&r);
            if(dc){
                if(grip)fill(dc,r,colors::background());
                else paint(dc,r);
            }
            EndPaint(h,&ps);return 0;
        }
        case WM_SETCURSOR:SetCursor(LoadCursor(nullptr,grip?IDC_SIZENS:IDC_HAND));return TRUE;
        case WM_LBUTTONDBLCLK:
            if(grip){inputHeight=dy(18);layout();}
            else if(!audio.file.empty())action(Play);
            return 0;
        case WM_LBUTTONDOWN:
            if(!grip && audio.file.empty())return 0;
            ClientToScreen(h,&pt);startX=pt.x;startY=pt.y;
            if(grip){RECT r{};GetClientRect(item(Input),&r);oldHeight=r.bottom;}
            SetCapture(h);return 0;
        case WM_MOUSEMOVE:
            if(GetCapture()==h){
                ClientToScreen(h,&pt);
                if(grip){
                    int delta=pt.y-startY;
#ifdef __APPLE__
                    delta=-delta;
#endif
                    RECT r{};GetClientRect(window,&r);
                    inputHeight=std::clamp(oldHeight+delta,dy(18),std::max(dy(18),int(r.bottom)-dy(expanded?110:88)));
                    layout();
                }else if(std::abs(pt.x-startX)+std::abs(pt.y-startY)>dx(4)){
                    ReleaseCapture();audio.drag(h);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if(GetCapture()==h){
                ReleaseCapture();
                if(!grip){
                    RECT r{};GetClientRect(h,&r);
                    if(job==Job::idle)status("");
                    audio.seek(double(x)/std::max(1,int(r.right)));
                    SetFocus(item(Play));refresh();
                }
            }
            return 0;
        case WM_DESTROY:if(GetCapture()==h)ReleaseCapture();break;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
INT_PTR Panel::event(UINT msg,WPARAM w,LPARAM l){
    switch(msg){
        case WM_SIZE:if(w!=SIZE_MINIMIZED)layout();return TRUE;
        case WM_GETMINMAXINFO:
            if(unitW && l){
                auto m=reinterpret_cast<MINMAXINFO*>(l);
                m->ptMinTrackSize.x=dx(minW)+frameW;
                m->ptMinTrackSize.y=minimum();
                return TRUE;
            }
            break;
#ifdef _WIN32
        case WM_ERASEBKGND:{
            RECT bounds{};GetClientRect(window,&bounds);
            fill(HDC(w),bounds,colors::background());
            return TRUE;
        }
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN:case WM_CTLCOLORDLG:{
            auto dc=HDC(w);
            int bg=colors::background();
            if(HWND(l)==item(Input) || HWND(l)==item(Custom))
                bg=colors::dark()?colors::mix(bg,colors::foreground(),5):colors::mix(bg,RGB(255,255,255),63);
            SetBkColor(dc,bg);SetDCBrushColor(dc,bg);SetTextColor(dc,colors::foreground());
            return INT_PTR(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            if(l && w>=More && w<=Arrow){
                auto b=reinterpret_cast<DRAWITEMSTRUCT*>(l);
                drawButton(b->hDC,b->rcItem,int(w),(b->itemState&ODS_SELECTED)!=0,
                           (b->itemState&ODS_FOCUS) && !(b->itemState&ODS_NOFOCUSRECT));
                return TRUE;
            }
            break;
#endif
        case WM_TIMER:
            if(w==1){
                poll();
                if(audio.tick()){
                    invalidate(Wave);
                    label(Time,formatTime(audio.position)+" / "+formatTime(audio.seconds));
                }
                if(wasPlaying!=audio.playing)refresh();
            }else if(w==2)theme(false);
            else if(w==3){KillTimer(window,3);layout();}
            return TRUE;
        case WM_HSCROLL:
            label(Percent,std::to_string(SendMessage(item(Range),TBM_GETPOS,0,0))+"%");
            return TRUE;
        case WM_COMMAND:{
            int id=LOWORD(w);
            if(id==IDCANCEL){DestroyWindow(window);return TRUE;}
            if(id==Choice && HIWORD(w)==CBN_SELCHANGE){layout();return TRUE;}
            if(HIWORD(w)!=0 || id==IDOK)return FALSE;
            action(id);
            return TRUE;
        }
        case WM_CLOSE:DestroyWindow(window);return TRUE;
        case WM_DESTROY:
            KillTimer(window,1);KillTimer(window,2);KillTimer(window,3);
            remember();
            ready=false;
            cancelled=true;job=Job::idle;pending.clear();
            ui::topmostButton(window,false);
            audio.shutdown();
            window=nullptr;
            return TRUE;
    }
    return FALSE;
}
template<const eleven::Module& M> Panel& panel(){
    static Panel instance(M);
    return instance;
}
template<const eleven::Module& M> INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto& p=panel<M>();
    if(msg==WM_INITDIALOG){p.setup(h);return TRUE;}
    return p.window==h?p.event(msg,w,l):FALSE;
}
}
template<const eleven::Module& M> void Tool<M>::open(HWND owner,bool){
    auto& p=panel<M>();
    if(!p.window){
        p.owner=owner;
#ifdef _WIN32
        CreateDialogW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(307),owner,dialog<M>);
#else
        static SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(307),M.title,6,controls,baseW*2,baseH*2,nullptr};
        SWELL_CreateDialog(&resource,resource.resid,owner,dialog<M>,0);
#endif
        if(!p.window)return;
        ui::topmostButton(p.window,true);
    }
    ShowWindow(p.window,SW_SHOW);
    SetForegroundWindow(p.window);
    SetFocus(p.item(Input));
}
template<const eleven::Module& M> int Tool<M>::key(MSG* msg,HWND focus){
    auto& p=panel<M>();
    if(!p.window || p.menuOpen || !focus || (p.window!=focus && !IsChild(p.window,focus)))return 0;
    auto key=msg->wParam;
    int id=int(GetWindowLong(focus,GWL_ID));
#ifdef _WIN32
    if((id==Choice || id==Speed || id==Model) && SendMessage(focus,CB_GETDROPPEDSTATE,0,0))return -1;
#endif
    if(key==VK_ESCAPE){
        if(p.job!=Job::idle)p.cancel();else close();
        return 1;
    }
    if(key==VK_RETURN && ui::control() && !ui::down(VK_SHIFT) && !ui::down(VK_MENU)){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        p.start(Job::audio);return 1;
    }
    if(key==VK_TAB)return 0;
    if(key==VK_DOWN && (id==Insert || id==Arrow)){p.action(Arrow);return 1;}
    if(id==Input || id==Custom){
#ifdef __APPLE__
        return -10;
#else
        return -1;
#endif
    }
    if(key==VK_SPACE && id!=Loop && id!=Polish){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        p.action(Play);return 1;
    }
    if(key==VK_RETURN && (id==More || id==Generate || id==Refresh || (id>=Play && id<=Arrow))){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        p.action(id);return 1;
    }
    return 0;
}
template<const eleven::Module& M> void Tool<M>::close(){
    auto h=panel<M>().window;
    if(h)DestroyWindow(h);
}
template<const eleven::Module& M> void Tool<M>::stop(){
    close();
    auto& p=panel<M>();
    p.cancelled=true;
    if(p.worker.valid()){p.worker.wait();p.worker={};}
}
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
template struct Tool<eleven::sound>;
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
template struct Tool<eleven::voice>;
#endif
}
