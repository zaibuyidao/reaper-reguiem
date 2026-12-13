#include "ucs_import.hpp"
#include <chrono>
#include <string>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

namespace media::ucs {
namespace {
namespace fs=std::filesystem;
// The UCS resource link points to the whole Dropbox folder. Request only
// the official Full Translations workbook, without a temporary signed URL.
constexpr char source[]=
    "https://www.dropbox.com/scl/fo/lw1i20cgsm4edsvj3awn1/AP_ZhzG3LlpfFLbX309FbOU"
    "?dl=1&e=1&preview=UCS+v8.2.1+Full+Translations.xlsx&rlkey=wa2onzo0difpew1nze6odztlp";

// Invoke the system HTTPS client directly, with no shell or user curlrc.
bool fetch(const fs::path& output){
    const char* options[]={"-q","--silent","--fail","--location","--proto","=https",
        "--max-redirs","6","--connect-timeout","12","--max-time","60",
        "--max-filesize","16777216","--url",source,"--output"};
#ifdef _WIN32
    wchar_t system[MAX_PATH]{};
    auto length=GetSystemDirectoryW(system,MAX_PATH);
    if(!length || length>=MAX_PATH)return false;
    auto curl=fs::path(system)/"curl.exe";
    std::wstring command=L"curl.exe";
    for(auto arg:options){
        command+=L' ';
        while(*arg)command+=wchar_t(*arg++);
    }
    // Keep non-ASCII resource paths out of curl's command line.
    command+=L" "+output.filename().wstring();
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    PROCESS_INFORMATION child{};
    if(!CreateProcessW(curl.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                       nullptr,output.parent_path().c_str(),&startup,&child))return false;
    CloseHandle(child.hThread);
    DWORD code{};
    bool done=WaitForSingleObject(child.hProcess,INFINITE)==WAIT_OBJECT_0 &&
              GetExitCodeProcess(child.hProcess,&code) && code==0;
    CloseHandle(child.hProcess);
    return done;
#else
    char curl[]="/usr/bin/curl";
    std::vector<char*> args{curl};
    for(auto arg:options)args.push_back(const_cast<char*>(arg));
    args.push_back(const_cast<char*>(output.c_str()));
    args.push_back(nullptr);
#ifdef __APPLE__
    auto environment=*_NSGetEnviron();
#else
    auto environment=environ;
#endif
    pid_t pid{};
    if(posix_spawn(&pid,curl,nullptr,nullptr,args.data(),environment)!=0)return false;
    int status{};
    while(waitpid(pid,&status,0)<0)if(errno!=EINTR)return false;
    return WIFEXITED(status) && WEXITSTATUS(status)==0;
#endif
}

struct Staging {
    fs::path directory,workbook,csv;
    ~Staging(){
        std::error_code ec;
        fs::remove(workbook,ec);
        fs::remove(csv,ec);
        fs::remove(directory,ec);
    }
};
}

DownloadResult download(const fs::path& destination,bool replace){
    std::error_code ec;
    auto folder=destination.parent_path();
    fs::create_directories(folder,ec);
    auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    auto temp=folder/(".ucs-"+std::to_string(stamp));
    if(ec || !fs::create_directory(temp,ec))
        return {{},"Could not create the download folder under Requiem/Data."};
    Staging stage{temp,temp/"translations.xlsx",temp/filename};
    if(!fetch(stage.workbook))
        return {{},"Download failed. Check your internet connection, Dropbox access and system curl installation."};
    auto catalog=convertWorkbook(stage.workbook,stage.csv);
    if(catalog.empty())
        return {{},"Could not convert and verify the multilingual UCS workbook. The category list was not updated."};

    // Publish on the same volume. Without consent, never overwrite a file
    // created by another instance while the download was running.
#ifdef _WIN32
    if(!MoveFileExW(stage.csv.c_str(),destination.c_str(),replace?MOVEFILE_REPLACE_EXISTING:0))
        ec=std::error_code(GetLastError(),std::system_category());
#else
    if(replace)fs::rename(stage.csv,destination,ec);
    else fs::create_hard_link(stage.csv,destination,ec);
#endif
    if(ec)return {{},"Could not install _categorylist.csv. Check folder permissions and close any open copy, then retry."};
    return {std::move(catalog),nullptr};
}
}
