#import <Cocoa/Cocoa.h>
#include "views.hpp"

@interface RequiemWaveView : NSView
@property(nonatomic) BOOL preview;
@end
@implementation RequiemWaveView
- (BOOL)isFlipped {return YES;}
- (NSView*)hitTest:(NSPoint)p {return nil;}
- (BOOL)isOpaque {return NO;}
- (void)drawRect:(NSRect)dirty {
    auto d=media::drawing(self.preview);
    for(auto& block:d.blocks) {
        bool selected=d.selected && d.selected->begin==block.span.begin;
        [[NSColor.controlAccentColor colorWithAlphaComponent:selected?.46:.22] setFill];
        NSRectFillUsingOperation(NSMakeRect(block.left,1,block.right-block.left,d.height-1),NSCompositingOperationSourceOver);
    }
    auto ink=[](int c){
        [[NSColor colorWithSRGBRed:GetRValue(c)/255. green:GetGValue(c)/255. blue:GetBValue(c)/255. alpha:1.] setFill];
    };
    for(auto& cell:d.cells){
        auto r=cell.rect;
        if(!cell.data || !NSIntersectsRect(dirty,NSMakeRect(r.left,r.top,r.right-r.left,r.bottom-r.top)))continue;
        if([[(NSTableView*)self.superview selectedRowIndexes] containsIndex:cell.row] &&
           self.window.firstResponder==self.superview)[NSColor.selectedControlTextColor setFill];
        else [NSColor.labelColor setFill];
        NSBezierPath* path=[NSBezierPath bezierPath];
        for(int x=r.left;x<r.right;++x){
            auto [a,b]=requiem::amplitude(cell.data,x-r.left,r.right-r.left,r.bottom-r.top);
            [path appendBezierPathWithRect:NSMakeRect(x,r.top+a,1,b-a+1)];
        }
        [path fill];
        if(cell.cursor>=0){ink(d.playColor);NSRectFill(NSMakeRect(cell.cursor,r.top,1,r.bottom-r.top));}
    }
}
@end

namespace media {
namespace {
RequiemWaveView *tableLayer,*previewLayer;
id monitor;
bool held;
RequiemWaveView* overlay(HWND h,bool preview) {
    NSView* host=(NSView*)h;
    auto layer=[[RequiemWaveView alloc] initWithFrame:host.bounds];
    layer.preview=preview;
    layer.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    [host addSubview:layer];
    return layer;
}
}
void installViews(HWND list,HWND wave){
    tableLayer=overlay(list,false);
    previewLayer=overlay(wave,true);
    monitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown|NSEventMaskLeftMouseUp|NSEventMaskLeftMouseDragged
        handler:^NSEvent*(NSEvent* event) {
            NSView* table=tableLayer.superview;
            if(!table || event.window!=table.window)return event;
            if(event.type==NSEventTypeLeftMouseDown) {
                held=false;
                if(event.modifierFlags&(NSEventModifierFlagShift|NSEventModifierFlagControl|NSEventModifierFlagCommand))return event;
                NSPoint p=[table convertPoint:event.locationInWindow fromView:nil];
                if(NSPointInRect(p,table.visibleRect))held=clickRow(int(p.x),int(p.y),event.clickCount>1);
            }
            if(!held)return event;
            if(event.type==NSEventTypeLeftMouseUp)held=false;
            return nil;
        }];
}
void removeViews(){
    if(monitor)[NSEvent removeMonitor:monitor];
    monitor=nil;held=false;
    [tableLayer removeFromSuperview];[tableLayer release];tableLayer=nil;
    [previewLayer removeFromSuperview];[previewLayer release];previewLayer=nil;
}
void repaint(bool rows,bool preview) {
    if(rows)[tableLayer setNeedsDisplayInRect:tableLayer.visibleRect];
    if(preview)[previewLayer setNeedsDisplay:YES];
}
void painted(HWND){}
void editsChanged(HWND e){
    for(int id:{1455,1456})
        SendMessage(e,WM_COMMAND,MAKEWPARAM(id,EN_CHANGE),LPARAM(GetDlgItem(e,id)));
}
void columnOrder(std::vector<int>& order,int pos){
    for(size_t i=0;i+1<order.size();i++)if(order[i]>=pos)++order[i];
    order.back()=pos;
}
int columnPosition(const std::vector<int>& order,int col){return order[col];}
}
