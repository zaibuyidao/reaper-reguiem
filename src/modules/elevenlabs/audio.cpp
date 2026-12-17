#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#endif
#include "audio.hpp"
#include "preview_io.hpp"

namespace media::generation {
namespace {
Audio* active{};
void release(preview_register_t& p){
    if(!p.src)return;
    auto destroy=api<void(*)(PCM_source*)>("PCM_Source_Destroy");
    if(destroy)destroy(p.src);else delete p.src;
    p.src=nullptr;
}
}
void Audio::init(){
#ifdef _WIN32
    InitializeCriticalSection(&preview.cs);
#else
    pthread_mutex_init(&preview.mutex,nullptr);
#endif
    peaks.init(sound_search::hostFunction);
}
void Audio::shutdown(){
    pause();
    release(preview);
    peaks.setPreview({});
    peaks.setVisible({});
    peaks.shutdown();
    file.clear();
    decoded.clear();
    seconds=position=0;
#ifdef _WIN32
    DeleteCriticalSection(&preview.cs);
#else
    pthread_mutex_destroy(&preview.mutex);
#endif
}
bool Audio::load(const fs::path& path){
    pause();
    release(preview);
    position=seconds=0;
    file.clear();
    decoded.clear();
    peaks.setPreview({});
    auto create=api<PCM_source*(*)(const char*,bool)>("PCM_Source_CreateFromFileEx");
    if(!create || path.empty())return false;
    preview.src=create(path.u8string().c_str(),false);
    if(!preview.src || !preview.src->IsAvailable() || !(preview.src->GetLength()>0)){
        release(preview);
        return false;
    }
    seconds=preview.src->GetLength();
    file=path;
    decoded=audition::decode(path.u8string().c_str());
    peaks.setPreview(decoded);
    return true;
}
void Audio::pause(){
    if(!playing)return;
    api<int(*)(preview_register_t*)>("StopPreview")(&preview);
    playing=false;
    active=nullptr;
}
bool Audio::play(){
    auto start=api<int(*)(preview_register_t*)>("PlayPreview");
    if(!preview.src || !start || !sound_search::hostFunction("StopPreview"))return false;
    if(active)active->pause();
    if(position>=seconds)position=0;
    preview.curpos=position;
    preview.volume=1;
    preview.loop=false;
    playing=start(&preview)!=0;
    if(playing)active=this;
    return playing;
}
bool Audio::tick(){
    bool updated=peaks.tick();
    if(!playing)return updated;
#ifdef _WIN32
    EnterCriticalSection(&preview.cs);
    position=preview.curpos;
    LeaveCriticalSection(&preview.cs);
#else
    pthread_mutex_lock(&preview.mutex);
    position=preview.curpos;
    pthread_mutex_unlock(&preview.mutex);
#endif
    if(position>=seconds){pause();position=0;}
    return true;
}
void Audio::seek(double fraction){
    bool resume=playing;
    pause();
    position=std::clamp(fraction,0.,1.)*seconds;
    if(resume)play();
}
const char* Audio::insert(int target){
    auto add=api<int(*)(const char*,int)>("InsertMedia");
    if(!add || file.empty())return "No audio available.";
    if(target==2){
        auto count=api<int(*)(ReaProject*)>("CountSelectedMediaItems");
        if(!count || !count(nullptr))return "Select an item before adding a take.";
    }
    pause();
    return add(file.u8string().c_str(),target==2?3:target)>0?nullptr:"Could not insert audio.";
}
const char* Audio::save(HWND parent){
    auto source=file;
    if(source.empty())return "No audio available.";
#ifdef _WIN32
    wchar_t name[32768]{};
    auto base=source.filename().wstring();
    std::copy(base.begin(),base.end(),name);
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=parent;
    dialog.lpstrFilter=L"MP3 audio\0*.mp3\0";
    dialog.lpstrFile=name;
    dialog.nMaxFile=DWORD(std::size(name));
    dialog.lpstrDefExt=L"mp3";
    dialog.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
    if(!GetSaveFileNameW(&dialog))return nullptr;
    fs::path target(name);
#else
    char name[4096]{};
    if(!BrowseForSaveFile("Save audio",nullptr,source.filename().u8string().c_str(),
                          "MP3 audio\0*.mp3\0",name,sizeof(name)))return nullptr;
    auto target=fs::u8path(name);
    if(target.extension().empty())target+=".mp3";
#endif
    std::error_code ec;
    if(fs::equivalent(source,target,ec))return nullptr;
    return fs::copy_file(source,target,fs::copy_options::overwrite_existing,ec)?nullptr:"Cannot save audio.";
}
void Audio::drag(HWND parent){
    if(file.empty())return;
    pause();
#ifdef _WIN32
    auto ole=OleInitialize(nullptr);
    if(FAILED(ole))return;
    IShellItem* shell{};
    if(SUCCEEDED(SHCreateItemFromParsingName(file.c_str(),nullptr,IID_PPV_ARGS(&shell)))){
        IDataObject* data{};
        if(SUCCEEDED(shell->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(&data)))){
            DWORD effect{};
            SHDoDragDrop(parent,data,nullptr,DROPEFFECT_COPY,&effect);
            data->Release();
        }
        shell->Release();
    }
    OleUninitialize();
#else
    auto name=file.u8string();
    const char* files[]={name.c_str()};
    RECT r{};
    GetClientRect(parent,&r);
    SWELL_InitiateDragDropOfFileList(parent,&r,files,1,nullptr);
#endif
}
}
