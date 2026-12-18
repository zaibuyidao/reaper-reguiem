#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#endif
#include "script_host.hpp"
#include "audio.hpp"
#include "preview_io.hpp"
#include <fstream>
#include <memory>
#include <tuple>
#include <set>

namespace media::generation::dialogue {
Import loadFile(HWND parent){
    fs::path path;
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768);
    OPENFILENAMEW picker{};
    picker.lStructSize=sizeof(picker);
    picker.hwndOwner=parent;
    picker.lpstrFile=buffer.data();
    picker.nMaxFile=DWORD(buffer.size());
    picker.lpstrTitle=L"Import voice script";
    picker.lpstrFilter=L"Voice scripts (UTF-8)\0*.txt;*.csv;*.srt\0";
    picker.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetOpenFileNameW(&picker))return {};
    path=buffer.data();
#else
    (void)parent;
    auto file=BrowseForFiles("Import voice script",nullptr,nullptr,false,"Voice scripts\0*.txt;*.csv;*.srt\0");
    if(!file)return {};
    path=fs::u8path(file);
    free(file);
#endif
    std::ifstream in(path,std::ios::binary);
    if(!in)return {{},"Cannot read the voice script."};
    string data(maxScriptBytes+1,'\0');
    in.read(data.data(),std::streamsize(data.size()));
    if(in.bad())return {{},"Error reading the voice script."};
    data.resize(size_t(in.gcount()));
    return parseFile(std::move(data),path.extension().u8string());
}

Import selectedRegions(){
    auto count=api<int(*)(ReaProject*)>("GetNumRegionsOrMarkers");
    auto get=api<void*(*)(ReaProject*,int,const char*)>("GetRegionOrMarker");
    auto value=api<double(*)(ReaProject*,void*,const char*)>("GetRegionOrMarkerInfo_Value");
    auto name=api<bool(*)(ReaProject*,void*,const char*,char*,bool)>("GetSetRegionOrMarkerInfo_String");
    if(!count || !get || !value || !name)return {{},"This REAPER version cannot read selected regions."};
    std::vector<std::pair<double,string>> rows;
    std::vector<char> buf(maxScriptBytes+1);
    for(int i=0,n=count(nullptr);i<n;++i){
        auto r=get(nullptr,i,"");
        if(!r || !value(nullptr,r,"B_ISREGION") || !value(nullptr,r,"B_UISEL"))continue;
        buf.front()=0;
        if(!name(nullptr,r,"P_NAME",buf.data(),false))return {{},"Cannot read a selected region name."};
        string line=buf.data();
        for(auto& c:line)if(c=='\n'||c=='\r')c=' ';
        if(line.find_first_not_of(" \t")==line.npos)return {{},"Name all selected regions before importing."};
        rows.emplace_back(value(nullptr,r,"D_STARTPOS"),std::move(line));
    }
    if(rows.empty())return {{},"Select one or more named regions in REAPER first."};
    std::stable_sort(rows.begin(),rows.end(),[](auto& a,auto& b){return a.first<b.first;});
    Import result;
    for(auto& row:rows){
        if(row.first<0)return {{},"Negative region starts are not supported."};
        if(!result.text.empty())result.text+='\n';
        result.text+=timestamp(row.first)+" "+row.second;
        if(result.text.size()>maxScriptBytes)return {{},"Select fewer regions (script exceeds 1 MB)."};
    }
    result.timed=true;
    return result;
}

namespace {
void append(HMENU menu,const string& title,UINT_PTR id,int flags=MF_STRING){
    string escaped;
    for(char c:title){escaped+=c;if(c=='&')escaped+='&';}
#ifdef _WIN32
    AppendMenuW(menu,flags,id,audition::decode(escaped.c_str()).c_str());
#else
    InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|flags,id,escaped.c_str());
#endif
}
int choose(HWND parent,HWND anchor,HMENU menu){
    POINT point{};
    if(anchor){
        RECT rect{};GetWindowRect(anchor,&rect);
        point={rect.left,rect.bottom+2};
    }else GetCursorPos(&point);
    int result=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,parent,nullptr);
    DestroyMenu(menu);
    return result;
}
}
int tagMenu(HWND parent,HWND anchor){
    auto menu=CreatePopupMenu();
    if(!menu)return 0;
    append(menu,"AI auto-tag script",100);
    int i=0;
    for(auto category:{"Emotion","Delivery","Reaction"}){
        int end=i==0?7:i==7?12:int(std::size(tags));
        auto sub=CreatePopupMenu();
        for(;i<end;++i)append(sub,"["+string(tags[i])+"]",i+1);
        append(menu,category,UINT_PTR(sub),MF_POPUP);
    }
#ifdef _WIN32
    if(!anchor){
        auto input=GetDlgItem(parent,1600);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        append(menu,"Undo",WM_UNDO,SendMessage(input,EM_CANUNDO,0,0)?0:MF_GRAYED);
        append(menu,"Cut",WM_CUT);
        append(menu,"Copy",WM_COPY);
        append(menu,"Paste",WM_PASTE);
        append(menu,"Select all",101);
    }
#endif
    return choose(parent,anchor,menu);
}
int castMenu(HWND parent,HWND anchor,const std::vector<string>& roles,const std::vector<eleven::Voice>& voices,Cast& cast){
    auto menu=CreatePopupMenu();
    if(!menu)return 0;
    for(size_t i=0;i<roles.size();++i){
        auto it=cast.find(roles[i]);
        string label="Default voice";
        if(it!=cast.end()){
            label="Unavailable";
            for(auto& v:voices)if(v.id==it->second)label=v.name;
        }
        append(menu,roles[i]+"    "+label,i+1);
    }
    int role=choose(parent,anchor,menu)-1;
    if(role<0 || role>=int(roles.size()) || !IsWindow(parent))return 0;
    menu=CreatePopupMenu();
    if(!menu)return 0;
    auto it=cast.find(roles[role]);
    append(menu,"Default voice",1,it==cast.end()?MF_CHECKED:0);
    for(size_t i=0;i<voices.size();++i)
        append(menu,voices[i].name,i+2,it!=cast.end() && voices[i].id==it->second?MF_CHECKED:0);
    int id=choose(parent,anchor,menu);
    if(id==1)cast.erase(roles[role]);
    else if(id>=2 && id<=int(voices.size())+1)cast[roles[role]]=voices[id-2].id;
    return id;
}

