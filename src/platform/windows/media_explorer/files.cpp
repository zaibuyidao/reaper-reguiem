#include <windows.h>
#include "files.hpp"
namespace silence {
std::string utf8(const std::wstring& path) {
    const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.c_str(),-1,nullptr,0,nullptr,nullptr);
    if(size<2) return {};
    std::string result(size,'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.c_str(),-1,result.data(),size,nullptr,nullptr)) return {};
    result.pop_back();
    return result;
}
std::optional<FileStamp> fileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data) ||
       (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) return {};
    return FileStamp{(uint64_t(data.nFileSizeHigh)<<32)|data.nFileSizeLow,
                     (uint64_t(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime};
}

int compare(const std::wstring& a,const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)-CSTR_EQUAL;
}
void backgroundPriority(){SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);}
}
