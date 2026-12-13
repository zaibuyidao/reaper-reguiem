#pragma once
#include "artwork.hpp"
#include "metadata_match.hpp"
#include <chrono>

namespace requiem { class RowResolver; }
namespace media::right_sidebar {
struct Viewport {
    static constexpr int header=1;
    int offset{},limit{},height{},width{};
    void size(HWND panel);
    void extent(HWND panel,int pixels);
#ifndef _WIN32
    RECT thumb() const;
#endif
};

class MetadataPanel : public Viewport {
public:
    void update(HWND panel,HWND list,requiem::RowResolver& rows);
    void paint(HWND panel,HDC dc,int bg,int fg);
    int hit(int x,int y) const;
    void click(HWND owner,int index);
    void hide();
    void resize(HWND panel);
    bool invalid=true;
    int pressed=-1;
private:
    struct Field {
        int column;
        std::wstring label,value;
        bool operator==(const Field& b) const {
            return column==b.column && label==b.label && value==b.value;
        }
    };
    struct Line {
        int field,top,width;
        std::wstring text;
    };
    void read(HWND list,int row,const std::wstring& file);
    void layout(HWND panel,HDC dc);
    struct Scan {
        int field=-1,row{},count{};
        bool checking=false;
        MetadataMatch matches;
    } scan;
    void advance(HWND panel,HWND list);
    void submit(HWND owner,int index,const std::wstring& expression);
    std::wstring notice;
    std::vector<Field> fields;
    std::vector<Line> lines;
    std::wstring path;
    covers::Picture picture;
    std::chrono::steady_clock::time_point check{},noticeUntil{};
    int selected=-1,hover=-1,lineHeight{};
    bool reflow=true;
};
}
