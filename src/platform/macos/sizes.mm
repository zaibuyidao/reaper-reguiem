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
    void update(int row,CGFloat size) {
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
CGFloat originalZoom{};
void updateSidebar(int text,int arrow) {
    auto scroll=sidebar.view.enclosingScrollView;
    if(!originalZoom || !scroll) {
        sidebar.update(0,text);
        return;
    }
    // AppKit hides disclosure controls below native magnification. Counter-
    // scale the cell font to keep the requested text size at every zoom.
    CGFloat factor=std::max(CGFloat(1),CGFloat(arrow)/defaults[3]);
    CGFloat zoom=originalZoom*factor;
    NSRect visible=sidebar.view.visibleRect;
    sidebar.update(0,text || factor!=1?(text?text:defaults[2])/factor:0);
    if(scroll.magnification!=zoom)
        [scroll setMagnification:zoom centeredAtPoint:visible.origin];
}
Values active{};
}
void attach(HWND e,HWND list) {
    defaults[1]=files.init(list);
    defaults[0]=int(std::lround(files.height+files.view.intercellSpacing.height));
    defaults[2]=sidebar.init(GetDlgItem(e,1000));
    defaults[3]=12;
    if(defaults[2]>0 && [sidebar.view isKindOfClass:NSOutlineView.class])
        originalZoom=sidebar.view.enclosingScrollView.magnification;
    apply(saved);
}
void apply(const Values& v) {
    if(v[0]!=active[0] || v[1]!=active[1])files.update(v[0],v[1]);
    if(v[2]!=active[2] || v[3]!=active[3])updateSidebar(v[2],v[3]);
    active=v;
}
void detach() {
    if(originalZoom && active[3])updateSidebar(0,0);
    originalZoom=0;
    files.release();sidebar.release();active={};
}
}
