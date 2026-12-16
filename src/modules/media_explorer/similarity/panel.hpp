#pragma once
#include "../similarity.hpp"
#include "process.hpp"
#include "results.hpp"
#include "peaks.hpp"
#include <algorithm>
#include <chrono>
#include <optional>
#include <vector>

namespace media::similarity {
struct Reference {
    std::wstring file;
    double start{},end{};
    bool selected{};
    std::wstring label() const;
};
struct Panel {
    HWND owner{},window{};
    std::vector<Reference> refs;
    int anchor{},first{},limit=100,bar=22,playing=-1;
    std::string scope,message,prompt;
    bool paused{},wavePressed{};
    double elapsed{},duration{};
    bool matchAll{},gpu{},combine{};
    int textWeight=30;
    std::chrono::steady_clock::time_point reweightAt{};
    requiem::PeakCache peaks;
    Worker worker;
    int selected() const;
    void redraw();
    void add(std::vector<Reference> inputs);
    void select(int index,bool ctrl,bool shift);
    void remove(int index);
    void search();
    void togglePlayback(int index,std::optional<double> seek={});
    void stopPlayback();
    void redrawTransport();
    void tick();
    void setupMenu();
    void setLimit(int value);
};
inline Panel pane;
void closeResults();
inline int (*theme)(const char*,int);
inline constexpr unsigned settings=0xe7c3,updateCurrent=settings+1,updateAll=settings+2,
    rebuildAll=settings+3,cancelJob=settings+4;
struct Metrics {
    int w,h,b,top,bottom,footer,pitch,count,divider;
    explicit Metrics(HWND window);
    RECT strip(int slot) const {
        int y=top+slot*pitch;
        return {3,y,w-4,y+pitch-3};
    }
    int sliderTop() const {return 4*b+15;}
    int weightLabelWidth() const {return std::min(3*b,w/3);}
    int audioSearchRight() const {return std::min(4*b+3,divider-3);}
    bool retry() const {return !pane.combine && !pane.worker.busy && !results::active() && pane.selected()>0;}
};
using Scopes=std::vector<std::pair<std::string,std::string>>;
Scopes databaseChoices();
void createControls();
void syncControls();
void chooseDatabase();
void clearPrompt();
void checkTranslation();
void controlCommand(WPARAM w);
void weightChanged();
std::vector<std::string> choose(bool python);
void addFiles();
void handleDrop(HDROP drop);
}