// Place all versions in order, one item per cue with takes, or takes at source times.
// Prepare sources first. Only new items are touched, inside a single undo block.
string insertBatch(const std::vector<fs::path>& history,const fs::path& selected,int mode,
                   const std::vector<fs::path>& chosen){
    std::set<fs::path> picks(chosen.begin(),chosen.end());
    bool timed=mode==5 || mode==7;
    auto group=identify(selected);
    if(group.batch.empty())return "Select a generated batch first.";
    std::vector<Clip> clips;
    for(auto& file:history){
        if(mode>=6 && !picks.count(file))continue;
        auto clip=identify(file);
        if(clip.batch==group.batch && file.parent_path()==selected.parent_path())clips.push_back(std::move(clip));
    }
    if(clips.empty())return "No batch audio available.";
    std::sort(clips.begin(),clips.end(),[](auto& a,auto& b){
        return std::tie(a.line,a.version)<std::tie(b.line,b.version);
    });
    auto track=api<MediaTrack*(*)(ReaProject*,int)>("GetSelectedTrack");
    auto add=api<MediaItem*(*)(MediaTrack*)>("AddMediaItemToTrack");
    auto take=api<MediaItem_Take*(*)(MediaItem*)>("AddTakeToMediaItem");
    auto source=api<PCM_source*(*)(const char*,bool)>("PCM_Source_CreateFromFileEx");
    auto release=api<void(*)(PCM_source*)>("PCM_Source_Destroy");
    auto attach=api<bool(*)(MediaItem_Take*,PCM_source*)>("SetMediaItemTake_Source");
    auto set=api<bool(*)(MediaItem*,const char*,double)>("SetMediaItemInfo_Value");
    auto activate=api<void(*)(MediaItem_Take*)>("SetActiveTake");
    auto remove=api<bool(*)(MediaTrack*,MediaItem*)>("DeleteTrackMediaItem");
    auto cursor=api<double(*)(ReaProject*)>("GetCursorPositionEx");
    auto begin=api<void(*)(ReaProject*)>("Undo_BeginBlock2");
    auto finish=api<void(*)(ReaProject*,const char*,int)>("Undo_EndBlock2");
    auto update=api<void(*)()>("UpdateArrange");
    if(!track || !add || !take || !source || !release || !attach || !set || !activate ||
       !remove || !cursor || !begin || !finish || !update)return "Batch insertion unavailable.";
    auto target=track(nullptr,0);
    if(!target)return "Select a destination track in REAPER first.";
    std::vector<std::unique_ptr<PCM_source,decltype(release)>> sources;
    for(auto& clip:clips){
        if(timed && clip.start<0)return "This batch has no source times.";
        sources.emplace_back(source(clip.file.u8string().c_str(),false),release);
        auto& pcm=sources.back();
        if(!pcm || !pcm->IsAvailable() || !(pcm->GetLength()>0))return "Cannot read a batch file. Refresh history.";
    }
    std::vector<MediaItem*> created;
    created.reserve(clips.size());
    double position=cursor(nullptr);
    bool ok=true;
    begin(nullptr);
    for(size_t i=0;i<clips.size() && ok;){
        auto item=add(target);
        if(!item){ok=false;break;}
        created.push_back(item);
        if(timed)position=clips[i].start;
        int line=clips[i].line;
        double length=0;
        MediaItem_Take* active{};
        do{
            auto t=take(item);
            length=std::max(length,sources[i]->GetLength());
            if(!t || !attach(t,sources[i].get())){ok=false;break;}
            sources[i].release();
            if(!active || picks.count(clips[i].file))active=t;
            ++i;
        }while(mode!=3 && i<clips.size() && clips[i].line==line);
        if(!ok)break;
        activate(active);
        ok=set(item,"D_POSITION",position) && set(item,"B_LOOPSRC",0) && set(item,"D_LENGTH",length);
        position+=length;
    }
    if(!ok)for(auto item:created)remove(target,item);
    finish(nullptr,"Requiem: Insert voice batch",-1);
    update();
    return ok?string():"Cannot insert voice batch.";
}
}
