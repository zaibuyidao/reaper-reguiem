#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "audio.hpp"
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
#include "script_host.hpp"
#endif
#include "folders.hpp"
#include "history.hpp"
#include "ai_scrollbar.hpp"
#include "credentials.hpp"
#include "settings.hpp"
#include "ai_split_button.hpp"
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
          RangeTitle,Range,Percent,Polish,Model,Refresh,Wave,Play,Time,Prev,History,Next,Save,Insert,Arrow,Folder,GenerateOptions,Candidates,
          ModeTitle=1630,Grouping,VersionsTitle,Versions,Roles,ImportScript,Tags,Summary };
constexpr const char* targets[]={"Insert","New track","New take","Sequence","Takes","Timed","Insert picks","Timed picks"};
constexpr double lengths[]={0,0,1,3,5,10,20};
constexpr int customDuration=int(std::size(lengths));
constexpr int baseW=304,baseH=143,minW=304,minH=119;
constexpr int rowUnits=34,defaultRows=3;
enum class Job { idle,list,audio,tagging,batch };
enum class RunMode { normal,repeat,edited };
enum class MenuAction { generate,repeat,edited,reuse,autoplay,refresh,open,scan,locate,copy,save,insert,
                        favorite,filter,remove,restore,versions };
struct Entry {MenuAction action;std::string title;bool checked{};};
#ifndef _WIN32
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeEditField(Input,8,6,288,35,ES_MULTILINE|ES_WANTRETURN);
    for(int id:{First,SpeedTitle,RangeTitle,Percent,Time})
        SWELL_MakeLabel(-1,"",id,0,0,30,12,0);
    for(int id:{Choice,Speed,Model,Candidates})SWELL_MakeCombo(id,0,0,70,14,CBS_DROPDOWNLIST);
    SWELL_MakeEditField(Custom,0,0,33,14,ES_AUTOHSCROLL);
    SWELL_MakeCheckBox("Loop",Loop,0,0,45,14,BS_AUTOCHECKBOX);
    SWELL_MakeCheckBox("Auto-polish description",Polish,0,0,138,14,BS_AUTOCHECKBOX);
    if(!SWELL_MakeControl("",Range,"REAPERhfader",0,0,0,80,16,0))
        SWELL_MakeControl("",Range,"msctls_trackbar32",0,0,0,80,16,0);
    for(int id:{More,Refresh,Play,Prev,History,Next,Save,Folder})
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
    POINT pt{};
    int flags=TPM_RETURNCMD|TPM_NONOTIFY;
    if(anchor){
        RECT r{};GetWindowRect(anchor,&r);
        pt={r.right,r.top-3};
        flags|=TPM_RIGHTALIGN|TPM_BOTTOMALIGN;
    }else GetCursorPos(&pt);
    int id=TrackPopupMenu(menu,flags,pt.x,pt.y,0,parent,nullptr);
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
    bool expanded{},ready{},menuOpen{},insertMenu{},wasPlaying{};
    Audio audio;
    std::string message,pending,voiceId;
    std::vector<eleven::Voice> voices;
    std::vector<fs::path> files;
    // Paths are chronological on disk. Row zero is the newest entry.
    ui::ScrollBar scroll;
    int first{},page{1},pitch{},notice{};
    std::vector<std::wstring> visible;
    unsigned folderVersion{};
    bool rescan{},favoriteOnly{},optionsOpen{};
    std::string generateText;
    eleven::Journal journal;
    std::vector<fs::path> catalog;
    std::vector<eleven::Row> rows;
    eleven::Request soundRequest;
    eleven::Recording soundRecord;
    int soundRemaining{};
    bool restoreSelection{};
    int savedDestination{};
    void loadState();
    void saveState();
    void rebuild(fs::path selected,bool keepMessage=false);
    void record(const fs::path&,eleven::Recording,bool prefer);
    void toggleFavorite(int);
    void version(int,int,bool audition=true);
    void versionMenu(int);
    void useSettings();
    void generationMenu();
    void showMenu(HWND,const std::vector<Entry>&);
    void runAction(MenuAction);
    void labelGenerate();
    void finishSound(eleven::Result&);
    void queueSound();
    void autoPreview();
    struct WaveLayout {
        int left,right,top,mid,bottom,versionLeft,button,slots;
    };
    WaveLayout rowLayout(int file,int y,int width)const;
    bool rowAction(int x,int y,bool rightClick);
    bool canRepeat()const{return !audio.file.empty() && !journal.get(audio.file).text.empty();}
    void queueJob(Job,eleven::Request);
    std::future<std::vector<fs::path>> scanner;
    Job job{};
    std::future<eleven::Result> worker;
    std::atomic_bool cancelled{false};
    bool voice()const{return module.voices!=nullptr;}
    int dx(int u)const{return unitW*u/baseW;}
    int dy(int u)const{return unitH*u/baseH;}
    int optionHeight()const{return voice()?34:21;}
    int extraUnits()const{return (voice()?21:0)+(expanded?optionHeight():0);}
    int minimum()const{return dy(minH+extraUnits())+frameH;}
    HWND item(int id)const{return GetDlgItem(window,id);}
    void label(int id,const std::string& value){setText(item(id),value);}
    int selection(int id)const{return int(SendMessage(item(id),CB_GETCURSEL,0,0));}
    void select(int id,int i){SendMessage(item(id),CB_SETCURSEL,i,0);}
    void show(int id,bool on){ShowWindow(item(id),on?SW_SHOWNA:SW_HIDE);}
    void invalidate(int id){InvalidateRect(item(id),nullptr,FALSE);}
    void status(std::string s){message=std::move(s);viewport(first);}
    std::string name()const{return std::string("AI")+module.name+"Generation";}
    fs::path directory()const{return library().directory(voice());}
    void scan();
    void pollHistory();
    void viewport(int top);
    int fileAt(int y)const;
    void historyMenu(bool context);
    void updatePercent(){
        int value=int(SendMessage(item(Range),TBM_GETPOS,0,0));
        if(voice() && selection(Model)==2){
            value=50*((value+25)/50);
        }
        label(Percent,std::to_string(value)+"%");
    }
    void setup(HWND);
    void place();
    void remember();
    void layout();
    void more();
    void theme(bool);
    void start(Job,RunMode=RunMode::normal);
    void cancel();
    void poll();
    void refresh();
    void choose(int);
    void action(int);
    void paint(HDC,RECT);
    void drawButton(HDC,RECT,int,bool,bool);
    LRESULT mouse(HWND,UINT,WPARAM,LPARAM);
    INT_PTR event(UINT,WPARAM,LPARAM);
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    int requestCount{};
    bool showSpeed{true};
    eleven::script::Cast cast;
    eleven::script::Batch batch;
    eleven::Request batchRequest;
    void setupVoice();
    void saveVoice();
    void updateScript();
    void updateVoiceButtons();
    void voiceAction(int,bool context=false);
    std::string voiceText()const;
    void replaceScript(const std::string&);
    void startTags();
    void startBatch(eleven::Request,RunMode);
    void queueNext();
    void finishVoice(Job,eleven::Result&);
    void clearBatch(){batch={};batchRequest={};}
