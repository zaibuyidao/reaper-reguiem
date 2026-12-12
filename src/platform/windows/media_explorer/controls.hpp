#pragma once
#include <commctrl.h>
inline void sendCommand(HWND h,unsigned id){SendMessageW(h,WM_COMMAND,id,0);}
