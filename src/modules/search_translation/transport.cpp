#include "transport.hpp"
#include <chrono>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#else
#include <cerrno>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

namespace translation {
namespace {
using Clock=std::chrono::steady_clock;
constexpr size_t maxResponse=256*1024;
// Like the UCS downloader, use the OS curl with no shell or curlrc. Send
// credentials and query through a private pipe, never argv or a temp file.
#ifdef _WIN32
struct Handle {
    HANDLE h{};
    void close(){if(h)CloseHandle(h);h=nullptr;}
    ~Handle(){close();}
};
bool exchange(const std::string& input,std::string& output,const std::atomic_bool& cancelled,int timeout,size_t limit){
    wchar_t dir[MAX_PATH]{};
    auto n=GetSystemDirectoryW(dir,MAX_PATH);
    if(!n || n>=MAX_PATH)return false;
    auto exe=std::wstring(dir)+L"\\curl.exe";
    wchar_t args[]=L"curl.exe -q --silent --config -";
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle reader,writer,in,out;
    if(!CreatePipe(&in.h,&writer.h,&sa,65536) || !CreatePipe(&reader.h,&out.h,&sa,0) ||
       !SetHandleInformation(writer.h,HANDLE_FLAG_INHERIT,0) ||
       !SetHandleInformation(reader.h,HANDLE_FLAG_INHERIT,0))return false;
    // Don't pass unrelated inheritable handles belonging to REAPER to curl.
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=in.h;
    si.StartupInfo.hStdOutput=si.StartupInfo.hStdError=out.h;
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<char> storage(size);
    si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size))return false;
    HANDLE handles[]={in.h,out.h};
    PROCESS_INFORMATION child{};
    bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        handles,sizeof(handles),nullptr,nullptr) &&
        CreateProcessW(exe.c_str(),args,nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
                       nullptr,nullptr,&si.StartupInfo,&child);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if(!ok)return false;
    Handle process{child.hProcess};
    CloseHandle(child.hThread);
    in.close();out.close();
    DWORD written{};
    ok=WriteFile(writer.h,input.data(),DWORD(input.size()),&written,nullptr) && written==input.size();
    writer.close();
    const auto deadline=Clock::now()+std::chrono::seconds(timeout+2);
    while(ok && !cancelled && Clock::now()<deadline){
        DWORD count{};
        if(PeekNamedPipe(reader.h,nullptr,0,nullptr,&count,nullptr) && count){
            char buf[8192];
            if(!ReadFile(reader.h,buf,sizeof(buf),&count,nullptr) || output.size()+count>limit)break;
            output.append(buf,count);
        }else if(WaitForSingleObject(process.h,30)==WAIT_OBJECT_0){
            if(PeekNamedPipe(reader.h,nullptr,0,nullptr,&count,nullptr) && count)continue;
            DWORD code{};
            return GetExitCodeProcess(process.h,&code) && code==0;
        }
    }
    TerminateProcess(process.h,1);
    return false;
}
#else
bool exchange(const std::string& input,std::string& output,const std::atomic_bool& cancelled,int timeout,size_t limit){
    int fd[2];
    if(socketpair(AF_UNIX,SOCK_STREAM,0,fd))return false;
    posix_spawn_file_actions_t actions;
    if(posix_spawn_file_actions_init(&actions)){close(fd[0]);close(fd[1]);return false;}
    char curl[]="/usr/bin/curl",disable[]="-q",silent[]="--silent",config[]="--config",pipe[]="-";
    char* args[]={curl,disable,silent,config,pipe,nullptr};
#ifdef __APPLE__
    auto environment=*_NSGetEnviron();
#else
    auto environment=environ;
#endif
    pid_t child{};
    bool ok=!posix_spawn_file_actions_addclose(&actions,fd[0]) &&
        !posix_spawn_file_actions_adddup2(&actions,fd[1],STDIN_FILENO) &&
        !posix_spawn_file_actions_adddup2(&actions,fd[1],STDOUT_FILENO) &&
        !posix_spawn_file_actions_addclose(&actions,fd[1]) &&
        !posix_spawn(&child,curl,&actions,nullptr,args,environment);
    posix_spawn_file_actions_destroy(&actions);
    close(fd[1]);
    if(!ok){close(fd[0]);return false;}
    const auto deadline=Clock::now()+std::chrono::seconds(timeout+2);
    size_t sent=0;
    bool done=false;
    while(!cancelled && Clock::now()<deadline){
        pollfd channel{fd[0],short(sent<input.size()?POLLOUT:POLLIN),0};
        int ready=poll(&channel,1,40);
        if(ready<0 && errno!=EINTR)break;
        if(ready<=0)continue;
        if(sent<input.size()){
            auto n=send(fd[0],input.data()+sent,input.size()-sent,MSG_NOSIGNAL);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)break;
            sent+=size_t(n);
            if(sent==input.size())shutdown(fd[0],SHUT_WR);
        }else{
            char buf[8192];
            auto n=read(fd[0],buf,sizeof(buf));
            if(n<0 && errno==EINTR)continue;
            if(n==0){done=true;break;}
            if(n<0 || output.size()+size_t(n)>limit)break;
            output.append(buf,size_t(n));
        }
    }
    close(fd[0]);
    if(!done)kill(child,SIGKILL);
    int status{};
    while(waitpid(child,&status,0)<0)if(errno!=EINTR)return false;
    return done && WIFEXITED(status) && WEXITSTATUS(status)==0;
}
#endif
}
Response sendRequest(const char* url,const std::string& key,const std::string& json,
                     const std::atomic_bool& cancelled,int timeout,size_t limit,Auth auth){
    for(unsigned char c:key)if(c<=32 || c>=127 || c=='"' || c=='\\')return {};
    std::string config="proto = \"=https\"\nconnect-timeout = 5\nmax-time = "+std::to_string(timeout)+"\nmax-filesize = "+std::to_string(limit)+"\n"
        "write-out = \"\\n%{http_code}\"\nheader = \"Content-Type: application/json\"\n";
    config+="url = \""+std::string(url)+"\"\nheader = \"";
    config+=(auth==Auth::xiKey?"xi-api-key: ":"Authorization: Bearer ")+key+"\"\n";
    if(!json.empty())config+="data-raw = \"";
    for(char c:json){
        if(c=='"' || c=='\\')config+='\\';
        config+=c;
    }
    if(!json.empty())config+="\"\n";
    std::string output;
    output.reserve(maxResponse);
    if(config.size()>60000 || cancelled || !exchange(config,output,cancelled,timeout,limit+4))return {};
    auto i=output.rfind('\n');
    if(i==output.npos || output.size()-i!=4)return {};
    int code=0;
    for(auto j=i+1;j<output.size();++j){
        if(output[j]<'0' || output[j]>'9')return {};
        code=code*10+output[j]-'0';
    }
    output.resize(i);
    return {code,std::move(output)};
}
Response post(const char* url,const std::string& key,const std::string& json,const std::atomic_bool& cancelled){
    return sendRequest(url,key,json,cancelled,15,maxResponse,Auth::bearer);
}
Response postLong(const char* url,const std::string& key,const std::string& json,const std::atomic_bool& cancelled){
    return sendRequest(url,key,json,cancelled,60,maxResponse,Auth::bearer);
}
}
