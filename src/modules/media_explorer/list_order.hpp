#pragma once
#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#endif
#include "reaper_plugin.h"

namespace media {
inline int sortOrder([[maybe_unused]] HWND view){
#ifdef _WIN32
    auto header=ListView_GetHeader(view);
    for(int i=0;i<Header_GetItemCount(header);++i){
        HDITEMW item{};item.mask=HDI_FORMAT;
        if(Header_GetItem(header,i,&item) && (item.fmt&(HDF_SORTUP|HDF_SORTDOWN)))
            return (i+1)*((item.fmt&HDF_SORTDOWN)?-1:1);
    }
#endif
    return 0;
}
}
