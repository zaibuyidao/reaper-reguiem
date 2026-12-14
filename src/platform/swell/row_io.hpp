#include "preview_io.hpp"
#include "silence.hpp"
namespace requiem { namespace {
constexpr char sep='/';
std::wstring wide(std::string_view s) { return audition::decode(std::string(s).c_str()); }
bool equal(std::wstring_view a,std::wstring_view b){ return a==b; }
template<class T> void slashes(T&) {}
template<class C> bool absolute(std::basic_string_view<C> v){return !v.empty() && v.front()=='/';}
bool usable(std::wstring_view v){
    return !v.empty() && v!=L"." && v!=L".." && v.find(L"../")!=0 && v.find(L"/../")==v.npos;
}
fs::path nativePath(const std::wstring& s){return fs::path(silence::utf8(s));}
std::wstring widePath(const fs::path& p){return wide(p.native());}
HTREEITEM selectedShortcut(HWND tree){return TreeView_GetSelection(tree);}
std::wstring title(HWND hwnd){
    char buf[8192]{};
    if(hwnd) GetWindowText(hwnd,buf,sizeof(buf));
    return audition::decode(buf);
}
std::wstring cell(HWND list,int row,int sub){
    char buf[8192]{};
    ListView_GetItemText(list,row,sub,buf,sizeof(buf));
    return audition::decode(buf);
}
}}