#endif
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
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
#include "voice_panel.inc"
#endif
#include "history_panel.inc"
void Panel::layout(){
    if(!ready)return;
    RECT c{};GetClientRect(window,&c);
    int right=c.right-dx(8),left=dx(8),footer=c.bottom-dy(22);
    int h=std::clamp(inputHeight,dy(18),std::max(dy(18),footer-dy(66+extraUnits())));
    int row=dy(11)+h,extra=row+dy(21);
    auto move=[&](int id,int x,int y,int width,int height){
#ifdef _WIN32
        if(id==Choice || id==Speed || id==Model || id==Grouping || id==Versions || id==Candidates)height=dy(145);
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
    bool speed=false;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    speed=voice() && expanded && showSpeed;
#endif
    show(Loop,!voice());show(Custom,custom);show(Speed,speed);show(SpeedTitle,speed);
    show(Model,voice());show(Refresh,false);show(Candidates,!voice());
    show(Polish,expanded && !voice());
    for(int id:{RangeTitle,Range,Percent})show(id,expanded);
    if(voice()){
        show(ModeTitle,true);show(Summary,expanded);
        for(int id:{Roles,ImportScript,Tags,Grouping,VersionsTitle,Versions})show(id,true);
        at(ImportScript,8,row,37);
        at(Roles,49,row,34);
        at(Tags,87,row,32);
        move(ModeTitle,right-dx(161),row+dy(3),dx(23),dy(12));
        move(Grouping,right-dx(137),row+dy(1),dx(70),dy(14));
        move(VersionsTitle,right-dx(62),row+dy(3),dx(34),dy(12));
        move(Versions,right-dx(27),row+dy(1),dx(27),dy(14));
        row=extra;
        extra+=dy(21);
    }
    auto check=[&](int id,int x,int y,int width){
#ifdef _WIN32
        int height=dy(9);
#else
        int height=dy(11);
#endif
        move(id,x,y+(dy(16)-height+1)/2,width,height);
    };
    int gen=right-dx(77),moreX=gen-dx(37);
    at(First,8,row+dy(3),voice()?22:30,12);
    if(voice()){
        move(Choice,dx(31),row+dy(1),moreX-dx(111),dy(14));
        move(Model,moreX-dx(76),row+dy(1),dx(73),dy(14));
    }else{
        int end=moreX-dx(4);
        int afterDuration=end-dx(custom?91:65);
        move(Choice,dx(38),row+dy(1),afterDuration-dx(41),dy(14));
        if(custom)move(Custom,afterDuration,row+dy(1),dx(25),dy(14));
        check(Loop,end-dx(64),row,dx(30));
        move(Candidates,end-dx(33),row+dy(1),dx(33),dy(14));
    }
    move(More,moreX,row,dx(34),dy(16));
    move(Generate,gen,row,right-dx(17)-gen,dy(16));
    move(GenerateOptions,right-dx(17),row,dx(17),dy(16));
    int option=right-dx(voice()?(speed?75:0):104);
    int percent=option-dx(24);
    at(RangeTitle,8,extra+dy(3),36,12);
    move(Range,dx(44),extra+dy(2),percent-dx(48),dy(12));
    move(Percent,percent,extra+dy(3),dx(22),dy(12));
    check(Polish,option,extra,right-option);
    if(speed){
        move(SpeedTitle,option+dx(2),extra+dy(3),dx(25),dy(12));
        move(Speed,right-dx(45),extra+dy(1),dx(45),dy(14));
    }
    if(voice())move(Summary,left,extra+dy(19),right-left,dy(12));
    int top=extra+(expanded?dy(optionHeight()):0);
    move(Wave,left,top,right-left,std::max(dy(21),footer-dy(5)-top));
    viewport(first);
    at(Play,8,footer,16);at(Time,25,footer+dy(3),60,12);
    at(Prev,86,footer,12);at(History,98,footer,60);at(Next,158,footer,12);
    // Compute the shared edge once so fractional dialog units cannot leave a gap.
    int join=right-dx(17),start=join-dx(46);
    move(Folder,start-dx(45),footer,dx(21),dy(16));
    move(Save,start-dx(24),footer,dx(21),dy(16));
    move(Insert,start,footer,join-start,dy(16));
    move(Arrow,join,footer,right-join,dy(16));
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
    SetWindowPos(window,nullptr,0,0,r.right-r.left,std::max(minimum(),int(r.bottom-r.top)+dy(expanded?optionHeight():-optionHeight())),
                 SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER);
    layout();
}
void Panel::theme(bool force){
    if(!colors::refreshColors(ui::activeExplorer(),revision) && !force)return;
#ifdef _WIN32
    BOOL dark=colors::dark();
    DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    SetTimer(window,3,1,nullptr);
    for(int id:{Choice,Speed,Model,Candidates})SetWindowTheme(item(id),dark?L"DarkMode_CFD":L"Explorer",nullptr);
    if(voice())for(int id:{Grouping,Versions})SetWindowTheme(item(id),dark?L"DarkMode_CFD":L"Explorer",nullptr);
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
    int width=baseW,height=94+defaultRows*rowUnits+extraUnits();
    auto read=api<const char*(*)(const char*,const char*)>("GetExtState");
    int input=35;
    if(auto value=read?read("Requiem",name().c_str()):nullptr){
        std::string saved=value;
        bool current=saved.compare(0,3,"v3 ")==0;
        bool listLayout=current || saved.compare(0,3,"v2 ")==0;
        std::istringstream data(listLayout?saved.substr(3):saved);
        int range{},selected{},speed{},model{},loop{},dest{},open{},w{},h{},in{};
        if(data>>w>>h>>in>>dest>>open>>range>>selected>>speed>>model>>loop){
            width=std::clamp(w,minW,2000);
            height=std::clamp(h,minH,1400);
            input=std::clamp(in,18,1300);
            destination=dest>=0 && dest<=2?dest:0;
            if(voice() && current && dest>=3 && dest<int(std::size(targets)))savedDestination=dest;
            expanded=open==1;
            SendMessage(item(Range),TBM_SETPOS,TRUE,std::clamp(range,0,100));
            if(!voice())select(Choice,std::clamp(selected,0,customDuration));
            select(Speed,std::clamp(speed,0,5));
            select(Model,std::clamp(model,0,3));
            CheckDlgButton(window,Loop,loop?BST_CHECKED:BST_UNCHECKED);
            std::string duration;
            if(data>>duration && duration.size()<=6)label(Custom,duration);
            data>>voiceId;
            // Upgrade the old single-preview dimensions once, retaining all controls.
            if(!current)height=std::max(height,59+input+defaultRows*rowUnits+extraUnits());
        }
    }
    inputHeight=dy(input);
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())updateScript();
#endif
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
    saveState();
    auto save=api<void(*)(const char*,const char*,const char*,bool)>("SetExtState");
    RECT r{};GetClientRect(window,&r);
    if(!save || r.right<1 || r.bottom<1)return;
    auto duration=text(item(Custom));
    if(duration.empty() || duration.size()>6 || duration.find_first_not_of("0123456789.,")!=duration.npos)duration="5.0";
    int i=selection(Choice);
    if(voice() && i>=0 && i<int(voices.size()))voiceId=voices[i].id;
    std::ostringstream s;
    s<<"v3 "<<(r.right*baseW+unitW/2)/unitW<<' '<<(r.bottom*baseH+unitH/2)/unitH<<' '
     <<(inputHeight*baseH+unitH/2)/unitH<<' '<<destination<<' '<<expanded<<' '
     <<SendMessage(item(Range),TBM_GETPOS,0,0)<<' '<<i<<' '<<selection(Speed)<<' '<<selection(Model)
     <<' '<<(IsDlgButtonChecked(window,Loop)==BST_CHECKED)<<' '<<duration<<' '<<voiceId;
    save("Requiem",name().c_str(),s.str().c_str(),true);
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())saveVoice();
#endif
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
    // Use the same themed fader as the Similarity panel. A missing host class
    // must not prevent the dialog itself from being created.
    constexpr DWORD sliderStyle=WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP;
    HWND fader=CreateWindowExW(0,L"REAPERhfader",L"",sliderStyle,0,0,120,24,h,
                               HMENU(INT_PTR(Range)),nullptr,nullptr);
    if(!fader)fader=CreateWindowExW(0,TRACKBAR_CLASSW,L"",sliderStyle|TBS_NOTICKS,0,0,120,24,h,
                                    HMENU(INT_PTR(Range)),nullptr,nullptr);
    if(fader)SetWindowPos(fader,item(Generate),0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
    for(int id:{Grip,Wave})SetWindowSubclass(item(id),childProc,1,DWORD_PTR(this));
    SendMessage(item(Input),EM_SETLIMITTEXT,16000,0);
    SendMessage(item(Custom),EM_SETLIMITTEXT,6,0);
    SendMessage(item(Choice),CB_SETDROPPEDWIDTH,dx(voice()?160:95),0);
#else
    SetWindowLong(h,GWL_USERDATA,LONG_PTR(this));
    for(int id:{Grip,Wave,Insert,Arrow,Generate,GenerateOptions}){
        auto child=SWELL_CreateDialog(nullptr,nullptr,h,(DLGPROC)childProc,0);
        SetWindowLong(child,GWL_ID,id);ShowWindow(child,SW_SHOWNA);
    }
#endif
    scroll.attach(item(Wave));
    label(Folder,"Open");
    label(First,voice()?"Voice":"Duration");label(Custom,"5.0");
    label(SpeedTitle,"Speed");label(RangeTitle,voice()?"Stability":"Influence");
    label(Refresh,"Refresh voices");
    label(Prev,"<");label(Next,">");label(Save,"Save");label(Arrow,"v");
    SendMessage(item(Range),TBM_SETRANGE,TRUE,MAKELONG(0,100));
    SendMessage(item(Range),TBM_SETTIC,0,50);
    SendMessage(item(Range),TBM_SETPOS,TRUE,voice()?50:30);
    CheckDlgButton(h,Polish,!voice() && translate::polishDescriptions()?BST_CHECKED:BST_UNCHECKED);
    for(auto s:{"0.70x","0.80x","0.90x","1.00x","1.10x","1.20x"})add(item(Speed),s);
    select(Speed,3);
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())setupVoice();
#endif
    select(Model,0);
    for(int i=1;i<=5;++i)add(item(Candidates),std::to_string(i)+"×");
    select(Candidates,0);
    if(!voice())for(auto s:{"Auto","Time selection","1.0 s","3.0 s","5.0 s","10.0 s","20.0 s","Custom (s)"})add(item(Choice),s);
    select(Choice,0);
    expanded=false;
    destination=savedDestination=0;
    message.clear();voices.clear();voiceId.clear();
    audio.init();
    files.clear();first=0;
    index=-1;
    loadState();
    place();
    label(More,expanded?"Less":"More");
    updatePercent();
    theme(true);
    refresh();
    scan();
    SetTimer(h,1,40,nullptr);
    SetTimer(h,2,700,nullptr);
    if(voice())start(Job::list);
}
void Panel::scan(){
    folderVersion=folderRevision();
    if(scanner.valid()){rescan=true;return;}
    rescan=false;
    try{
        scanner=std::async(std::launch::async,[store=library(),isVoice=voice()]{
            return store.files(isVoice);
        });
    }catch(...){status("Cannot read generation history.");}
}
void Panel::pollHistory(){
    if(folderVersion!=folderRevision())scan();
    if(!scanner.valid() || scanner.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    std::vector<fs::path> found;
    try{found=scanner.get();}catch(...){status("Cannot read generation history.");return;}
    if(rescan){scan();return;}
    catalog=std::move(found);
    auto selected=restoreSelection?journal.last:audio.file;
    bool restore=restoreSelection;
    restoreSelection=false;
    rebuild(selected,true);
    if(restore && savedDestination && selected==audio.file && !selected.empty()){
        destination=savedDestination;refresh();
    }
}
void Panel::viewport(int top){
    if(!ready)return;
    RECT r{};GetClientRect(item(Wave),&r);
    int height=std::max(1,int(r.bottom));
    notice=!message.empty() && !files.empty()?std::min(dy(14),height/2):0;
    int count=int(files.size());
    int rowHeight=std::max(1,(unitH*rowUnits+baseH/2)/baseH);
    page=std::max(1,(height+2)/rowHeight);
    pitch=std::max(1,(height-notice)/page);
    first=std::clamp(top,0,std::max(0,count-page));
    scroll.sync(count,page,first);
    visible.clear();
    for(int i=0;i<page && first+i<count;++i)
        visible.push_back(audition::decode(files[count-1-first-i].u8string().c_str()));
    audio.peaks.setVisible(visible);
    invalidate(Wave);
}
int Panel::fileAt(int y)const{
    if(y<notice || !pitch)return -1;
    int row=(y-notice)/pitch;
    if(row>=int(visible.size()))return -1;
    return int(files.size())-1-first-row;
}
void Panel::choose(int i){
    if(i>=int(files.size()) || i<0)return;
    index=i;
    if(job==Job::idle)message.clear();
    if(audio.file!=files[i] && !audio.load(files[i]))message="Cannot open this version in REAPER.";
    viewport(first);
    int row=int(files.size())-1-index;
    if(row<first || row>=first+page)viewport(row<first?row:row-page+1);
    refresh();
}
void Panel::refresh(){
    bool available=!audio.file.empty();
    labelGenerate();
    label(Play,audio.playing?"Pause":"Play");
    label(History,favoriteOnly?"Favorites":files.empty()?"History":std::to_string(int(files.size())-index)+" / "+std::to_string(files.size()));
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())updateVoiceButtons();
#endif
    label(Insert,targets[destination]);
    label(Time,formatTime(audio.position)+" / "+formatTime(audio.seconds));
    for(int id:{Play,Save,Insert})EnableWindow(item(id),available && (id!=Insert || job!=Job::batch));
    EnableWindow(item(History),TRUE);
    EnableWindow(item(Prev),index+1<int(files.size()));
    EnableWindow(item(Next),index>0);
    EnableWindow(item(Refresh),job==Job::idle);
    EnableWindow(item(Candidates),job==Job::idle);
    if(voice())EnableWindow(item(Choice),!voices.empty() && job==Job::idle);
    invalidate(Insert);invalidate(Arrow);
    wasPlaying=audio.playing;
    invalidate(Wave);
}
void Panel::start(Job mode,RunMode how){
    if(job!=Job::idle)return;
    if(worker.valid()){
        if(worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
            status("Stopping previous request. Please wait.");return;
        }
        worker={};
    }
    eleven::Request request;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(mode==Job::tagging){startTags();return;}
#endif
    request.key=translation::elevenKey();
    if(request.key.empty()){status("Set the ElevenLabs API key in Requiem > AI > AI settings.");return;}
    if(mode==Job::audio && voice() && voices.empty())mode=Job::list;
    if(mode==Job::audio){
        request.directory=directory();
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
        if(voice()){startBatch(std::move(request),how);return;}
#endif
        if(how==RunMode::repeat && canRepeat()){
            soundRecord=journal.get(audio.file);
            soundRecord.favorite=soundRecord.removed=soundRecord.picked=false;
            soundRecord.version=journal.nextVersion(audio.file);
            soundRecord.apply(request);
            soundRequest=std::move(request);
            soundRemaining=1;
            pending.clear();
            queueSound();return;
        }
        request.text=text(item(Input));
        if(request.text.find_first_not_of(" \r\n\t")==std::string::npos){
            status("Describe the sound to generate.");SetFocus(item(Input));return;
        }
        if(request.text.size()>16000){status("Input exceeds 16000 UTF-8 bytes.");return;}
        request.percent=int(SendMessage(item(Range),TBM_GETPOS,0,0));
        int i=selection(Choice);
        {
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
        soundRemaining=std::clamp(selection(Candidates)+1,1,5);
        soundRecord={};
        soundRecord.batch=std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
        soundRecord.text=request.text;
        soundRecord.loop=request.loop;
        soundRecord.seconds=request.seconds.value_or(-1);
        soundRecord.percent=request.percent;
        soundRecord.polish=request.polish.has_value();
        if(soundRecord.polish)soundRecord.original=request.text;
        soundRequest=std::move(request);
        queueSound();return;
    }else{
        int i=selection(Choice);
        if(i>=0 && i<int(voices.size()))voiceId=voices[i].id;
    }
    queueJob(mode,std::move(request));
}
void Panel::queueJob(Job mode,eleven::Request request){
    auto run=mode==Job::audio?module.generate:module.voices;
    if(!run)return;
    cancelled=false;
    try{
        worker=std::async(std::launch::async,[this,run,r=std::move(request)]{
            return run(r,cancelled,eleven::send);
        });
    }catch(...){soundRequest={};soundRemaining=0;status("Could not start the ElevenLabs request.");refresh();return;}
    job=mode;
    status(mode==Job::audio?"Generating audio…":"Loading voices…");
    refresh();
}
void Panel::cancel(){
    cancelled=true;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())clearBatch();
#endif
    pending.clear();
    soundRequest={};soundRemaining=0;
    job=Job::idle;
    saveState();
    status("Stopped. A submitted request may still use credits.");
    refresh();
}
void Panel::poll(){
    if(job==Job::idle || worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    eleven::Result result;
    try{result=worker.get();}
    catch(...){result.error="ElevenLabs request failed.";}
    auto mode=job;job=Job::idle;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(mode==Job::batch || mode==Job::tagging){finishVoice(mode,result);return;}
#endif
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
    }else finishSound(result);
    refresh();
}
void Panel::action(int id){
    if(id==GenerateOptions){generationMenu();return;}
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice() && id>=Roles && id<=Tags){voiceAction(id);return;}
    if(voice() && id==Insert){
        if(job==Job::batch)return;
        if(destination>=3){
            audio.pause();
            std::vector<fs::path> active,picks;
            for(auto& row:rows){
                picks.push_back(row.selected);
                active.insert(active.end(),row.versions.begin(),row.versions.end());
            }
            status(dialogue::insertBatch(active,audio.file,destination,picks));
            refresh();
            return;
        }
    }
