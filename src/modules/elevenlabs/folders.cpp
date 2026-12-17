#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif
#include "folders.hpp"
#include "explorer_config.hpp"
#include "audio.hpp"

namespace media::generation {
namespace {
constexpr char setting[]="ElevenLabsLibrary";
unsigned revision{};
HWND open(const fs::path& path,bool directory){
    auto explorer=api<HWND(*)(const char*,bool)>("OpenMediaExplorer");
    if(!explorer || path.empty())return nullptr;
    auto target=path;
    if(directory)target/=""; // REAPER enters folders with a trailing separator.
    return explorer(target.u8string().c_str(),false);
}
fs::path explorerConfig(){
    auto ini=api<const char*(*)()>("get_ini_file");
    return ini && ini()?fs::u8path(ini()):fs::path{};
}
const char* addShortcut(const fs::path& root){
    auto config=explorerConfig();
    if(config.empty())return "Cannot check Media Explorer shortcuts.";
    auto found=eleven::hasShortcut(config,explorerSection,root);
    if(!found)return "Cannot read Media Explorer shortcuts.";
    if(*found)return nullptr;
    auto explorer=open(root,true);
    if(!explorer)return "Cannot open Media Explorer.";
    // 42023 acts on the current folder. Never bookmark a stale database or path.
#ifdef _WIN32
    wchar_t shown[32768]{};
    GetDlgItemTextW(explorer,1002,shown,int(std::size(shown)));
    fs::path current(shown);
#else
    char shown[16384]{};
    GetDlgItemText(explorer,1002,shown,sizeof(shown));
    auto current=fs::u8path(shown);
#endif
    if(!eleven::sameFolder(current,root))return "Cannot open the selected directory in Media Explorer.";
    constexpr int addCurrentFolder=42023;
    SendMessage(explorer,WM_COMMAND,addCurrentFolder,0);
    if(!eleven::hasShortcut(config,explorerSection,root).value_or(false))
        return "Could not verify the Media Explorer shortcut.";
    return nullptr;
}
}
unsigned folderRevision(){return revision;}
bool shortcutEnabled(const eleven::Library& store){
    if(store.addShortcut.has_value())return *store.addShortcut;
    // Recover the previous one-shot choice from the actual shortcut on first use.
    return eleven::hasShortcut(explorerConfig(),explorerSection,store.root).value_or(false);
}
eleven::Library library(){
    auto resource=api<const char*(*)()>("GetResourcePath");
    auto read=api<const char*(*)(const char*,const char*)>("GetExtState");
    auto data=read?read("Requiem",setting):nullptr;
    return {resource && resource()?fs::u8path(resource()):fs::path{},data?data:""};
}
const char* configureFolder(const std::string& path,bool shortcut){
    auto store=library();
    auto root=path.empty()?store.defaultRoot():fs::u8path(path);
    if(!root.is_absolute())return "Choose an absolute path for the ElevenLabs folder.";
    auto save=api<void(*)(const char*,const char*,const char*,bool)>("SetExtState");
    if(!save)return "Cannot save the ElevenLabs directory.";
    auto before=store.root;
    store.change(root);
    bool changed=before!=store.root;
    if(!changed && store.addShortcut==shortcut)return nullptr;
    if(changed || shortcut){
        std::error_code ec;
        for(bool voice:{false,true}){
            fs::create_directories(store.directory(voice),ec);
            if(ec)return "Cannot create the ElevenLabs folders. Check the path and permissions.";
        }
    }
    if(shortcut){
        if(auto problem=addShortcut(store.root))return problem;
    }
    // Clearing the preference leaves user-managed Media Explorer shortcuts intact.
    store.addShortcut=shortcut;
    save("Requiem",setting,store.settings().c_str(),true);
    if(changed)++revision;
    return nullptr;
}
const char* browse(const fs::path& path,bool directory){
    std::error_code ec;
    if(directory)fs::create_directories(path,ec);
    if(ec || !fs::exists(path,ec))return "Cannot find the output file or directory.";
    return open(path,directory)?nullptr:"Cannot open Media Explorer.";
}
std::string pickFolder(HWND owner,const std::string& current){
#ifdef _WIN32
    std::string result;
    auto ole=OleInitialize(nullptr);
    IFileOpenDialog* dialog{};
    if(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))){
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
        dialog->SetTitle(L"ElevenLabs output folder");
        IShellItem* folder{};
        if(SUCCEEDED(SHCreateItemFromParsingName(fs::u8path(current).c_str(),nullptr,IID_PPV_ARGS(&folder)))){
            dialog->SetFolder(folder);
            folder->Release();
        }
        if(SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&folder))){
            PWSTR path{};
            if(SUCCEEDED(folder->GetDisplayName(SIGDN_FILESYSPATH,&path))){
                result=fs::path(path).u8string();
                CoTaskMemFree(path);
            }
            folder->Release();
        }
        dialog->Release();
    }
    if(SUCCEEDED(ole))OleUninitialize();
    return result;
#else
    (void)owner;
    char path[4096]{};
    if(BrowseForDirectory("ElevenLabs output folder",current.c_str(),path,sizeof(path)))return path;
    return {};
#endif
}
}
