#import <Cocoa/Cocoa.h>
#include "explorer_frame.hpp"

namespace requiem::explorer_frame {
// SWELL reports a miniaturized window as hidden. Keep the live panels
// attached until the window returns from the Dock.
bool minimized(HWND explorer){
    return [(NSView*)explorer window].isMiniaturized;
}
}