#endif
    if(id==Generate){if(job!=Job::idle)cancel();else start(Job::audio);}
    else if(id==More)more();
    else if(id==Refresh && voice())start(Job::list);
    else if(id==Play){
        if(audio.file.empty())return;
        if(job==Job::idle)status("");
        if(audio.playing)audio.pause();
        else if(!audio.play())status("Could not start REAPER preview.");
        refresh();
    }else if(id==Prev || id==Next)choose(index+(id==Next?-1:1));
    else if(id==History)historyMenu(false);
    else if(id==Folder){
        audio.pause();
        if(auto error=audio.file.empty()?browse(directory(),true):browse(audio.file,false))status(error);
        refresh();
    }else if(id==Arrow){
        menuOpen=insertMenu=true;
        invalidate(Arrow);
#ifdef _WIN32
        UpdateWindow(item(Arrow));
#endif
        std::vector<std::string> actions{"Insert on current track","Insert on new track","Add as take to selected items"};
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
        if(voice()){
            auto clip=eleven::script::identify(audio.file);
            if(!clip.batch.empty()){
                actions.push_back("Batch: sequence on selected track");
                actions.push_back("Batch: versions as takes");
                // Keep command IDs stable for both timed and untimed scripts.
                if(clip.start>=0)actions.push_back("Batch: takes at source times");
                actions.push_back("Insert selected versions in sequence");
                if(clip.start>=0)actions.push_back("Insert selected versions at source times");
            }
        }
#endif
        bool untimed=actions.size()==6;
        int i=popup(window,item(id),actions,untimed && destination==6?5:destination);
        if(untimed && i==5)i=6;
        menuOpen=insertMenu=false;
        if(window)invalidate(Arrow);
        if(window && i>=0 && i<int(std::size(targets))){destination=i;refresh();}
    }else if(id==Insert || id==Save){
        auto error=id==Insert?audio.insert(destination):audio.save(window);
        if(window && job==Job::idle)status(error?error:"");
    }
}

