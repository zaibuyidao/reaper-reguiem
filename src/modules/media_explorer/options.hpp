#pragma once
#include <iterator>
#include <string>
namespace media {
constexpr unsigned toggleWaveformId = 0xe741;
constexpr unsigned toggleSilenceId = 0xe742;
constexpr unsigned toggleSegmentsId = 0xe743;
struct SilenceMinimum { int ms; const wchar_t* label; };
constexpr SilenceMinimum minima[]={
    {100,L"100 ms"},{200,L"200 ms"},{300,L"300 ms"},{400,L"400 ms"},{500,L"500 ms"},
    {600,L"600 ms"}
};
constexpr unsigned toggleFromStartId=0xe74e;
constexpr unsigned firstGapId=toggleFromStartId+1;
// Keep unrelated commands stable when duration presets change.
constexpr unsigned sizesId=0xe75a;
static_assert(firstGapId+std::size(minima)<sizesId);
inline unsigned savedGapIndex(const char* value) {
    const std::string saved(value?value:"");
    if(saved=="0") return 0; // Explicit "Any detected silence".
    for(unsigned i=0;i<std::size(minima);++i)
        if(std::to_string(minima[i].ms)==saved) return i+1;
    // The retired 1 to 5 second presets map to the closest available duration.
    if(saved=="1000" || saved=="2000" || saved=="3000" || saved=="4000" || saved=="5000")
        return std::size(minima);
    return 1; // 100 ms for new profiles and unrecognized settings.
}
constexpr unsigned toggleArtworkId=sizesId+1;
constexpr unsigned sortArtworkId=sizesId+2;
constexpr unsigned previewArtworkId=sortArtworkId+1;
constexpr char previewArtworkKey[]="ShowArtworkInPreview";
constexpr unsigned previewPathId=previewArtworkId+1;
constexpr char previewPathKey[]="ShowPreviewFilePath";
constexpr unsigned computerTreeId=previewPathId+1;
constexpr unsigned fileGridId=computerTreeId+1;
constexpr unsigned searchTagsId=fileGridId+1;
constexpr unsigned checkUcsId=searchTagsId+1;
constexpr unsigned rightSidebarId=0xe790;
constexpr unsigned previewRadarId=rightSidebarId+1;
constexpr unsigned enableTabsId=0xe79a;
constexpr unsigned savedSearchesId=0xe79b;
constexpr unsigned firstThresholdId=0xe7a0;
constexpr char thresholdKey[]="SilenceThresholdDb";
constexpr int silenceThresholds[]={-90,-80,-70,-60,-50,-40};
inline bool isThresholdCommand(unsigned id) {
    return id>=firstThresholdId && id-firstThresholdId<std::size(silenceThresholds);
}
inline unsigned savedThresholdIndex(const char* value) {
    if(value)for(unsigned i=1;i<std::size(silenceThresholds);++i)
        if(std::to_string(silenceThresholds[i])==value)return i;
    return 0;
}
constexpr char previewRadarKey[]="ShowRadarInPreview";
// Retain the setting from the horizontal-only preview build.
constexpr char fileGridKey[]="ShowFileListRowSeparators";
}
