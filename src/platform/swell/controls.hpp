#pragma once
inline void sendCommand(HWND h,unsigned id){SendMessage(h,WM_COMMAND,id,0);}