void fill(HDC dc,RECT r,int color){
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&r,brush);DeleteObject(brush);
}
std::string stamp(const fs::path& path){
    auto s=path.stem().u8string();
    if(s.size()<18 || s[11]!='-')return s;
    return s.substr(7,2)+"/"+s.substr(9,2)+"  "+s.substr(12,2)+":"+s.substr(14,2)+":"+s.substr(16,2);
}
void caption(HDC dc,const std::string& text,RECT rect,int ink,int align){
    SetTextColor(dc,ink);
    int flags=align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS;
#ifdef _WIN32
    DrawTextW(dc,audition::decode(text.c_str()).c_str(),-1,&rect,flags);
#else
    DrawText(dc,text.c_str(),-1,&rect,flags);
#endif
}
Panel::WaveLayout Panel::rowLayout(int file,int y,int width)const{
    int count=int(rows[file].versions.size());
    int slots=voice()?std::min(5,count):0;
    int button=dx(19);
    int split=y+std::min(dy(16),pitch/2);
    return {dx(20),width-dx(36),y,split,y+pitch,width-dx(4)-slots*button,button,slots};
}

bool Panel::rowAction(int x,int y,bool rightClick){
    int file=fileAt(y);
    if(file<0)return false;
    RECT r{};GetClientRect(item(Wave),&r);
    auto line=rowLayout(file,notice+((y-notice)/pitch)*pitch,r.right);
    if(y>=line.mid)return false;
    if(x<line.left && !rightClick){toggleFavorite(file);return true;}
    if(line.slots>0 && x>=line.versionLeft){
        int v=(x-line.versionLeft)/line.button;
        if(v>=line.slots)return true;
        if(v==line.slots-1 && int(rows[file].versions.size())>line.slots)versionMenu(file);
        else version(file,v,!rightClick);
        return !rightClick;
    }
    return false;
}

