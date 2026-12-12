#include "files.hpp"
#include <codecvt>
#include <locale>
#include <sys/stat.h>
#include <filesystem>

namespace audition {
std::wstring decode(const char* value) {
    try { return value ? std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.from_bytes(value) : L""; }
    catch(const std::range_error&) { return {}; }
}
}
namespace silence {
std::string utf8(const std::wstring& path) {
    try { return std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.to_bytes(path); }
    catch(const std::range_error&) { return {}; }
}
int compare(const std::wstring& a,const std::wstring& b) { return a.compare(b); }
void backgroundPriority() {}
std::optional<FileStamp> fileStamp(const std::wstring& path) {
    auto file=utf8(path);
    struct stat st{};
    if(stat(file.c_str(),&st) || !S_ISREG(st.st_mode)) return {};
    std::error_code ec;
    auto time=std::filesystem::last_write_time(file,ec);
    if(ec) return {};
    return FileStamp{uint64_t(st.st_size),uint64_t(time.time_since_epoch().count())};
}
}
