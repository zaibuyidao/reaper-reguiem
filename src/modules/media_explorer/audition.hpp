#pragma once
#include "reaper_plugin.h"
#include "preview_timing.hpp"
#include <optional>
#include <string>

// Called only on REAPER's UI thread. The existing Explorer owns the preview.
namespace audition {
struct Cursor {
    std::wstring path;
    double fraction;
};
bool init(void* (*getFunc)(const char*));
struct PreviewLayout {
    RECT client{};
    SCROLLINFO scroll{sizeof(SCROLLINFO),SIF_ALL};
    double origin{},width{};
    bool setRange(double begin,double end);
};
bool previewLayout(HWND explorer,HWND wave,PreviewLayout& layout);
std::wstring previewSource(HWND explorer,bool& reversed,double* begin=nullptr,double* end=nullptr,
                           Timing* timing=nullptr);
bool playSegment(HWND explorer,double transport);
bool seekOverview(HWND explorer,double transport);
bool forwardingClick(HWND wave);
void setSkipSilence(bool enabled);
void setMinimumSilence(int ms);
void setSilenceThreshold(int db);
std::optional<int> activeSilenceMinimum();
bool autoPlayEnabled();
bool doubleClickPreviews();
bool seek(HWND explorer, int row, const std::wstring& absolutePath, double fraction);
std::optional<Cursor> pendingSeek(HWND explorer);
void cancelSeek();
std::optional<Cursor> cursor(HWND explorer);
void observeCommand(HWND explorer, unsigned command);
void reset();
}