void Panel::paint(HDC dc,RECT r){
    int w=r.right,h=r.bottom,bg=colors::background(),ink=colors::foreground();
    if(w<1 || h<1)return;
    int paper=colors::mix(bg,colors::dark()?RGB(0,0,0):RGB(255,255,255),colors::dark()?23:68);
    fill(dc,r,paper);
    SetBkMode(dc,TRANSPARENT);
#ifdef _WIN32
    auto font=SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
#endif
    if(!message.empty() || files.empty()){
        std::string hint=message;
        if(hint.empty() && favoriteOnly)hint="No favorites. Click Favorites to show all history.";
        if(hint.empty()){
#ifdef __APPLE__
            hint="Cmd+Enter to generate";
#else
            hint="Ctrl+Enter to generate";
#endif
            hint+="  ·  Uses ElevenLabs credits";
        }
        caption(dc,hint,{dx(3),0,w-dx(3),notice?notice:h},colors::mix(ink,paper,15),DT_CENTER);
    }
    static ToolbarIcon icons[5];
    for(int i=0;i<int(visible.size());++i){
        int file=int(files.size())-1-first-i;
        auto line=rowLayout(file,notice+i*pitch,w);
        auto& entry=journal.get(files[file]);
        int top=line.top,bottom=line.bottom,mid=(line.mid+bottom)/2;
        int left=line.left,width=line.right-left;
        if(width<2)continue;
        bool selected=file==index,playing=selected && audio.playing;
        int face=selected?colors::mix(paper,colors::button(),33):paper;
        int color=selected?ink:colors::mix(ink,paper,14);
        int muted=colors::mix(ink,face,35);
        fill(dc,{0,top,w,bottom},face);
        if(i)fill(dc,{0,top,w,top+1},colors::mix(paper,ink,12));
        if(selected)fill(dc,{0,top,dx(2),bottom},colors::accent());
        int side=std::min(dx(9),bottom-line.mid-1);
        icons[playing?2:selected?1:0].draw(dc,{dx(2),line.mid,left,bottom},side,color,face,[playing](double x,double y){
            if(playing)return y>3 && y<17 && std::abs(std::abs(x-10)-4)<1.9;
            return x>4 && x<18 && std::abs(y-10)<(18-x)*.55;
        });
        bool star=entry.favorite;
        icons[star?4:3].draw(dc,{dx(2),top+dy(1),left,line.mid},side,star?colors::accent():muted,face,[star](double x,double y){
            x-=10;y=10-y;
            double a=std::abs(std::remainder(std::atan2(x,y),1.25663706144));
            double d=std::hypot(x,y)*(std::cos(a)+1.93*std::sin(a));
            return d<=9.8 && (star || d>6.4);
        });
        auto title=entry.text.empty()?stamp(files[file]):entry.text;
        for(auto& c:title)if(c=='\r' || c=='\n' || c=='\t')c=' ';
        if(voice() && entry.text.empty() && !entry.batch.empty())title="Cue "+std::to_string(entry.line)+"   ·   "+title;
        int end=line.versionLeft;
        if(!voice() && !entry.text.empty()){
            auto label="V"+std::to_string(entry.version)+"    "+stamp(files[file]);
            end-=dx(78);
            caption(dc,label,{end,top+dy(1),w-dx(5),line.mid},muted,DT_RIGHT);
        }
        caption(dc,title,{left,top+dy(1),end-dx(4),line.mid},color,DT_LEFT);
        for(int v=0;v<line.slots;++v){
            auto& versions=rows[file].versions;
            bool more=v+1==line.slots && int(versions.size())>line.slots;
            bool active=more?std::find(versions.begin()+v,versions.end(),files[file])!=versions.end():
                             versions[v]==files[file];
            int n=journal.get(versions[v]).version;
            auto label=more&&!active?"…":"V"+std::to_string(more?entry.version:n)+(more?"⁺":"");
            int x=line.versionLeft+v*line.button;
            RECT box{x,top+dy(2),x+line.button-dx(2),line.mid-dy(1)};
            if(active){
                fill(dc,box,colors::mix(face,colors::button(),85));
                fill(dc,{box.left,box.bottom-1,box.right,box.bottom},colors::accent());
            }
            caption(dc,label,box,active?colors::buttonText():muted,DT_CENTER);
        }
        auto wave=audio.peaks.find(visible[i]);
        auto duration=selected?audio.seconds:wave?wave->seconds:0.;
        caption(dc,duration>0?formatTime(duration):"…",{left+width,line.mid,w-dx(5),bottom},muted,DT_RIGHT);
        int pos=selected && audio.seconds>0?int(std::clamp(audio.position/audio.seconds,0.,1.)*(width-1)):0;
        fill(dc,{left,mid,left+width,mid+1},colors::mix(face,color,24));
        if(wave){
            int scale=std::max(1,(bottom-line.mid-dy(4))/2);
            int shade=colors::mix(face,ink,selected?70:52);
            for(int part=0;part<2;++part){
                if(!part && !pos)continue;
                auto brush=CreateSolidBrush(part?shade:ink);
                for(int x=part?pos:0;x<(part?width:pos);++x){
                    auto peak=requiem::peakRange(*wave,x,width);
                    RECT bar{left+x,mid-int(peak.high*scale),left+x+1,mid-int(peak.low*scale)+1};
                    FillRect(dc,&bar,brush);
                }
                DeleteObject(brush);
            }
        }
        if(selected)fill(dc,{left+pos,line.mid+dy(1),left+pos+1,bottom-dy(2)},ink);
    }
#ifdef _WIN32
    if(font)SelectObject(dc,font);
#endif
}
#ifdef _WIN32
void Panel::drawButton(HDC dc,RECT r,int id,bool pressed,bool focus){
    int bg=colors::background(),ink=colors::foreground(),face=bg;
    int saved=SaveDC(dc);
    SelectObject(dc,HFONT(SendMessage(window,WM_GETFONT,0,0)));
    SetBkMode(dc,TRANSPARENT);
    fill(dc,r,bg);
    if(id==Insert || id==Arrow || id==Generate || id==GenerateOptions){
        bool gen=id==Generate || id==GenerateOptions;
        bool open=gen?optionsOpen:insertMenu;
        ui::drawSplitButton(dc,r,gen?generateText.c_str():targets[destination],true,open,
                            id==Arrow || id==GenerateOptions,!IsWindowEnabled(item(id)),pressed);
        if(focus && !open){InflateRect(&r,-3,-3);DrawFocusRect(dc,&r);}
        RestoreDC(dc,saved);
        return;
    }
    if(pressed)fill(dc,r,face=colors::mix(bg,ink,12));
    if(!IsWindowEnabled(item(id)))ink=colors::mix(face,ink,44);
    if(id==More || id==History){
        RECT a=r;
        a.left=a.right-dx(13);
        ui::icons::draw(dc,a,id==More && expanded?ui::icons::up:ui::icons::down,ink,face);
        r.right=a.left;
    }
    if(id==Play || id==Prev || id==Next || id==Save || id==Folder){
        static ToolbarIcon icons[6];
        int glyph=id==Play?(audio.playing?1:0):id==Prev?2:id==Next?3:id==Folder?5:4;
        icons[glyph].draw(dc,r,std::min(dx(10),dy(10)),ink,face,[glyph](double x,double y){
            if(glyph==0)return x>4 && x<18 && std::abs(y-10)<(18-x)*.55;
            if(glyph==1)return y>3 && y<17 && std::abs(std::abs(x-10)-4)<1.9;
            if(glyph==2 || glyph==3){
                if(glyph==3)x=20-x;
                return std::abs(y-10)<6 && std::abs(x-6-std::abs(y-10))<1.2;
            }
            if(glyph==5){
                if(x<1 || x>19 || y<3 || y>17)return false;
                if(y<6)return x<=7+y-3 && (x<2.6 || y<4.6 || x>5+y-3);
                return x<2.6 || x>17.4 || y<7.6 || y>15.4;
            }
            if(x<2 || x>18 || y<2 || y>18 || x-y>12)return false;
            return x<3.6 || x>16.4 || y<3.6 || y>16.4 ||
                (x>5 && x<15 && ((y<8 && (x>13.5 || y>6.5)) ||
                (y>10 && (x<6.5 || x>13.5 || y<11.5))));
        });
    }else{
        wchar_t buf[64]{};GetWindowTextW(item(id),buf,64);
        SetTextColor(dc,ink);
        DrawTextW(dc,buf,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    }
    if(focus){InflateRect(&r,-2,-2);DrawFocusRect(dc,&r);}
    RestoreDC(dc,saved);
}
#endif
LRESULT Panel::mouse(HWND h,UINT msg,WPARAM w,LPARAM l){
#if defined(_WIN32) && defined(REQUIEM_ENABLE_AI_VOICE_GENERATION)
    if(voice() && h==item(Input)){
        if(msg==WM_CONTEXTMENU){voiceAction(Tags,true);return 0;}
        auto result=DefSubclassProc(h,msg,w,l);
        // Multiline edits do not send EN_CHANGE for an external WM_SETTEXT.
        if(msg==WM_SETTEXT && window && ready)updateScript();
        return result;
    }
#endif
    bool grip=h==item(Grip);
    int x=short(LOWORD(l)),y=short(HIWORD(l));
    POINT pt{x,y};
#ifndef _WIN32
    int id=int(GetWindowLong(h,GWL_ID));
    if(id==Insert || id==Arrow || id==Generate || id==GenerateOptions){
        bool gen=id==Generate || id==GenerateOptions;
        RECT r{};GetClientRect(h,&r);
        switch(msg){
            case WM_ERASEBKGND:return 1;
            case WM_PAINT:{
                PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);
                if(dc){
                    fill(dc,r,colors::background());
                    ui::drawSplitButton(dc,r,gen?generateText.c_str():targets[destination],true,
                                        gen?optionsOpen:insertMenu,id==Arrow || id==GenerateOptions,
                                        !IsWindowEnabled(h),GetCapture()==h);
                }
                EndPaint(h,&ps);
                return 0;
            }
            case WM_LBUTTONDOWN:SetCapture(h);invalidate(id);return 0;
            case WM_LBUTTONUP:
                if(GetCapture()==h){
                    ReleaseCapture();
                    if(x>=0 && y>=0 && x<r.right && y<r.bottom)action(id);
                }
                return 0;
            case WM_CAPTURECHANGED:invalidate(id);return 0;
            case WM_DESTROY:if(GetCapture()==h)ReleaseCapture();break;
        }
        return DefWindowProc(h,msg,w,l);
    }
#endif
    if(!grip){
#ifdef _WIN32
        if(msg==WM_NCHITTEST || msg==WM_NCLBUTTONDOWN)return DefWindowProcW(h,msg,w,l);
        if(msg==WM_PRINTCLIENT){
            RECT r{};GetClientRect(h,&r);paint(HDC(w),r);return 0;
        }
#endif
        if(msg==WM_MOUSEWHEEL){
            int delta=short(HIWORD(w));
            if(delta)viewport(first+(delta>0?-1:1));
            return 0;
        }
        if(msg==WM_VSCROLL){
            int top=first;
            switch(LOWORD(w)){
                case SB_LINEUP:--top;break;
                case SB_LINEDOWN:++top;break;
                case SB_PAGEUP:top-=page;break;
                case SB_PAGEDOWN:top+=page;break;
                case SB_TOP:top=0;break;
                case SB_BOTTOM:top=int(files.size());break;
                case SB_THUMBTRACK:case SB_THUMBPOSITION:{
                    top=HIWORD(w);
#ifdef _WIN32
                    SCROLLINFO si{sizeof(si),SIF_TRACKPOS};
                    if(GetScrollInfo(h,SB_VERT,&si))top=si.nTrackPos;
#endif
                    break;
                }
            }
            viewport(top);
            return 0;
        }
        if(msg==WM_RBUTTONUP){
            int i=fileAt(y);
            if(rowAction(x,y,true))return 0;
            if(i>=0)choose(i);
            historyMenu(true);return 0;
        }
    }
    switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);
            RECT r{};GetClientRect(h,&r);
            if(dc){
                if(grip)fill(dc,r,colors::background());
                else{
#ifdef _WIN32
                    auto buffer=CreateCompatibleDC(dc);
                    auto bitmap=CreateCompatibleBitmap(dc,r.right,r.bottom);
                    auto old=buffer && bitmap?SelectObject(buffer,bitmap):nullptr;
                    if(old){
                        paint(buffer,r);
                        BitBlt(dc,0,0,r.right,r.bottom,buffer,0,0,SRCCOPY);
                        SelectObject(buffer,old);
                    }else paint(dc,r);
                    if(bitmap)DeleteObject(bitmap);
                    if(buffer)DeleteDC(buffer);
#else
                    paint(dc,r);
#endif
                }
            }
            EndPaint(h,&ps);return 0;
        }
        case WM_SETCURSOR:
