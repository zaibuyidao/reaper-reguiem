#import <Cocoa/Cocoa.h>
#include "sizes.hpp"
#include <cmath>

// SWELL supplies one native outline column. Keep disclosure and selection
// native and use the visible width for the second, right-aligned label.
@interface RequiemUcsCell : NSTextFieldCell
@end
@implementation RequiemUcsCell
- (void)drawInteriorWithFrame:(NSRect)frame inView:(NSView*)view {
    NSString* value=self.stringValue;
    NSRange divider=[value rangeOfString:@"\t"];
    // Use the same vertical alignment for categories without a CatID.
    BOOL paired=divider.location!=NSNotFound;
    NSString* leftText=paired?[value substringToIndex:divider.location]:value;
    NSString* rightText=paired?[value substringFromIndex:NSMaxRange(divider)]:nil;
    NSFont* font=self.font ?: [NSFont systemFontOfSize:NSFont.systemFontSize];
    NSColor* primary=self.highlighted?NSColor.selectedControlTextColor:NSColor.labelColor;
    NSColor* secondary=self.highlighted?primary:NSColor.secondaryLabelColor;
    auto style=[[[NSMutableParagraphStyle alloc] init] autorelease];
    style.lineBreakMode=NSLineBreakByTruncatingTail;
    NSDictionary* attributes=@{NSFontAttributeName:font,NSParagraphStyleAttributeName:style,
                               NSForegroundColorAttributeName:primary};
    CGFloat left=NSMinX(frame)+2,right=NSMaxX(view.visibleRect)-6;
    CGFloat available=right-left-(paired?6:0);
    if(available<=0)return;
    CGFloat h=ceil([leftText sizeWithAttributes:attributes].height);
    CGFloat y=floor(NSMidY(frame)-h/2);
    CGFloat width=paired?std::min(ceil([rightText sizeWithAttributes:attributes].width)+2,
                     std::max(available/2,available-ceil([leftText sizeWithAttributes:attributes].width)-2)):0;
    [leftText drawInRect:NSMakeRect(left,y,available-width,h) withAttributes:attributes];
    if(!paired)return;
    style.alignment=NSTextAlignmentRight;
    [rightText drawInRect:NSMakeRect(right-width,y,width,h)
             withAttributes:@{NSFontAttributeName:font,NSParagraphStyleAttributeName:style,
                              NSForegroundColorAttributeName:secondary}];
}
@end

namespace media::sizes {
namespace {
struct Table {
    NSTableView* view{};
    NSMapTable<NSCell*,NSFont*>* fonts{};
    CGFloat height{},originalZoom{};
    int init(HWND hwnd) {
        if(![(id)hwnd isKindOfClass:NSTableView.class])return 0;
        view=[(NSTableView*)hwnd retain];
        fonts=[[NSMapTable weakToStrongObjectsMapTable] retain];
        height=view.rowHeight;
        if([view isKindOfClass:NSOutlineView.class])
            originalZoom=view.enclosingScrollView.magnification;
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
        fonts=nil;view=nil;originalZoom=0;
    }
} files,sidebar,ucs;
void updateSidebar(Table& sidebar,int text,int arrow) {
    auto scroll=sidebar.view.enclosingScrollView;
    if(!sidebar.originalZoom || !scroll) {
        sidebar.update(0,text);
        return;
    }
    // AppKit hides disclosure controls below native magnification. Counter-
    // scale the cell font to keep the requested text size at every zoom.
    CGFloat factor=std::max(CGFloat(1),CGFloat(arrow)/defaults[3]);
    CGFloat zoom=sidebar.originalZoom*factor;
    NSRect visible=sidebar.view.visibleRect;
    sidebar.update(0,text || factor!=1?(text?text:defaults[2])/factor:0);
    if(scroll.magnification!=zoom)
        [scroll setMagnification:zoom centeredAtPoint:visible.origin];
}
Values active{};
}
void setUcsTree(HWND tree) {
    ucs.release();
    if(tree){
        ucs.init(tree);
        if([ucs.view isKindOfClass:NSOutlineView.class]){
            auto outline=(NSOutlineView*)ucs.view;
            auto column=outline.outlineTableColumn;
            auto cell=[[[RequiemUcsCell alloc] initTextCell:@""] autorelease];
            cell.font=[column.dataCell font];
            cell.wraps=NO;
            cell.lineBreakMode=NSLineBreakByTruncatingTail;
            column.dataCell=cell;
            column.resizingMask=NSTableColumnAutoresizingMask;
            outline.columnAutoresizingStyle=NSTableViewLastColumnOnlyAutoresizingStyle;
            auto gap=outline.intercellSpacing;
            gap.width+=2*outline.indentationPerLevel;
            outline.intercellSpacing=gap;
            outline.indentationMarkerFollowsCell=NO;
            outline.indentationPerLevel=0;
        }
        updateSidebar(ucs,active[2],active[3]);
    }
}
void attach(HWND e,HWND list) {
    defaults[1]=files.init(list);
    defaults[0]=int(std::lround(files.height+files.view.intercellSpacing.height));
    defaults[2]=sidebar.init(GetDlgItem(e,1000));
    defaults[3]=12;
    apply(saved);
}
void apply(const Values& v) {
    if(v[0]!=active[0] || v[1]!=active[1])files.update(v[0],v[1]);
    if(v[2]!=active[2] || v[3]!=active[3]){
        updateSidebar(sidebar,v[2],v[3]);
        updateSidebar(ucs,v[2],v[3]);
    }
    active=v;
}
void detach() {
    if(sidebar.originalZoom && active[3])updateSidebar(sidebar,0,0);
    files.release();sidebar.release();active={};
}
}
