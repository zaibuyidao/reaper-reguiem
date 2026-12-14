#include <commctrl.h>
namespace requiem {namespace {
std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
bool equal(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && (a.empty() || CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL);
}
template<typename String> void slashes(String& s) {
    std::replace(s.begin(), s.end(), static_cast<typename String::value_type>('/'), static_cast<typename String::value_type>('\\'));
}
template<typename Char> bool absolute(std::basic_string_view<Char> s) {
    if (s.size() < 3) return false;
    return ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) ?
        s[1] == ':' && s[2] == '\\' : s[0] == '\\' && s[1] == '\\';
}
bool usable(std::wstring_view name) {
    if (name.empty() || name.find_first_of(L"<>|\"*?\r\n") != name.npos) return false;
    size_t start = absolute(name) && name[1] == L':' ? 2 : 0;
    if (name.find(L':',start) != name.npos || name.find(L"\\..\\") != name.npos ||
        name.compare(0, 3, L"..\\") == 0 || name == L".." || name == L".") return false;
    return true;
}
HTREEITEM selectedShortcut(HWND tree) {
    // On restore and shortcut commands REAPER can highlight a database
    // without moving the keyboard caret returned by TreeView_GetSelection.
    auto caret=TreeView_GetSelection(tree);
    if (caret && (TreeView_GetItemState(tree,caret,TVIS_SELECTED)&TVIS_SELECTED)) return caret;
    for (auto node=TreeView_GetRoot(tree);node;node=TreeView_GetNextSibling(tree,node))
        if (TreeView_GetItemState(tree,node,TVIS_SELECTED)&TVIS_SELECTED) return node;
    return nullptr;
}
std::wstring title(HWND hwnd) {
    int n = hwnd ? GetWindowTextLengthW(hwnd) : 0;
    if (n <= 0 || n > 32767) return {};
    std::wstring text(n + 1, 0);
    text.resize(GetWindowTextW(hwnd, text.data(), n + 1));
    return text;
}
std::wstring cell(HWND list, int row, int sub) {
    std::array<wchar_t,512> textBuffer{};
    LVITEMW item{};
    item.iSubItem = sub;
    item.cchTextMax = static_cast<int>(textBuffer.size());
    item.pszText = textBuffer.data();
    LRESULT n = SendMessageW(list,LVM_GETITEMTEXTW,row,reinterpret_cast<LPARAM>(&item));
    if (n <= 0) return {};
    if (n < static_cast<LRESULT>(textBuffer.size()-1)) return {textBuffer.data(),static_cast<size_t>(n)};
    std::wstring big(32768, 0);
    item.cchTextMax = static_cast<int>(big.size());
    item.pszText=big.data();
    n=SendMessageW(list,LVM_GETITEMTEXTW,row,reinterpret_cast<LPARAM>(&item));
    if (n < 1 || n >= static_cast<LRESULT>(big.size()-1)) return {};
    big.resize(static_cast<size_t>(n));
    return big;
}

constexpr char sep='\\';
fs::path nativePath(const std::wstring& s){ return fs::path(s); }
std::wstring widePath(const fs::path& p){return p.native();}
}}
