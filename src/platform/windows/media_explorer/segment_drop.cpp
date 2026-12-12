#include "segment_drop.hpp"
#include "audition.hpp"
#include <cmath>
#include <cwchar>

namespace segment_drop {
namespace {
// The two selection fields belong to the Explorer, alongside MEpeaks.
HWND field(HWND explorer,int id) {
    HWND edit=GetDlgItem(explorer,id);
    wchar_t type[32]{};
    return edit && GetParent(edit)==explorer && GetClassNameW(edit,type,32) &&
        !lstrcmpiW(type,L"Edit") && IsWindowEnabled(edit) ? edit : nullptr;
}
bool setTime(HWND edit,double seconds) {
    // Supply seconds with a fractional part even for exact integer times.
    const auto ns=std::llround(seconds*1e9);
    wchar_t time[64]{};
    swprintf_s(time,L"%lld:%02lld.%09lld",ns/60000000000LL,ns/1000000000%60,ns%1000000000);
    return SetWindowTextW(edit,time)!=FALSE;
}
}

bool prepare(HWND wave,const std::wstring& path,const silence::Analysis& analysis,silence::Span span,bool reversed) {
    HWND explorer=GetParent(wave);
    HWND first=field(explorer,1455),last=field(explorer,1456);
    audition::PreviewLayout layout;
    if(!first || !last || !audition::previewLayout(explorer,wave,layout) || analysis.seconds>9e9) return false;
    const auto stamp=silence::fileStamp(path);
    if(!stamp || !(*stamp==analysis.stamp)) { silence::invalidate(path); return false; }
    wchar_t oldFirst[128]{},oldLast[128]{};
    if(!GetWindowTextW(first,oldFirst,128) || !GetWindowTextW(last,oldLast,128)) return false;
    // Flush the Explorer's delayed selection edit before the same mouse
    // gesture enters its native drag loop. Verify the committed source range.
    constexpr UINT selectionEditTimer=300;
    const double begin=reversed?1-span.end:span.begin, end=reversed?1-span.begin:span.end;
    if(setTime(first,begin*analysis.seconds) && setTime(last,end*analysis.seconds)) {
        SendMessageW(explorer,WM_TIMER,selectionEditTimer,0);
        bool reverse{};
        double a{},b{};
        if(audition::previewSource(explorer,reverse,&a,&b)==path && reverse==reversed &&
           std::abs(a-span.begin)*analysis.seconds<.000001 && std::abs(b-span.end)*analysis.seconds<.000001)
            return true;
    }
    SetWindowTextW(first,oldFirst);
    SetWindowTextW(last,oldLast);
    SendMessageW(explorer,WM_TIMER,selectionEditTimer,0);
    return false;
}
}
