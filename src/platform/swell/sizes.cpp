#include "sizes.hpp"

// SWELL accepts a module-local resource list. This is the public dialog
// descriptor from swell-dlggen.h, which the minimal SDK only forward declares.
struct SWELL_DialogResourceIndex {
    const char* resid;
    const char* title;
    int flags;
    void (*create)(HWND,int);
    int width,height;
    SWELL_DialogResourceIndex* next;
};
namespace media::sizes {
namespace {
void controls(HWND h,int) {
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    const char* labels[]{"File list row height","File list text size","Sidebar text size","Tree arrow size"};
#ifdef __APPLE__
    constexpr int inset=1; // Allow for the Cocoa text field's inner border.
    constexpr auto range="Row height 16-64 px. Text 10-24 px. Arrows 12-24 px.";
#else
    constexpr int inset=2;
    constexpr auto range="Set row height to 16-64 px and other sizes to 10-24 px.";
#endif
    for(int i=0;i<settingCount;++i) {
        int y=9+21*i,id=1100+10*i;
        SWELL_MakeLabel(-1,labels[i],-1,10,y+1,81,13,0);
        SWELL_MakeButton(0,"-",id,94,y,17,14,0);
        SWELL_MakeEditField(id+1,114,y+inset,30,14-2*inset,ES_CENTER);
        SWELL_MakeButton(0,"+",id+2,147,y,17,14,0);
        SWELL_MakeButton(0,"Use Default",id+3,170,y,60,14,0);
    }
    SWELL_MakeLabel(-1,range,-1,10,92,220,11,0);
    SWELL_MakeButton(1,"OK",IDOK,126,109,50,15,0);
    SWELL_MakeButton(0,"Cancel",IDCANCEL,180,109,50,15,0);
}
}
void show(HWND owner) {
    if(editing)return;
    editing=true;
    constexpr int flipped=4; // SWELL_DLG_WS_FLIPPED uses a top-left origin on Cocoa.
    SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(301),"Row height and text size",
                                       flipped,controls,480,266,nullptr};
    SWELL_DialogBox(&resource,resource.resid,owner,dialogProc,0);
    apply(saved);
    editing=false;
}
}