#ifdef _WIN32
            if(LOWORD(l)!=HTCLIENT)break;
#endif
            SetCursor(LoadCursor(nullptr,grip?IDC_SIZENS:IDC_HAND));return TRUE;
        case WM_LBUTTONDBLCLK:
            if(grip){inputHeight=dy(18);layout();}
            else if(fileAt(y)>=0 && x>=dx(19)){choose(fileAt(y));action(Play);}
            return 0;
        case WM_LBUTTONDOWN:
            if(!grip){
                int i=fileAt(y);
                if(i<0 || rowAction(x,y,false))return 0;
                choose(i);
                if(audio.file.empty())return 0;
                SetFocus(item(Play));
                if(x<dx(20)){action(Play);return 0;}
            }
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
                    inputHeight=std::clamp(oldHeight+delta,dy(18),std::max(dy(18),int(r.bottom)-dy(88+extraUnits())));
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
                    if(index>=0 && fileAt(y)==index){
                        auto row=rowLayout(index,notice+((y-notice)/pitch)*pitch,r.right);
                        if(y>=row.mid && x>=row.left && x<=row.right)
                            audio.seek(double(x-row.left)/std::max(1,row.right-row.left));
                    }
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
#if !defined(_WIN32) && defined(REQUIEM_ENABLE_AI_VOICE_GENERATION)
        case WM_CONTEXTMENU:
            if(voice() && HWND(w)==item(Input)){voiceAction(Tags,true);return TRUE;}
            break;
