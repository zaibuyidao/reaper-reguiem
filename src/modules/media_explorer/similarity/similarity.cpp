#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "search_translation.hpp"
#include "sidebar.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include "rows.hpp"
#include "artwork_registry.hpp"
#include <chrono>
#include <cmath>
#include <fstream>

namespace media::similarity {
namespace {
using Clock=std::chrono::steady_clock;
requiem::RowResolver* rows{};
fs::path resource,config;
void* (*get)(const char*);
void (*save)(const char*,const char*,const char*,bool);
std::string python;
preview_register_t preview{};
// The audio source outlives the active tab's reference list. The card index
// is only meaningful while the matching list is on screen.
Reference playingRef;
bool bindPreview{};
double (*sliderToDb)(double){};
double previewGain(){
    // The native fader works even before the Explorer has loaded a file.
    // Read it on the UI thread, outside the audio callback's lock.
    auto fader=GetDlgItem(pane.owner,1045);
    if(!fader || !sliderToDb)return 0;
    const double db=sliderToDb(double(SendMessage(fader,TBM_GETPOS,0,0)));
    return db<=-150. ? 0. : std::pow(10.,db/20.);
}
double syncPreview(){
    const double gain=previewGain();
#ifdef _WIN32
    EnterCriticalSection(&preview.cs);
#else
    pthread_mutex_lock(&preview.mutex);
#endif
    preview.volume=gain;
    const double position=preview.curpos;
#ifdef _WIN32
    LeaveCriticalSection(&preview.cs);
#else
    pthread_mutex_unlock(&preview.mutex);
#endif
    return position;
}
bool setupRunning{},discard{},cancelledBySwitch{};
std::string pending,request;
std::wstring launchLocation;
Clock::time_point nextPoll;
int ask(std::string text,int style=MB_OK){
#ifdef _WIN32
    return MessageBoxW(pane.owner,audition::decode(text.c_str()).c_str(),L"Similarity",style);
#else
    return MessageBox(pane.owner,text.c_str(),"Similarity",style);
#endif
}
void open(const std::string& path){
#ifdef _WIN32
    ShellExecuteW(pane.owner,L"open",audition::decode(path.c_str()).c_str(),nullptr,nullptr,SW_SHOWNORMAL);
#else
    ShellExecute(pane.owner,"open",path.c_str(),nullptr,nullptr,0);
#endif
}
bool menuItem(HMENU menu,const std::string& name,UINT_PTR id,unsigned flags=MF_STRING){
#ifdef _WIN32
    return AppendMenuW(menu,flags,id,audition::decode(name.c_str()).c_str())!=0;
#else
    int n=GetMenuItemCount(menu);
    InsertMenu(menu,n,MF_BYPOSITION|flags,id,name.c_str());
    return GetMenuItemCount(menu)>n;
#endif
}
const covers::Registry& shortcuts(){
    static covers::Registry saved;
    if(saved.ini!=config || !saved.unchanged()){
        covers::Registry next;
        if(next.readForIndex(config,resource))saved=std::move(next);
    }
    return saved;
}
std::vector<fs::path> databases(){
    auto files=shortcuts().databases;
    auto db=results::currentDatabase();
    if(!db.empty() && std::find(files.begin(),files.end(),db)==files.end())files.push_back(db);
    return files;
}
void cancel(){
    pane.reweightAt={};
    pending.clear();
    discard=true;
    if(pane.worker.busy){
        pane.worker.cancel();
        pane.message="Cancelling…";
    }
}
constexpr auto pythonRequirement="Requires 64-bit Python 3.10, 3.11 or 3.12.";
void downloadPython(){
#ifdef _WIN32
    open("https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe");
#elif defined(__APPLE__)
    open("https://www.python.org/ftp/python/3.12.10/python-3.12.10-macos11.pkg");
#else
    open("https://www.python.org/downloads/release/python-31210/");
#endif
}
std::string setupPython(){
    return python.empty()?pane.worker.detect():python;
}
std::string configured(){
    std::error_code ec;
    if(fs::exists(pane.worker.managed(),ec))return pane.worker.managed().u8string();
    return setupPython();
}
// Probe the installer interpreter on demand without blocking the UI or
// interrupting an active search in the private environment.
struct PythonCheck {
    Worker probe;
    std::string path,description,candidate;
    bool selecting{},automatic{};
    void begin(std::string exe,bool select,bool detect=false){
        if(probe.busy)return;
        candidate=std::move(exe);
        selecting=select;
        automatic=detect;
        probe.root=pane.worker.root;
        if(!candidate.empty() && probe.start("version",candidate))return;
        finish(candidate.empty()?"Python not found":"Cannot start Python");
    }
    void finish(const std::string& result){
        bool valid=result.find("version\t")==0;
        auto label=result.substr(result.find('\t')+1);
        if(selecting){
            if(!valid){
                ask(label+"\n\n"+pythonRequirement+"\nUse Download Python 3.12 in Setup.");
                return;
            }
            python=automatic?"":candidate;
            if(save)save("Requiem","SimilarityPython",python.c_str(),true);
            pane.message=label;
            pane.redraw();
        }
        path=candidate;
        description=label;
        if(!selecting && pane.window && IsWindowVisible(pane.window))pane.setupMenu();
    }
    void poll(){
        std::string result;
        if(!probe.poll(result))return;
        probe.stop();
        finish(result);
    }
} pythonCheck;
void start(std::string text){
    if(pane.worker.busy){
        // A query cancelled by a tab switch no longer owns the next request.
        if(cancelledBySwitch)launchLocation=rows->location();
        else if(!setupRunning && (request.find("query")==0 || request.find("indexed")==0 || request.find("confirmed")==0))cancel();
        pending=std::move(text);
        return;
    }
    bool textSetup=text.find("setup_text\t")==0;
    bool setup=textSetup || text.find("setup\t")==0;
    auto exe=setup && !textSetup?setupPython():configured();
    if(exe.empty()){
        pending.clear();
        pane.message="Choose Python in Setup";
        if(ask(std::string(pythonRequirement)+"\n\nDownload Python 3.12 (64-bit) from python.org?\nAfter installation, select Setup > Auto-detect Python.",MB_YESNO)==IDYES)
            downloadPython();
        pane.redraw();
        return;
    }
    if(pane.worker.start(text,exe)){
        request=std::move(text);
        launchLocation=rows->location();
        setupRunning=setup;
        discard=false;
        pane.message=textSetup?"Preparing text search…":setup?"Preparing CLAP…":"Checking index…";
    }else{pending.clear();pane.message=pane.worker.error;}
    pane.redraw();
}
void install(bool textOnly=false){
    if(pane.worker.busy)return;
    if(textOnly){
        if(ask("Enable English text search?\n\nThis installs text components in Requiem’s private environment and uses about 500 MB for local model data. Your existing audio index will be reused. Searches run offline.",MB_YESNO)==IDYES)
            start("setup_text\t0\t0\tany\n");
        else{
            pending.clear();
            pane.message="Text search setup required";
            pane.redraw();
        }
        return;
    }
    if(ask(std::string(pythonRequirement)+"\n\nInstall or repair CLAP in Requiem’s private Python environment?\n\nThis downloads audio and text components and a 1.86 GB model. Allow several GB of free space. Your audio stays on this computer.\n\n"+pane.worker.root.u8string(),MB_YESNO)!=IDYES){
        pending.clear();
        pane.message="CLAP setup required";
        return;
    }
    pane.worker.stop();
    start(std::string("setup\t")+(pane.gpu?"1":"0")+"\t0\tany\n");
}
void index(const std::string& op,const std::string& scope){
    const bool query=op=="query" || op=="indexed";
    const bool byText=query && !pane.combine && !pane.prompt.empty();
    std::string text=op+"\t"+(pane.gpu?"1":"0")+"\t"+std::to_string(pane.limit)+"\t"+(byText?"text":pane.matchAll?"all":"any")+"\n";
    std::vector<fs::path> files;
    if(scope=="*")files=databases();
    else{
        auto db=scope.empty()?results::currentDatabase():fs::u8path(scope);
        if(!db.empty())files.push_back(db);
    }
    if(files.empty()){
        pane.message="Choose a database";
        pane.redraw();
        if(op=="query" && pane.window && IsWindowVisible(pane.window)){
            if(databases().empty())ask("Open a Media Explorer database to search for similar sounds.");
            else chooseDatabase();
        }
        return;
    }
    const auto& list=shortcuts();
    for(auto& file:files){
        auto label=list.title(file);
        std::replace(label.begin(),label.end(),'\t',' ');
        text+="D\t"+file.u8string()+"\t"+label+"\n";
    }
    if(query && !pane.prompt.empty())text+="T\t"+pane.prompt+"\n";
    if(query && !byText){
        if(pane.combine)text+="W\t"+std::to_string(pane.textWeight)+"\n";
        for(auto& ref:pane.refs)if(ref.selected)
            text+="R\t"+silence::utf8(ref.file)+"\t"+std::to_string(ref.start)+"\t"+std::to_string(ref.end)+"\n";
    }
    start(std::move(text));
}
}

void Panel::search(){
    translate::cancel(translate::Field::similarity);
    reweightAt={};
    if(combine ? prompt.empty() || !selected() : prompt.empty() && !selected()){
        closeResults();
        return;
    }
    index(scope=="*"?"indexed":"query",scope);
}
void Panel::stopPlayback(){
    if(!preview.src)return;
    auto stop=(int(*)(preview_register_t*))get("StopPreview");
    if(!paused && stop)stop(&preview);
    delete preview.src;
    preview.src=nullptr;
    playingRef={};
    bindPreview=false;
    playing=-1;
    paused=false;
    elapsed=duration=0;
    redraw();
}
void Panel::togglePlayback(int i,std::optional<double> seek){
    if(i<0 || i>=int(refs.size()))return;
    auto stop=(int(*)(preview_register_t*))get("StopPreview");
    auto start=(int(*)(preview_register_t*))get("PlayPreview");
    auto create=(PCM_source*(*)(const char*,bool))get("PCM_Source_CreateFromFileEx");
    if(!stop || !start || !create)return;
    auto& ref=refs[i];
    if(i==playing && !paused){
        if(!seek)elapsed=std::clamp(syncPreview()-ref.start,0.,duration);
        stop(&preview);
        paused=true;
        if(!seek){
            if(elapsed>=duration)stopPlayback();
            else redrawTransport();
            return;
        }
    }
    if(i!=playing){
        stopPlayback();
        preview.src=create(silence::utf8(ref.file).c_str(),false);
        if(!preview.src)return;
        playingRef=ref;
        double end=preview.src->GetLength();
        if(ref.end>ref.start)end=std::min(ref.end,end);
        duration=end-ref.start;
        playing=i;
        paused=true;
    }
    if(seek)elapsed=*seek*duration;
    preview.curpos=ref.start+elapsed;
    preview.volume=previewGain();
    if(duration<=elapsed || !start(&preview)){stopPlayback();return;}
    paused=false;
    redrawTransport();
}
void closeResults(){
    pane.reweightAt={};
    if(!setupRunning && (request.find("query")==0 || request.find("indexed")==0 || request.find("confirmed")==0))cancel();
    else pending.clear();
    results::close();
    if(!pane.worker.busy)pane.message.clear();
    pane.redraw();
}
void init(reaper_plugin_info_t* info,const char* path,requiem::RowResolver& resolver){
    get=info->GetFunc;
    sliderToDb=reinterpret_cast<decltype(sliderToDb)>(get("SLIDER2DB"));
    rows=&resolver;
    theme=(decltype(theme))get("GetThemeColor");
    resource=fs::u8path(path).make_preferred();
    pane.worker.root=resource/"Requiem"/"Data"/"Similarity";
    auto ini=(const char*(*)())get("get_ini_file");
    config=ini && ini()?fs::u8path(ini()):resource/"reaper.ini";
    auto read=(const char*(*)(const char*,const char*))get("GetExtState");
    save=(decltype(save))get("SetExtState");
    if(read && save){
        if(auto s=read("Requiem","SimilarityPython"))python=s;
        if(auto s=read("Requiem","SimilarityGPU"))pane.gpu=atoi(s)!=0;
        if(auto s=read("Requiem","SimilarityLimit"))for(int n:{50,100,200,500})if(atoi(s)==n)pane.limit=n;
    }
    results::init(resolver,resource,config);
    pane.peaks.init(get);
#ifdef _WIN32
    InitializeCriticalSection(&preview.cs);
#else
    pthread_mutex_init(&preview.mutex,nullptr);
#endif
}
void update(HWND explorer){
    pane.owner=explorer;
    if constexpr(translate::available)checkTranslation();
    if(bindPreview && pane.window && IsWindowVisible(pane.window)){
        bindPreview=false;
        for(int i=0;i<int(pane.refs.size());++i){
            auto& ref=pane.refs[i];
            if(ref.file==playingRef.file && ref.start==playingRef.start && ref.end==playingRef.end){
                pane.playing=i;
                pane.redrawTransport();
                break;
            }
        }
    }
    if(preview.src && !pane.paused){
        const double elapsed=syncPreview()-playingRef.start;
        if(elapsed>=pane.duration)pane.stopPlayback();
        else if(elapsed>=pane.elapsed+.02){
            pane.elapsed=elapsed;
            if(pane.playing>=0)pane.redrawTransport();
        }
    }
    if(results::switching())return;
    if(Clock::now()<nextPoll)return;
    nextPoll=Clock::now()+std::chrono::milliseconds(100);
    results::update();
    // Keep slider feedback immediate, but avoid a database scan per pixel.
    if(!pane.worker.busy && pane.reweightAt!=Clock::time_point{} && Clock::now()>=pane.reweightAt){
        pane.reweightAt={};
        if(pane.combine && results::active())pane.search();
    }
    pane.tick();
    pythonCheck.poll();
    if(!pane.worker.busy)return;
    std::string result;
    if(!pane.worker.poll(result)){
        if(!result.empty() && pane.message!=result && !discard){pane.message=result;pane.redraw();}
        return;
    }
    if(setupRunning)pane.worker.stop();
    setupRunning=false;
    auto tab=result.find('\t');
    if(!cancelledBySwitch)pane.message=result.substr(tab+1);
    cancelledBySwitch=false;
    if(!discard && (result=="setup" || result=="setup_text")){
        pane.worker.stop();
        if(rows->location()!=launchLocation){pane.message.clear();pane.redraw();return;}
        pending=request;
        install(result=="setup_text");
    }else if(!discard && result=="confirm"){
        pane.message="Index required";
        if(rows->location()==launchLocation && ask("Build a local similarity index for this database?\n\nThe first scan may take a long time. You can continue browsing, cancel and resume later.",MB_YESNO)==IDYES)
            start("confirmed"+request.substr(request.find('\t')));
    }else if(!discard && result.find("results\t")==0 && launchLocation==rows->location()){
        results::display();
    }else if(!discard && result.find("error\t")==0){
        pending.clear();
        if(pane.window && IsWindowVisible(pane.window))ask(pane.message+"\n\nSee Setup > Open log for details.");
    }
    if(!pane.worker.busy && !pending.empty()){
        auto next=std::move(pending);
        pending.clear();
        if(launchLocation==rows->location())start(next);
    }
    pane.redraw();
}
void capture(State& state,std::wstring& location,std::wstring& address){
    static_cast<SearchState&>(state)=static_cast<const SearchState&>(pane);
    state.draft=draftText();
    state.result=results::capture(location,address);
}
void suspend(){
    translate::cancel(translate::Field::similarity);
    pythonCheck.probe.stop();
    pane.playing=-1;
    pane.wavePressed=false;
    pane.reweightAt={};
    pending.clear();
    if(pane.worker.busy && !setupRunning && (request.find("query")==0 ||
       request.find("indexed")==0 || request.find("confirmed")==0)){
        cancel();
        cancelledBySwitch=true;
    }
    results::suspend();
    pane.message.clear();
}
bool restore(const State& state,const std::wstring& location,const std::wstring& address){
    static_cast<SearchState&>(pane)=state;
    bindPreview=preview.src!=nullptr;
    bool displayed=results::restore(state.result,location,address);
    if(displayed)pane.message=std::to_string(state.result->scores.size())+" matches";
    restoreControls(state.draft);
    return displayed;
}
void finishSwitch(){results::finishSwitch();}
void releaseTabs(){
    pane.restoredDraft.reset();
    results::releaseTabs();
}
void detach(){
    translate::cancel(translate::Field::similarity);
    pythonCheck.probe.stop();
    pane.window=nullptr;
    pane.stopPlayback();
    pane.peaks.setVisible({});
    closeResults();
    pane.owner=nullptr;
}
void shutdown(){
    results::shutdown();
    pane.worker.stop();
    pane.peaks.shutdown();
#ifdef _WIN32
    DeleteCriticalSection(&preview.cs);
#else
    pthread_mutex_destroy(&preview.mutex);
#endif
}

bool owns(unsigned id){return id>=settings && id<=cancelJob;}
HMENU submenu(HMENU root){
    if(root)for(int i=0;i<GetMenuItemCount(root);++i){
        auto child=GetSubMenu(root,i);
        if(child && GetMenuItemID(child,0)==settings)return child;
    }
    return nullptr;
}
bool append(HMENU root){
    auto menu=CreatePopupMenu();
    if(!menu)return false;
    menuItem(menu,"Set up similarity search...",settings);
    menuItem(menu,"Update index for current database...",updateCurrent);
    menuItem(menu,"Update index for all databases...",updateAll);
    menuItem(menu,"Rebuild index for all databases...",rebuildAll);
    menuItem(menu,"Cancel current task",cancelJob);
    return menuItem(root,"Similarity",UINT_PTR(menu),MF_POPUP);
}
bool command(HWND explorer,unsigned id){
    if(!owns(id))return false;
    pane.owner=explorer;
    sidebar::showSimilarity();
    if(id==cancelJob){cancel();return true;}
    if(id==settings){pane.setupMenu();return true;}
    if(!pane.worker.busy){
        const char* prompt=id==rebuildAll?"Recompute every audio embedding in all databases? This may take a long time.":
            "Index new and changed audio in the selected databases? You can cancel and resume later.";
        if(ask(prompt,MB_YESNO)==IDYES)index(id==rebuildAll?"rebuild":"update",id==updateCurrent?"":"*");
    }
    return true;
}
Scopes databaseChoices(){
    Scopes choices{{"","Current database"},{"*","All indexed databases"}};
    auto files=databases();
    const auto& list=shortcuts();
    for(auto& file:files)choices.emplace_back(file.u8string(),list.title(file));
    return choices;
}
void Panel::setLimit(int value){
    limit=value;
    if(save)save("Requiem","SimilarityLimit",std::to_string(limit).c_str(),true);
}
void Panel::setupMenu(){
    auto exe=setupPython();
    if(!exe.empty() && exe!=pythonCheck.path){
        pythonCheck.begin(exe,false);
        return;
    }
    auto menu=CreatePopupMenu();
    auto check=[](bool v){return v?MF_CHECKED:MF_STRING;};
    std::ifstream ready(worker.root/"ready");
    std::string profile;
    std::getline(ready,profile);
    menuItem(menu,profile.empty()?"Local CLAP setup":"CLAP installed · "+profile,0,MF_GRAYED);
    menuItem(menu,pythonRequirement,0,MF_GRAYED);
    menuItem(menu,exe.empty()?"Python not found":pythonCheck.description,0,MF_GRAYED);
    if(!exe.empty())menuItem(menu,exe,0,MF_GRAYED);
    menuItem(menu,"Auto-detect Python",1);
    menuItem(menu,"Choose Python...",2);
    menuItem(menu,"Download Python 3.12 (64-bit)...",3);
    menuItem(menu,"",0,MF_SEPARATOR);
    menuItem(menu,"CPU (recommended)",4,check(!gpu));
    menuItem(menu,"GPU acceleration",5,check(gpu));
    menuItem(menu,"",0,MF_SEPARATOR);
    menuItem(menu,"Install or repair CLAP...",6,worker.busy?MF_GRAYED:MF_STRING);
    menuItem(menu,"Open log",7);
    menuItem(menu,"Open data folder",8);
    menuItem(menu,"",0,MF_SEPARATOR);
    menuItem(menu,"Update current index...",updateCurrent);
    menuItem(menu,"Update all indexes...",updateAll);
    menuItem(menu,"Rebuild all indexes...",rebuildAll);
    POINT pt{};GetCursorPos(&pt);
    int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pt.x,pt.y,0,owner,nullptr);
    DestroyMenu(menu);
    if(!id)return;
    if(owns(id)){command(owner,id);return;}
    if(id==1)pythonCheck.begin(worker.detect(),true,true);
    else if(id==2){
        auto paths=choose(true);
        if(!paths.empty())pythonCheck.begin(paths.front(),true);
    }else if(id==3)downloadPython();
    else if(id==4 || id==5){
        if(worker.busy)return;
        gpu=id==5;
        worker.stop();
        if(save)save("Requiem","SimilarityGPU",gpu?"1":"0",true);
        if(gpu && ask("Install GPU support now? If no compatible GPU is available, search will use the CPU.",MB_YESNO)==IDYES)install();
    }else if(id==6)install();
    else{
        std::error_code ec;
        fs::create_directories(worker.root,ec);
        auto path=id==7?worker.root/"similarity.log":worker.root;
        if(fs::exists(path,ec))open(path.u8string());
        else ask("No log yet. Start setup or a search first.");
    }
    redraw();
}
}
