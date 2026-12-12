#include "audition.hpp"
#include "silence.hpp"
#include <commctrl.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cstring>
#include <string_view>

#include "preview_io.hpp"
namespace audition {
using ScrollInfo = BOOL (WINAPI *)(HWND,int,LPSCROLLINFO);
ScrollInfo readScroll = GetScrollInfo;
using ScrollPosition = int (WINAPI *)(HWND,int,int,BOOL);
ScrollPosition setScroll = SetScrollPos;
// MEpeaks keeps its visible range as two normalized doubles. Resolve both
// directions of its time/pixel conversion and require the same pair of
// fields. Never call private code or write the Explorer's data.
struct NativeRange { double begin,end; };
const BYTE* locateRange(HMODULE module) {
    const auto* base=reinterpret_cast<const BYTE*>(module);
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<=0) return nullptr;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    if(nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64) return nullptr;
    const auto size=nt->OptionalHeader.SizeOfImage;
    auto section=IMAGE_FIRST_SECTION(nt);
    const BYTE* forward=nullptr;
    const BYTE* inverse=nullptr;
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section) {
        const auto length=section->Misc.VirtualSize;
        if(!(section->Characteristics&IMAGE_SCN_CNT_CODE) || length<48 ||
           section->VirtualAddress>=size || length>size-section->VirtualAddress) continue;
        const auto* code=base+section->VirtualAddress;
        auto ref=[&](const BYTE* instr) {
            int32_t displacement{};
            memcpy(&displacement,instr+4,sizeof(displacement));
            return (instr-base)+8+displacement;
        };
        for(const BYTE* p=code;p<=code+length-48;++p) {
            if(p[0]!=0xf2 || p[1]!=0x0f || p[2]!=0x10) continue;
            // x = trunc((time - begin) / (end - begin) * clientWidth)
            const bool toPixel=p[3]==0x0d &&
                !memcmp(p+8,"\xf2\x0f\x5c\xc1\x45\x0f\xb6\xc0\xf2\x0f\x10\x15",12) &&
                !memcmp(p+24,"\xf2\x0f\x5c\xd1\xf2\x0f\x5e\xc2\xf2\x0f\x59\xd8",12);
            // time = begin + x * (end - begin) / clientWidth
            const bool toTime=p[3]==0x1d && !memcmp(p+8,"\xf2\x0f\x10\x15",4) &&
                !memcmp(p+16,"\xf2\x0f\x5c\xd3\xf2\x0f\x59\xc2\xf2\x0f\x5e\xc1\xf2\x0f\x58\xd8",16);
            if(!toPixel && !toTime) continue;
            const auto offset=ref(p);
            if(offset<0 || offset%alignof(double) || offset+sizeof(NativeRange)>size ||
               ref(p+(toPixel?16:8))!=offset+8) continue;
            auto& match=toPixel?forward:inverse;
            if(match && match!=base+offset) return nullptr;
            match=base+offset;
        }
    }
    MEMORY_BASIC_INFORMATION info{};
    if(!forward || forward!=inverse || !VirtualQuery(forward,&info,sizeof(info)) ||
       info.AllocationBase!=module || info.State!=MEM_COMMIT || info.Protect!=PAGE_READWRITE ||
       forward+sizeof(NativeRange)>static_cast<const BYTE*>(info.BaseAddress)+info.RegionSize) return nullptr;
    return forward;
}
bool readRange(PreviewLayout& layout) {
    static HMODULE previous{};
    static const BYTE* fields{};
    const auto module=GetModuleHandleW(L"reaper_explorer.dll");
    if(module!=previous) {
        previous=module;
        fields=module?locateRange(module):nullptr;
    }
    if(!fields) return false;
    NativeRange range{};
    memcpy(&range,fields,sizeof(range));
    if(!(range.begin>=0 && range.begin<range.end && range.end<=1)) return false;
    // Validate against the native bar, including its minimum thumb and
    // right-edge clamp. The thumb is only a check, never a zoom accumulator.
    const auto& s=layout.scroll;
    const int extent=layout.client.right;
    if(s.nMin!=0 || s.nMax!=extent) return false;
    const int first=int(range.begin*extent);
    const int page=std::max(20,int(range.end*extent)-first);
    if(int(s.nPage)!=page || s.nPos!=std::min(first,extent-page)) return false;
    layout.origin=range.begin;
    layout.width=range.end-range.begin;
    return true;
}

// The lower preview takes focus and changes the pointer on a mouse press.
// Suppress those two side effects only during a click forwarded from the list.
thread_local HWND syntheticPreview{};
HCURSOR WINAPI keepPreviewPointer(HCURSOR cursor) {
    return syntheticPreview?GetCursor():SetCursor(cursor);
}
HWND WINAPI keepPreviewFocus(HWND next) {
    return syntheticPreview && next==syntheticPreview?GetFocus():SetFocus(next);
}

PVOID volatile* previewImport(PVOID original) {
    const auto* base=reinterpret_cast<const BYTE*>(GetModuleHandleW(L"reaper_explorer.dll"));
    if(!base || !original) return nullptr;
    const auto& dos=*reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<=0) return nullptr;
    const auto& nt=*reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos.e_lfanew);
    if(nt.Signature!=IMAGE_NT_SIGNATURE ||
       nt.OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_IMPORT) return nullptr;
    const auto size=nt.OptionalHeader.SizeOfImage;
    const auto& imports=nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!imports.VirtualAddress || imports.VirtualAddress>=size || imports.Size>size-imports.VirtualAddress)
        return nullptr;
    const auto* library=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+imports.VirtualAddress);
    for(size_t i=0;i<imports.Size/sizeof(*library) && library[i].Name;++i) {
        const auto& entry=library[i];
        if(entry.Name>=size || !entry.FirstThunk || entry.FirstThunk>=size ||
           lstrcmpiA(reinterpret_cast<const char*>(base+entry.Name),"USER32.dll")) continue;
        auto* slot=reinterpret_cast<PVOID volatile*>(const_cast<BYTE*>(base)+entry.FirstThunk);
        const size_t count=(size-entry.FirstThunk)/sizeof(*slot);
        for(size_t j=0;j<count && slot[j];++j) if(slot[j]==original) return slot+j;
        break;
    }
    return nullptr;
}

