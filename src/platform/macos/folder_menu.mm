#import <Cocoa/Cocoa.h>
#include "folder_menu.hpp"
#include "silence.hpp"

using Folder=requiem::DatabaseFolder;

@interface RequiemFolderMenu : NSObject <NSMenuDelegate> {
@public
    const Folder* picked;
}
@end
@implementation RequiemFolderMenu
- (void)selectFolder:(NSMenuItem*)item {
    picked=static_cast<const Folder*>([item.representedObject pointerValue]);
}
- (void)populate:(NSMenu*)menu folder:(const Folder*)folder {
    menu.autoenablesItems=NO;
    for(const auto& [name,child]:folder->children){
        auto title=[NSString stringWithUTF8String:silence::utf8(name).c_str()];
        if(!title)continue;
        auto item=[menu addItemWithTitle:title action:@selector(selectFolder:) keyEquivalent:@""];
        // Keep an action on the parent as well as its native submenu.
        item.target=self;
        item.representedObject=[NSValue valueWithPointer:&child];
        if(!child.children.empty()){
            auto sub=[[[NSMenu alloc] initWithTitle:title] autorelease];
            sub.delegate=self;
            item.submenu=sub;
        }
    }
}
- (void)menuNeedsUpdate:(NSMenu*)menu {
    if(menu.numberOfItems || !menu.supermenu)return;
    auto index=[menu.supermenu indexOfItemWithSubmenu:menu];
    if(index<0)return;
    auto parent=[menu.supermenu itemAtIndex:index];
    [self populate:menu folder:static_cast<const Folder*>([parent.representedObject pointerValue])];
}
@end

namespace media {
std::wstring chooseDatabaseFolder(HWND button,const Folder& root){
    @autoreleasepool {
        auto anchor=(NSView*)button;
        auto controller=[[[RequiemFolderMenu alloc] init] autorelease];
        auto menu=[[[NSMenu alloc] initWithTitle:@""] autorelease];
        [controller populate:menu folder:&root];
        auto point=NSMakePoint(0,anchor.isFlipped?NSMaxY(anchor.bounds):NSMinY(anchor.bounds));
        [menu popUpMenuPositioningItem:nil atLocation:point inView:anchor];
        return controller->picked?controller->picked->path:std::wstring{};
    }
}
}
