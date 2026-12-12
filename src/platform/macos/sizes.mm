#import <Cocoa/Cocoa.h>
#include "sizes.hpp"
#include <cmath>

namespace media::sizes {
namespace {
struct Table {
    NSTableView* view{};
    NSMapTable<NSCell*,NSFont*>* fonts{};
    CGFloat height{};
    int init(HWND hwnd) {
        if(![(id)hwnd isKindOfClass:NSTableView.class])return 0;
        view=[(NSTableView*)hwnd retain];
        fonts=[[NSMapTable weakToStrongObjectsMapTable] retain];
        height=view.rowHeight;
        NSCell* first=view.tableColumns.firstObject.dataCell;
        return int(std::lround(first.font.pointSize));
    }
    void update(int row,int size) {
        if(!view)return;
        CGFloat required=0;
        for(NSTableColumn* column in view.tableColumns) {
            NSCell* cell=column.dataCell;
            if(!cell || !cell.font)continue;
            NSFont* base=[fonts objectForKey:cell];
            if(!base) {
                base=cell.font;
                [fonts setObject:base forKey:cell];
            }
            NSFont* next=size?[NSFontManager.sharedFontManager convertFont:base toSize:size]:base;
            if(next)cell.font=next;
            required=std::max(required,std::ceil(cell.font.ascender-cell.font.descender));
        }
        // NSTableView adds the intercell gap to rowHeight for the actual row.
        CGFloat content=row?CGFloat(row)-view.intercellSpacing.height:height;
        view.rowHeight=(size || row)?std::max(required,content):height;
        [view setNeedsDisplay:YES];
    }
    void release() {
        if(fonts.count)update(0,0);
        [fonts release];[view release];
        fonts=nil;view=nil;
    }
} files,sidebar;
Values active{};
}
void attach(HWND e,HWND list) {
    defaults[1]=files.init(list);
    defaults[0]=int(std::lround(files.height+files.view.intercellSpacing.height));
    defaults[2]=sidebar.init(GetDlgItem(e,1000));
    apply(saved);
}
void apply(const Values& v) {
    if(v[0]!=active[0] || v[1]!=active[1])files.update(v[0],v[1]);
    if(v[2]!=active[2])sidebar.update(0,v[2]);
    active=v;
}
void detach() {
    files.release();sidebar.release();active={};
}
}
