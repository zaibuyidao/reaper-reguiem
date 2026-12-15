#include "audition.hpp"
#include "silence.hpp"
#include "files.hpp"
#include "preview_io.hpp"
#include "controls.hpp"
#include <climits>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cstring>
#include <string_view>

namespace audition {
namespace {
constexpr int explorerSection = 32063;
constexpr unsigned autoPlay = 1011, showPeaks = 40015, keepPlaying = 40070;
constexpr unsigned enableAutoPlay = 40035, stopPreview = 1009, zoomFull = 42093;
using FileInfo = bool (*)(char*,int,int*,double*,double*,double*,double*,double*,double*,char*,int);
FileInfo getFile = nullptr;
int (*toggle)(int,int) = nullptr;
std::array<char,32768> fileBuffer{};

bool skipSilence=true;
int minimumSilenceMs{};
uint64_t ticks() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Request {
    HWND explorer = nullptr;
    int row = -1, originalMode = 0;
    std::wstring path;
    double fraction = 0;
    uint64_t deadline = 0;
    unsigned revealAttempts = 0;
};
std::optional<Request> pending;
bool dispatching = false;
using Clock = std::chrono::steady_clock;
struct Display {
    HWND explorer = nullptr;
    std::wstring path;
    double last = -1, anchor = -1;
    bool visible = false, ignoreNext = false;
    bool pauseRequested = false;
    double painted = -1;
    double length = 0, quantum = 0;
    bool reversed = false;
    Clock::time_point updated{}, advanced{};
    std::optional<double> lastBoundary;
    Clock::time_point boundaryAt{};
    unsigned revealAttempts=0;
} display;

void command(HWND explorer, unsigned id) {
    bool prior = dispatching;
    dispatching = true;
    sendCommand(explorer,id);
    dispatching = prior;
}
int mode() {
    for (int id : {int(autoPlay),int(showPeaks),int(keepPlaying)})
        if (toggle(explorerSection,id)==1) return id;
    return 0;
}
void endRequest() {
    if (!pending) return;
    const auto hwnd = pending->explorer;
    const int previous = pending->originalMode;
    pending.reset();
    if (previous && previous != showPeaks && valid(hwnd) && mode()==showPeaks)
        command(hwnd,previous==autoPlay ? enableAutoPlay : previous);
}
std::wstring activePath(int* modeOut=nullptr,double* rateOut=nullptr,double* bpmOut=nullptr,
                        double* selectionBegin=nullptr,double* selectionEnd=nullptr) {
    int fileMode{};
    double a{},b{},pitch{},gain{},rate{},bpm{};
    char extra[16]{};
    if (!getFile || !getFile(fileBuffer.data(),int(fileBuffer.size()),&fileMode,&a,&b,
                             &pitch,&gain,&rate,&bpm,extra,sizeof(extra)) || !fileBuffer[0]) return {};
    if(modeOut) *modeOut=fileMode;
    if(rateOut) *rateOut=rate;
    if(bpmOut) *bpmOut=bpm;
    if(selectionBegin) *selectionBegin=a;
    if(selectionEnd) *selectionEnd=b;
    return decode(fileBuffer.data());
}
bool samePath(const std::wstring& a, const std::wstring& b) {
    return silence::compare(a,b)==0;
}
// The stock transport displays m:ss.mmm or a scalar beat count for media
// with a tempo map. Its displayed duration retains the fractional component
// even when the user selects whole seconds or beats for the current position.
std::optional<double> timeValue(std::wstring_view s) {
    const auto begin=s.find_first_not_of(L" \t"), end=s.find_last_not_of(L" \t");
    if (begin==s.npos) return {};
    s=s.substr(begin,end-begin+1);
    double result=0;
    int parts=0;
    while (!s.empty()) {
        unsigned integer=0;
        size_t n=0;
        while(n<s.size() && s[n]>=L'0' && s[n]<=L'9') {
            if (integer>10000000) return {};
            integer=integer*10+unsigned(s[n++]-L'0');
        }
        if (!n || (parts && integer>=60) || ++parts>3) return {};
        result=result*60+integer;
        s.remove_prefix(n);
        if (s.empty()) return result;
        const wchar_t separator=s.front();
        s.remove_prefix(1);
        if (separator==L':' && !s.empty()) continue;
        if ((separator!=L'.' && separator!=L',') || s.empty()) return {};
        double scale=.1;
        for (wchar_t c:s) {
            if(c<L'0' || c>L'9') return {};
            result+=(c-L'0')*scale; scale*=.1;
        }
        return result;
    }
    return {};
}
struct Reading {
    double fraction, length, quantum;
    bool beats;
};
std::optional<Reading> readClock(HWND explorer) {
    const auto text=clockLabel(explorer);
    std::wstring_view s(text);
    const auto split=s.find(L'/');
    if(split==s.npos) return {};
    const auto lhs=s.substr(0,split),rhs=s.substr(split+1);
    const bool beats=rhs.find(L':')==rhs.npos;
    if((lhs.find(L':')==lhs.npos)!=beats) return {};
    auto pos=timeValue(lhs), len=timeValue(rhs);
    if (!pos || !len || *len<=0) return {};
    const auto decimal=lhs.find_last_of(L".,");
    double step=1.0;
    if(decimal!=lhs.npos) {
        for(size_t i=decimal+1;i<lhs.size() && lhs[i]>=L'0' && lhs[i]<=L'9';++i) step*=0.1;
    }
    return Reading{std::clamp(*pos / *len,0.0,1.0),*len,step / *len,beats};
}
std::optional<LPARAM> previewPoint(HWND explorer,double transport,unsigned& revealAttempts,
                                  std::optional<double> advanceFrom={}) {
    HWND wave=GetDlgItem(explorer,1046);
    PreviewLayout layout;
    if(!previewLayout(explorer,wave,layout)) return {};
    const auto& rect=layout.client;
    const auto& scroll=layout.scroll;
    const double extent=double(scroll.nMax)-scroll.nMin;
    const double position=transport*extent+scroll.nMin;
    const double x=(transport-layout.origin)/layout.width;
    // A span ending at the last sample needs the last accessible client pixel.
    const double endSlop=advanceFrom && transport==1.0 ? 1.0/scroll.nPage : 0;
    if(x<0 || x>1+endSlop) {
        if(!revealAttempts && scroll.nMin>=0 && scroll.nMax<=65535) {
            // Scroll the official viewport to the target, preserving the user's
            // zoom. Re-read its actual geometry on the next UI tick.
            const int right=std::max(scroll.nMin,scroll.nMax-int(scroll.nPage)+1);
            const int pan=static_cast<int>(std::lround(std::clamp(position-scroll.nPage/2.0,
                                                               double(scroll.nMin),double(right))));
            ++revealAttempts;
            panPreview(wave,pan);
        } else if(!advanceFrom && revealAttempts<2) {
            revealAttempts=2;
            command(explorer,zoomFull);
        }
        return {};
    }
    // For an automatic jump, use the last pixel at or before the next attack.
    // A single pixel can represent a sizeable chunk of a long recording.
    const long pixel=advanceFrom ? static_cast<long>(std::floor(x*rect.right)) : std::lround(x*rect.right);
    const int click=std::clamp(static_cast<int>(pixel),0,int(rect.right-1));
    if(advanceFrom && layout.origin+double(click)*layout.width/rect.right<=*advanceFrom)
        return {};
    return MAKELPARAM(click,rect.bottom/2);
}
bool playPoint(HWND explorer,LPARAM where,int originalMode) {
    if(!originalMode) return false;
    // An autoplay-enabled native waveform press seeks and starts in a single
    // gesture. The separate "Play from last seek" command resets a freshly
    // loaded file to zero and must not be used here.
    if(mode()!=autoPlay) command(explorer,enableAutoPlay);
    if(mode()!=autoPlay) {
        if(mode()==showPeaks && originalMode!=showPeaks)
            command(explorer,originalMode==autoPlay ? enableAutoPlay : originalMode);
        return false;
    }
    previewClick(GetDlgItem(explorer,1046),where);
    if(originalMode!=autoPlay) command(explorer,originalMode);
    return true;
}
void serviceRequest(const std::wstring& path,int fileMode) {
    if(!pending) return;
    auto& job=*pending;
    const HWND explorer=job.explorer;
    HWND list=GetDlgItem(explorer,1001);
    if(ticks()>=job.deadline || mode()!=showPeaks ||
       !(ListView_GetItemState(list,job.row,LVIS_SELECTED)&LVIS_SELECTED)) {endRequest();return;}
    if(!samePath(job.path,path)) return;
    const bool reversed=(fileMode&8192)!=0;
    const double transport=reversed ? 1.0-job.fraction : job.fraction;
    auto where=previewPoint(explorer,transport,job.revealAttempts);
    if(!where) return;
    auto wanted=std::move(job.path);
    const int originalMode=job.originalMode;
    pending.reset();
    if(!playPoint(explorer,*where,originalMode)) return;
    auto reading=readClock(explorer);
    const double anchor=reading?reading->fraction:transport;
    display={explorer,wanted,anchor,anchor,true,false};
    // The clicked point carries more precision than an integer transport label.
    display.painted=reading && reading->quantum<.005?anchor:transport;
    display.reversed=(fileMode&8192)!=0;
    if(reading) {
        display.length=reading->length;
        display.quantum=reading->quantum;
    }
    display.updated=display.advanced=Clock::now();
}

bool playBoundary(HWND explorer,LPARAM where,double target) {
    if(!playPoint(explorer,where,mode())) return false;
    // Both a segment click and a silence skip seek to the pixel just before
    // the attack. The native clock can still report the preceding gap there.
    display.lastBoundary=target;
    display.boundaryAt=Clock::now();
    display.revealAttempts=0;
    return true;
}

bool skipAt(HWND explorer,int fileMode,double selectionBegin,double selectionEnd,double actual,
            double fraction,double quantum,Clock::time_point now) {
    if(!skipSilence || pending || GetCapture() || !display.visible || display.pauseRequested) return false;
    const bool reversed=(fileMode&8192)!=0;
    const auto gap=silence::gapAt(display.path,reversed ? 1.0-fraction : fraction,minimumSilenceMs);
    if(!gap) { display.revealAttempts=0; return false; }
    double target=reversed ? 1.0-gap->begin : gap->end;
    if((fileMode&(128|256)) && selectionBegin>=0 && selectionEnd<=1 && selectionBegin<selectionEnd) {
        const double end=reversed ? 1.0-selectionBegin : selectionEnd;
        const double begin=reversed ? 1.0-selectionEnd : selectionBegin;
        if(fraction<begin || fraction>=end) return false;
        target=std::min(target,end);
    }
    if(target<=fraction || target<=actual) return false;
    if(display.lastBoundary==target &&
       now-display.boundaryAt<std::chrono::milliseconds(400)) return false;
    // At EOF, let the stock transport finish or loop from the last pixel.
    // Only seek when that pixel can actually make meaningful progress.
    if(target==1.0 && target-actual<=std::min(quantum,.001)) return false;
    auto where=previewPoint(explorer,target,display.revealAttempts,fraction);
    return where && playBoundary(explorer,*where,target);
}
}

bool PreviewLayout::setRange(double begin,double end) {
    if(!(begin>=0 && begin<end && end<=1)) return false;
    // The bar can lag after a reset and stops updating when hidden. Use
    // MEpeaks' exact bounds for drawing and clicks. Only panning needs
    // integer scroll units and the minimum thumb size.
    origin=begin;
    width=end-begin;
    const int extent=client.right;
    const int first=int(begin*extent);
    const int page=std::min(extent,std::max(20,int(end*extent)-first));
    scroll.nMin=0;
    scroll.nMax=extent;
    scroll.nPage=page;
    scroll.nPos=std::min(first,extent-page);
    return true;
}

bool playSegment(HWND explorer,double transport) {
    unsigned attempts=0;
    auto where=previewPoint(explorer,transport,attempts, -1.);
    if(!where && attempts) where=previewPoint(explorer,transport,attempts, -1.);
    if(!where) {
        command(explorer,zoomFull);
        where=previewPoint(explorer,transport,attempts, -1.);
    }
    return where && playBoundary(explorer,*where,transport);
}
bool seekOverview(HWND explorer,double transport) {
    if(!toggle || !valid(explorer))return false;
    // Hidden ME scrollbars retain the last visible range even after zooming.
    // Refresh that range synchronously and restore the option before returning
    // to the message loop, keeping the zoom and the native seek behavior.
    constexpr unsigned scrollbars=42169;
    const bool hidden=toggle(explorerSection,scrollbars)==0;
    if(hidden)command(explorer,scrollbars);
    bool played=playSegment(explorer,transport);
    if(hidden && toggle(explorerSection,scrollbars)==1)command(explorer,scrollbars);
    return played;
}
std::wstring previewSource(HWND explorer,bool& reversed,double* begin,double* end,Timing* timing) {
    if(!valid(explorer)) return {};
    int mode{};
    double a{},b{};
    auto path=activePath(&mode,nullptr,nullptr,&a,&b);
    if(begin)*begin=a;
    if(end)*end=b;
    reversed=(mode&8192)!=0;
    if(timing && !path.empty()){
        *timing={};
        if(auto clock=readClock(explorer)){
            timing->fraction=clock->fraction;
            if(!clock->beats)timing->seconds=clock->length;
        }
        if(mode&(128|256))timing->selection(a,b,reversed);
    }
    return path;
}
bool init(void* (*getFunc)(const char*)) {
    if(!getFunc) return false;
    getFile=reinterpret_cast<FileInfo>(getFunc("MediaExplorerGetLastPlayedFileInfo"));
    toggle=reinterpret_cast<decltype(toggle)>(getFunc("GetToggleCommandStateEx"));
    configureScroll(getFunc);
    return getFile && toggle;
}
std::optional<int> activeSilenceMinimum() {
    return skipSilence?std::optional<int>(minimumSilenceMs):std::nullopt;
}
void setSilenceThreshold(int db) {
    silence::setThresholdDb(db);
    display.lastBoundary.reset();
    display.revealAttempts=0;
}
void setMinimumSilence(int ms) {
    minimumSilenceMs=ms;
    display.lastBoundary.reset();
    display.revealAttempts=0;
}
void setSkipSilence(bool enabled) {
    skipSilence=enabled;
    display.lastBoundary.reset();
    display.revealAttempts=0;
    if(!enabled) silence::setPreview({});
}

bool autoPlayEnabled() {
    if(!toggle) return false;
    if(pending && mode()==showPeaks) return pending->originalMode==autoPlay;
    return toggle(explorerSection,autoPlay)==1;
}
bool doubleClickPreviews() {return toggle && toggle(explorerSection,40066)==1;}
std::optional<Cursor> pendingSeek(HWND explorer) {
    if(!pending || pending->explorer!=explorer || ticks()>=pending->deadline)return {};
    return Cursor{pending->path,pending->fraction};
}
void cancelSeek() { endRequest(); }

bool seek(HWND explorer,int row,const std::wstring& path,double fraction) {
    if(!getFile || !toggle || !valid(explorer) || path.empty() || !std::isfinite(fraction))
        return false;
    HWND list=GetDlgItem(explorer,1001);
    if(row<0 || row>=ListView_GetItemCount(list)) return false;
    endRequest();
    int old=mode();
    if(!old) return false;
    if(old!=showPeaks) command(explorer,showPeaks);
    if(mode()!=showPeaks) return false;
    pending=Request{explorer,row,old,path,std::clamp(fraction,0.0,1.0),ticks()+4000,false};
    command(explorer,stopPreview);
    SetFocus(list);
    if (!samePath(activePath(),path) || ListView_GetSelectedCount(list)!=1 ||
        ListView_GetNextItem(list,-1,LVNI_SELECTED)!=row) {
        selectRow(list,row);
    }
    int currentMode=0;
    auto pathNow=activePath(&currentMode);
    serviceRequest(pathNow,currentMode);
    return true;
}

std::optional<Cursor> cursor(HWND explorer) {
    if(!getFile || !toggle || !valid(explorer)) {endRequest();return {};}
    int fileMode=0;
    double rate{},bpm{},selectionBegin{},selectionEnd{};
    auto path=activePath(&fileMode,&rate,&bpm,&selectionBegin,&selectionEnd);
    if(pending && pending->explorer==explorer) serviceRequest(path,fileMode);
    if(path.empty()) {display={};silence::setPreview({});return {};}
    if(skipSilence) silence::setPreview(path);
    auto reading=readClock(explorer);
    if(!reading) return {};
    const auto now=Clock::now();
    const bool reversed=(fileMode&8192)!=0;
    const double actual=reading->fraction, quantum=reading->quantum;
    if(display.explorer!=explorer || !samePath(display.path,path)) {
        display={explorer,path,actual,actual,false,false};
        display.painted=actual;
        display.length=reading->length;
        display.quantum=quantum;
        display.reversed=reversed;
        display.updated=display.advanced=now;
        return {};
    }
    const double elapsed=std::chrono::duration<double>(now-display.updated).count();
    const double secondsSinceChange=std::chrono::duration<double>(now-display.advanced).count();
    const double rateInUnits=(rate>0 && std::isfinite(rate)?rate:1.0)
        *(reading->beats && bpm>0 && std::isfinite(bpm)?bpm/60.0:1.0);
    const double speed=rateInUnits/reading->length;
    const bool formatChanged=reading->length!=display.length || quantum!=display.quantum;
    const bool directionChanged=reversed!=display.reversed;
    if(directionChanged) display.lastBoundary.reset();
    const bool changed=actual!=display.last;
    if(display.ignoreNext) {
        display.ignoreNext=false;
        display.painted=actual;
    } else if(changed && !formatChanged) {
        // At natural end Explorer jumps back to the seek marker. Explicit stop
        // is handled by its WM_COMMAND immediately; pause holds the real clock.
        const bool ended=actual<display.last && !directionChanged && !display.pauseRequested &&
            toggle(explorerSection,1068)==0 &&
            ((display.last>.9 && actual<.002) || std::abs(actual-display.anchor)<std::max(.0001,quantum*.51));
        display.visible=!ended;
    } else if(!changed && !display.pauseRequested && !formatChanged &&
              secondsSinceChange>std::max(.25,quantum/speed+.20)) {
        // The clock can stay on one value at the end of a short or quantized
        // preview. Stop extrapolating once another update should have arrived.
        display.visible=false;
    }
    if(changed || formatChanged || directionChanged) display.advanced=now;
    if(display.pauseRequested || directionChanged || (changed && !formatChanged && actual<display.last) ||
       std::abs(actual-display.painted)>2*quantum+speed*.25) {
        display.painted=actual;
    } else if(display.visible && !formatChanged) {
        // Align to the native clock while filling in intermediate frames.
        // Tolerate its quantization without stepping backward during playback.
        const double lead=std::max(quantum,speed*.10);
        const double next=std::clamp(display.painted+elapsed*speed,std::max(0.,actual-quantum),
            std::min(1.,actual+lead));
        display.painted=std::max(display.painted,next);
    }
    display.updated=now;
    display.length=reading->length;
    display.quantum=quantum;
    display.last=actual;
    display.reversed=reversed;
    if(!display.visible) return {};
    // For a whole-second/beat readout, allow the continuously running clock
    // to advance inside a reported tick. Do not project through the next tick.
    const double skipPosition=quantum>speed*.08
        ? std::clamp(display.painted,actual,std::min(1.0,actual+quantum*.5)) : actual;
    if(!formatChanged && !directionChanged && skipAt(explorer,fileMode,selectionBegin,selectionEnd,
                                                   actual,skipPosition,quantum,now)) {
        if(auto sought=readClock(explorer); sought && sought->fraction>actual)
            display.last=display.painted=sought->fraction;
        display.advanced=now;
    }
    // The native display advances in the selected playback direction.
    // Thumbnails always retain original on-disk sample order.
    return Cursor{std::move(path),reversed ? 1.0-display.painted : display.painted};
}

void observeCommand(HWND explorer,unsigned id) {
    if(dispatching) return;
    if(pending && pending->explorer==explorer &&
       (id==stopPreview || id==autoPlay || id==showPeaks || id==keepPlaying ||
        id==40035 || id==40036 || id==40016)) endRequest();
    if(display.explorer==explorer && (id==stopPreview || id==40016)) {
        display.visible=false;
        display.ignoreNext=true;
    }
    if(display.explorer==explorer) {
        if(id==1010 || id==40025) display.pauseRequested=!display.pauseRequested;
        else if(id==1008 || id==stopPreview || id==40016 || id==40027) display.pauseRequested=false;
    }
}
void reset() {endRequest();display={};silence::setPreview({});}
}
