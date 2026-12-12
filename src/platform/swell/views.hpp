#pragma once
#include "module.hpp"
#include "segments.hpp"
#include "peaks.hpp"
#include <optional>

namespace media {
struct Cell {
    int row;
    RECT rect;
    const requiem::Waveform* data;
    int color;
    int cursor;
};
struct Drawing {
    std::vector<Cell> cells;
    std::vector<Block> blocks;
    int height{}, playColor{};
    std::optional<silence::Span> selected;
};
Drawing drawing(bool preview);
bool clickRow(int x,int y,bool twice);
void installViews(HWND list,HWND wave);
void removeViews();
void repaint(bool rows,bool preview);
void painted(HWND wave);
void columnOrder(std::vector<int>& order, int position);
int columnPosition(const std::vector<int>& order,int column);
void editsChanged(HWND explorer);
}