#endif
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
            if(l && w>=More && w<=GenerateOptions){
                auto b=reinterpret_cast<DRAWITEMSTRUCT*>(l);
                drawButton(b->hDC,b->rcItem,int(w),(b->itemState&ODS_SELECTED)!=0,
                           (b->itemState&ODS_FOCUS) && !(b->itemState&ODS_NOFOCUSRECT));
                return TRUE;
            }
            break;
#endif
        case WM_TIMER:
            if(w==1){
                if(menuOpen || GetCapture()==item(Wave))return TRUE;
                pollHistory();
                poll();
                if(audio.tick()){
                    invalidate(Wave);
                    label(Time,formatTime(audio.position)+" / "+formatTime(audio.seconds));
                }
                if(wasPlaying!=audio.playing)refresh();
            }else if(w==2)theme(false);
#ifdef _WIN32
            else if(w==3){
                KillTimer(window,3);
                SetWindowTheme(item(Wave),colors::dark()?L"DarkMode_Explorer":L"Explorer",nullptr);
                layout();
            }
#endif
            return TRUE;
        case WM_HSCROLL:
            updatePercent();
            return TRUE;
        case WM_COMMAND:{
            int id=LOWORD(w);
            if(id==IDCANCEL){DestroyWindow(window);return TRUE;}
            if(id==Range){updatePercent();return TRUE;}
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
            if(voice() && ready && ((id==Input && HIWORD(w)==EN_CHANGE) ||
                ((id==Model || id==Grouping || id==Versions) && HIWORD(w)==CBN_SELCHANGE))){
                updateScript();
                return TRUE;
            }
#endif
            if(id==Candidates && HIWORD(w)==CBN_SELCHANGE){labelGenerate();return TRUE;}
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
            cancelled=true;job=Job::idle;pending.clear();soundRequest={};soundRemaining=0;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
            if(voice())clearBatch();
#endif
            ui::topmostButton(window,false);
            scroll.detach();
            visible.clear();files.clear();rows.clear();catalog.clear();journal={};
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
    if((id==Choice || id==Speed || id==Model || id==Grouping || id==Versions || id==Candidates) && SendMessage(focus,CB_GETDROPPEDSTATE,0,0))return -1;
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
    if(key==VK_DOWN && (id==Generate || id==GenerateOptions)){p.action(GenerateOptions);return 1;}
    if(key==VK_DOWN && (id==Insert || id==Arrow)){p.action(Arrow);return 1;}
    if(id==Input || id==Custom){
#ifdef __APPLE__
        return -10;
#else
        return -1;
#endif
    }
    if((id==Play || id==Prev || id==Next || id==History) && !p.files.empty()){
        bool navigate=true;
        int i=p.index;
        if((key==VK_LEFT || key==VK_RIGHT) && i>=0 && p.rows[i].versions.size()>1){
            auto& list=p.rows[i].versions;
            int v=int(std::find(list.begin(),list.end(),p.files[i])-list.begin());
            p.version(i,(v+(key==VK_RIGHT?1:-1)+int(list.size()))%int(list.size()));
            return 1;
        }
        switch(key){
            case VK_UP:++i;break;
            case VK_DOWN:--i;break;
            case VK_PRIOR:i+=p.page;break;
            case VK_NEXT:i-=p.page;break;
            case VK_HOME:i=int(p.files.size())-1;break;
            case VK_END:i=0;break;
            default:navigate=false;break;
        }
        if(navigate){p.choose(std::clamp(i,0,int(p.files.size())-1));return 1;}
    }
    if(id>=Roles && id<=Tags && (key==VK_RETURN || key==VK_SPACE)){p.action(id);return 1;}
    if(key==VK_SPACE && (id==GenerateOptions || id==Generate || id==Arrow || id==Insert ||
                         id==More || id==History || id==Save || id==Folder)){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        p.action(id);return 1;
    }
    if(key==VK_SPACE && id!=Loop && id!=Polish){
#ifdef _WIN32
        if(msg->lParam&(1<<30))return 1;
#endif
        p.action(Play);return 1;
    }
    if(key==VK_RETURN && (id==More || id==Generate || id==GenerateOptions || id==Refresh || (id>=Play && id<=Folder))){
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
    if(p.scanner.valid()){p.scanner.wait();p.scanner={};}
    if(p.worker.valid()){p.worker.wait();p.worker={};}
}
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
template struct Tool<eleven::sound>;
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
template struct Tool<eleven::voice>;
#endif
}
