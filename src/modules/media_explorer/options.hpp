#pragma once
#include <iterator>
namespace media {
constexpr unsigned toggleWaveformId = 0xe741;
constexpr unsigned toggleSilenceId = 0xe742;
constexpr unsigned toggleSegmentsId = 0xe743;
constexpr unsigned firstMinimumId = 0xe744;
struct SegmentMinimum { int ms; const wchar_t* label; };
constexpr SegmentMinimum minima[]={
    {100,L"100 ms"},{200,L"200 ms"},{300,L"300 ms"},{400,L"400 ms"},{500,L"500 ms"},
    {1000,L"1 s"},{2000,L"2 s"},
    {3000,L"3 s"},{4000,L"4 s"},{5000,L"5 s"}
};
constexpr unsigned defaultMinimum=5;
constexpr unsigned toggleFromStartId=firstMinimumId+std::size(minima);
constexpr unsigned firstGapId=toggleFromStartId+1;
constexpr unsigned sizesId=firstGapId+std::size(minima)+1;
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
constexpr char previewRadarKey[]="ShowRadarInPreview";
// Retain the setting from the horizontal-only preview build.
constexpr char fileGridKey[]="ShowFileListRowSeparators";
}
