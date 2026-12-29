#pragma once
#include "reaper_plugin.h"

namespace media::sidebar_tabs {
inline void append(HWND tabs,const char* label){
#ifdef _WIN32
    TCITEMA item{};
#else
    TCITEM item{};
#endif
    item.mask=TCIF_TEXT;
    item.pszText=const_cast<char*>(label);
#ifdef _WIN32
    SendMessage(tabs,TCM_INSERTITEMA,TabCtrl_GetItemCount(tabs),LPARAM(&item));
#else
    TabCtrl_InsertItem(tabs,TabCtrl_GetItemCount(tabs),&item);
#endif
}
// Project Settings uses a single row of standard tabs sized to their labels.
inline HWND create(HWND parent,int id,const char* first,const char* second,bool selectSecond,const char* third=nullptr){
#ifdef _WIN32
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_TAB_CLASSES};
    InitCommonControlsEx(&controls);
    auto tabs=CreateWindowExW(0,WC_TABCONTROLW,L"Pages",
        WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|TCS_HOTTRACK,0,0,180,24,
        parent,HMENU(INT_PTR(id)),nullptr,nullptr);
    if(!tabs)return nullptr;
    auto font=SendMessage(GetDlgItem(GetParent(parent),1015),WM_GETFONT,0,0);
    SendMessage(tabs,WM_SETFONT,font?font:LRESULT(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
#else
    SWELL_MakeSetCurParms(1,1,0,0,parent,false,false);
    auto tabs=SWELL_MakeControl("",id,"SysTabControl32",0,0,0,180,24,0);
    if(!tabs)return nullptr;
#endif
    append(tabs,first);
    append(tabs,second);
    if(third)append(tabs,third);
    TabCtrl_SetCurSel(tabs,selectSecond?1:0);
    return tabs;
}
inline bool changed(HWND tabs,LPARAM l){
    auto hdr=reinterpret_cast<NMHDR*>(l);
    return tabs && hdr && hdr->hwndFrom==tabs && hdr->code==TCN_SELCHANGE;
}
}
