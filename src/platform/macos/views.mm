#import <Cocoa/Cocoa.h>
#include "views.hpp"
#include "columns.hpp"

namespace media::sidebar {
void deselectUcs(HWND tree){
    [(NSOutlineView*)tree deselectAll:nil];
}
}
namespace media::ucs {
HWND metadataDialog(){
    return (HWND)NSApp.modalWindow.contentView;
}
}

void covers::paint(HDC,const Image& image,RECT r){
    auto data=CGDataProviderCreateWithData(nullptr,image.pixels.data(),image.pixels.size()*4,nullptr);
    auto space=CGColorSpaceCreateDeviceRGB();
    auto cg=CGImageCreate(image.w,image.h,8,32,image.w*4,space,
        kCGBitmapByteOrder32Little|kCGImageAlphaPremultipliedFirst,data,nullptr,true,kCGRenderingIntentDefault);
    CGColorSpaceRelease(space);CGDataProviderRelease(data);
    if(!cg)return;
    auto ctx=NSGraphicsContext.currentContext.CGContext;
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx,r.left,r.bottom);
    CGContextScaleCTM(ctx,1,-1);
    CGContextDrawImage(ctx,CGRectMake(0,0,r.right-r.left,r.bottom-r.top),cg);
    CGContextRestoreGState(ctx);
    CGImageRelease(cg);
}

@interface RequiemWaveView : NSView
@property(nonatomic) BOOL preview;
@end
@implementation RequiemWaveView
- (void)columnAction:(NSMenuItem*)item {
    if(self.superview)PostMessage(GetParent((HWND)self.superview),WM_COMMAND,item.tag,0);
}
- (void)menuTracking:(NSNotification*)event {
    NSMenu* root=event.object;
    if(![root isKindOfClass:NSMenu.class] || ![root itemWithTag:42172] ||
       !media::extendHeaderMenu((HMENU)root))return;
    // The context menu returns a command to REAPER. Give just the added
    // items a separate target, leaving all of Apple's native items intact.
    for(NSMenuItem* parent in root.itemArray){
        for(NSMenuItem* item in parent.submenu.itemArray){
            bool ours=item.tag==media::sortArtworkId;
            for(auto& c:media::extras)ours|=item.tag==c.command;
            if(ours){
                item.target=self;item.action=@selector(columnAction:);
            }
        }
    }
}
- (BOOL)isFlipped {return YES;}
- (NSView*)hitTest:(NSPoint)p {return nil;}
- (BOOL)isOpaque {return NO;}
- (void)drawRect:(NSRect)dirty {
    auto d=media::drawing(self.preview);
    if(!d.blocks.empty()){
        const auto style=d.silenceStyle;
        auto fill=[NSColor colorWithWhite:style.gray/255. alpha:style.fillAlpha/255.];
        auto edge=[fill colorWithAlphaComponent:style.edgeAlpha/255.];
        for(auto& block:d.blocks){
            [fill setFill];
            NSRectFillUsingOperation(NSMakeRect(block.left,1,block.right-block.left,d.height-1),NSCompositingOperationSourceOver);
            [edge setFill];
            if(block.left>0)NSRectFillUsingOperation(NSMakeRect(block.left,1,1,d.height-1),NSCompositingOperationSourceOver);
            if(block.right<self.bounds.size.width && block.right-block.left>1)
                NSRectFillUsingOperation(NSMakeRect(block.right-1,1,1,d.height-1),NSCompositingOperationSourceOver);
        }
    }
    for(auto& item:d.pictures) {
        auto& image=*item.image;
        auto r=covers::fitCell(item.rect,image.w,image.h);
        auto dest=NSMakeRect(r.left,r.top,r.right-r.left,r.bottom-r.top);
        if(!NSIntersectsRect(dirty,dest))continue;
        covers::paint(nullptr,image,r);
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
        auto mask=media::waveformMasks.get(cell.data,r.right-r.left,r.bottom-r.top);
        if(!mask)continue;
        auto data=CGDataProviderCreateWithData(nullptr,mask->alpha.data(),mask->alpha.size(),nullptr);
        if(!data)continue;
        // Quartz image masks normally treat white as transparent.
        const CGFloat decode[]={1,0};
        auto image=CGImageMaskCreate(mask->width,mask->height,8,8,mask->width,data,decode,true);
        CGDataProviderRelease(data);
        if(!image)continue;
        auto ctx=NSGraphicsContext.currentContext.CGContext;
        CGContextSaveGState(ctx);
        CGContextTranslateCTM(ctx,r.left,r.bottom);
        CGContextScaleCTM(ctx,1,-1);
        const auto dest=CGRectMake(0,0,mask->width,mask->height);
        CGContextClipToMask(ctx,dest,image);
        CGContextFillRect(ctx,dest);
        CGContextRestoreGState(ctx);
        CGImageRelease(image);
        if(cell.cursor>=0){ink(d.playColor);NSRectFill(NSMakeRect(cell.cursor,r.top,1,r.bottom-r.top));}
    }
    if(d.gridColor){
        auto table=(NSTableView*)self.superview;
        auto rows=[table rowsInRect:dirty];
        if(!rows.length)return;
        auto grid=[NSBezierPath bezierPath];
        auto native=table.gridStyleMask;
        if(!(native & (NSTableViewSolidHorizontalGridLineMask|NSTableViewDashedHorizontalGridLineMask))){
            for(NSUInteger i=rows.location;i<NSMaxRange(rows);++i){
                auto y=NSMaxY([table rectOfRow:i]);
                [grid appendBezierPathWithRect:NSMakeRect(NSMinX(dirty),y-1,NSWidth(dirty),1)];
            }
        }
        if(!(native & NSTableViewSolidVerticalGridLineMask)){
            auto columns=[table columnIndexesInRect:dirty];
            auto bottom=NSMaxY([table rectOfRow:NSMaxRange(rows)-1]);
            for(auto i=columns.firstIndex;i!=NSNotFound;i=[columns indexGreaterThanIndex:i]){
                auto col=[table rectOfColumn:i];
                if(NSWidth(col)>0)
                    [grid appendBezierPathWithRect:NSMakeRect(NSMaxX(col)-1,NSMinY(dirty),1,bottom-NSMinY(dirty))];
            }
        }
        if(table.gridColor)[table.gridColor setFill];
        else ink(*d.gridColor);
        [grid fill];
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
    [NSNotificationCenter.defaultCenter addObserver:tableLayer selector:@selector(menuTracking:)
        name:NSMenuDidBeginTrackingNotification object:nil];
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
    if(tableLayer)[NSNotificationCenter.defaultCenter removeObserver:tableLayer];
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
