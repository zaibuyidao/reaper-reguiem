#include "process.hpp"
#include "similarity_worker.hpp"
#include <fstream>
#include <chrono>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#else
#include <spawn.h>
#include <unistd.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace media::similarity {
namespace {
std::string read(const fs::path& path){
    std::ifstream f(path,std::ios::binary);
    std::string s;
    std::getline(f,s);
    return s;
}
bool write(const fs::path& path,const std::string& text){
    std::ofstream out(path,std::ios::binary);
    out<<text;
    out.close();
    return bool(out);
}
bool present(const fs::path& file){
    std::error_code ec;
    return fs::is_regular_file(file,ec);
}
}
fs::path Worker::managed() const {
#ifdef _WIN32
    return root/"python"/"Scripts"/"python.exe";
#else
    return root/"python/bin/python";
#endif
}
std::string Worker::detect() const {
    for(auto version:{"12","11","10"}){
#ifdef _WIN32
        auto sub=fs::path("Python3"+std::string(version))/"python.exe";
        wchar_t dir[4096]{};
        if(GetEnvironmentVariableW(L"LOCALAPPDATA",dir,4096)){
            auto p=fs::path(dir)/"Programs/Python"/sub;
            if(present(p))return p.u8string();
        }
        if(GetEnvironmentVariableW(L"ProgramFiles",dir,4096)){
            auto p=fs::path(dir)/sub;
            if(present(p))return p.u8string();
        }
#else
        for(auto dir:{"/opt/homebrew/bin","/usr/local/bin","/usr/bin"}){
            auto p=fs::path(dir)/("python3."+std::string(version));
            if(access(p.c_str(),X_OK)==0)return p.string();
        }
#endif
    }
#ifdef _WIN32
    wchar_t file[4096]{};
    wchar_t path[32768]{};
    if(!GetEnvironmentVariableW(L"PATH",path,32768))return {};
    auto n=SearchPathW(path,L"python.exe",nullptr,4096,file,nullptr);
    if(n>0 && n<4096 && !wcsstr(file,L"WindowsApps") && fs::path(file).is_absolute())
        return fs::path(file).u8string();
#endif
    return {};
}
bool Worker::running(){
    if(!process)return false;
#ifdef _WIN32
    if(WaitForSingleObject(process,0)==WAIT_TIMEOUT)return true;
    CloseHandle(process);
#else
    if(waitpid(process,nullptr,WNOHANG)==0)return true;
#endif
    process={};
    return false;
}
void Worker::cancel(){
    if(busy)write(job/"cancel","");
}
void Worker::stop(){
    if(running()){
        write(job/"stop","");
#ifdef _WIN32
        CloseHandle(process);
#else
        waitpid(process,nullptr,WNOHANG);
#endif
    }
    busy=false;
    process={};
    job.clear();
}
bool Worker::start(std::string request,const std::string& python){
    error="Cannot start Python. Check Similarity setup.";
    if(busy || python.empty())return false;
    std::error_code ec;
    if(python!=executable || !running()){
        stop();
        job=root/("session-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(job,ec);
        auto script=job/"worker.py";
        if(ec || !write(script,similarityWorker)){error="Cannot write Similarity data folder.";return false;}
        auto exe=fs::u8path(python);
#ifdef _WIN32
        auto args=L"\""+exe.wstring()+L"\" -I -B -u \""+script.wstring()+L"\"";
        STARTUPINFOW si{};si.cb=sizeof(si);
        PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return false;
        CloseHandle(pi.hThread);
        process=pi.hProcess;
#else
        std::string name=script.string();
        char* args[]={const_cast<char*>(python.c_str()),const_cast<char*>("-I"),const_cast<char*>("-B"),
                      const_cast<char*>("-u"),name.data(),nullptr};
        if(posix_spawn(&process,python.c_str(),nullptr,nullptr,args,environ)!=0){process=0;return false;}
#endif
        executable=python;
    }
    for(auto name:{"progress","cancel","done"})fs::remove(job/name,ec);
    if(!write(job/"request.new",request))return false;
    fs::rename(job/"request.new",job/"request",ec);
    if(ec)return false;
    return busy=true;
}
bool Worker::poll(std::string& details){
    if(!busy)return false;
    auto result=read(job/"done");
    if(result.empty() && running()){
        auto progress=read(job/"progress");
        if(!progress.empty())details=progress;
        return false;
    }
    if(result.empty())result=read(job/"done");
    std::error_code ec;
    fs::remove(job/"done",ec);
    details=result.empty()?"error\tPython exited. Check setup and the log.":result;
    busy=false;
    return true;
}
}
