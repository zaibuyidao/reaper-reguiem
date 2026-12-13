#pragma once
#include "module.hpp"
#include "artwork.hpp"
#include "segments.hpp"
#include "waveform_mask.hpp"
#include <optional>

namespace media {
inline requiem::WaveformMasks waveformMasks;
struct Cell {
    int row;
    RECT rect;
    const requiem::Waveform* data;
    int color;
    int cursor;
};
struct PictureCell { RECT rect; covers::Picture image; };
struct Drawing {
    std::vector<PictureCell> pictures;
    std::vector<Cell> cells;
    std::vector<Block> blocks;
    int height{}, playColor{};
    std::optional<int> gridColor;
    std::optional<silence::Span> selected;
};
Drawing drawing(bool preview);
bool extendHeaderMenu(HMENU root);
bool clickRow(int x,int y,bool twice);
void installViews(HWND list,HWND wave);
void removeViews();
void repaint(bool rows,bool preview);
void painted(HWND wave);
void columnOrder(std::vector<int>& order, int position);
int columnPosition(const std::vector<int>& order,int column);
void editsChanged(HWND explorer);
}