class ScopedPreviewImport {
public:
    ScopedPreviewImport(const char* name,PVOID replacement):replacement_(replacement) {
        original_=reinterpret_cast<PVOID>(GetProcAddress(GetModuleHandleW(L"user32.dll"),name));
        auto* slot=previewImport(original_);
        if(!slot || !VirtualProtect(const_cast<PVOID*>(slot),sizeof(*slot),PAGE_READWRITE,&protection_)) return;
        slot_=slot;
        installed_=InterlockedCompareExchangePointer(slot_,replacement_,original_)==original_;
    }
    ~ScopedPreviewImport() {
        if(!slot_) return;
        if(installed_) InterlockedCompareExchangePointer(slot_,original_,replacement_);
        DWORD previous{};
        VirtualProtect(const_cast<PVOID*>(slot_),sizeof(*slot_),protection_,&previous);
    }
    ScopedPreviewImport(const ScopedPreviewImport&)=delete;
    ScopedPreviewImport& operator=(const ScopedPreviewImport&)=delete;
private:
    PVOID volatile* slot_{};
    PVOID original_{};
    PVOID replacement_{};
    DWORD protection_{};
    bool installed_{};
};

void previewClick(HWND wave,LPARAM where) {
    if(syntheticPreview) {
        SendMessageW(wave,WM_LBUTTONDOWN,MK_LBUTTON,where);
        SendMessageW(wave,WM_LBUTTONUP,0,where);
        return;
    }
    const HCURSOR pointer=GetCursor();
    const HWND focus=GetFocus();
    ScopedPreviewImport cursorImport("SetCursor",reinterpret_cast<PVOID>(keepPreviewPointer));
    ScopedPreviewImport focusImport("SetFocus",reinterpret_cast<PVOID>(keepPreviewFocus));
    syntheticPreview=wave;
    SendMessageW(wave,WM_LBUTTONDOWN,MK_LBUTTON,where);
    SendMessageW(wave,WM_LBUTTONUP,0,where);
    syntheticPreview=nullptr;
    if(GetCursor()!=pointer) SetCursor(pointer);
    if(focus && focus!=wave && GetFocus()==wave && IsWindow(focus)) SetFocus(focus);
}

bool hasClass(HWND hwnd, const wchar_t* expected) {
    wchar_t name[80]{};
    return GetClassNameW(hwnd,name,80) && !wcscmp(name,expected);
}
bool valid(HWND explorer) {
    return explorer && hasClass(explorer,L"REAPERMediaExplorerMainwnd") &&
        hasClass(GetDlgItem(explorer,1001),WC_LISTVIEWW) &&
        hasClass(GetDlgItem(explorer,1046),L"MEpeaks") &&
        hasClass(GetDlgItem(explorer,1016),L"Static");
}
bool previewLayout(HWND explorer,HWND wave,PreviewLayout& layout) {
    auto& rect=layout.client;
    auto& scroll=layout.scroll;
    if(!(wave && GetParent(wave)==explorer && GetDlgItem(explorer,1046)==wave &&
        hasClass(wave,L"MEpeaks") && GetClientRect(wave,&rect) && rect.right>=3 && rect.bottom>=3 &&
        rect.right<=32767 && rect.bottom<=32767 && readScroll(wave,SB_HORZ,&scroll) &&
        scroll.nPage && scroll.nPage<=INT_MAX && scroll.nMax>scroll.nMin &&
        scroll.nPos>=scroll.nMin && scroll.nPos<=scroll.nMax)) return false;
    if(!readRange(layout)) {
        // Unknown Explorer builds can still expose a standard scroll range.
        const double extent=double(scroll.nMax)-scroll.nMin;
        layout.origin=(double(scroll.nPos)-scroll.nMin)/extent;
        layout.width=scroll.nPage/extent;
    }
    return true;
}
bool forwardingClick(HWND wave) { return syntheticPreview==wave; }


void configureScroll(void* (*getFunc)(const char*)) {
    // The stock waveform uses WDL's themed scrollbar on Windows. REAPER
    // registers its public accessor for extensions; standard GetScrollInfo
    // only describes a genuine system scrollbar.
    auto themed=reinterpret_cast<ScrollInfo>(getFunc("CoolSB_GetScrollInfo"));
    readScroll=themed ? themed : GetScrollInfo;
    auto pan=reinterpret_cast<ScrollPosition>(getFunc("CoolSB_SetScrollPos"));
    setScroll=pan ? pan : SetScrollPos;
}
std::wstring decode(const char* text) {
    int n = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);
    if (n < 2) return {};
    std::wstring wide(n,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,wide.data(),n);
    wide.resize(n-1);
    return wide;
}

std::wstring clockLabel(HWND explorer) {
    wchar_t text[192]{};
    return GetDlgItemTextW(explorer,1016,text,192)?text:L"";
}
void panPreview(HWND wave,int pan){
            setScroll(wave,SB_HORZ,pan,TRUE);
            SendMessageW(wave,WM_HSCROLL,MAKEWPARAM(SB_THUMBPOSITION,pan),0);
}
void selectRow(HWND list,int row){
        ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_SetSelectionMark(list,row);
}
}
