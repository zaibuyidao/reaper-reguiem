#pragma once
#include "audition.hpp"
namespace audition {
void configureScroll(void* (*getFunc)(const char*));
bool valid(HWND explorer);
void previewClick(HWND,LPARAM);
void panPreview(HWND,int);
std::wstring decode(const char*);
std::wstring clockLabel(HWND);
void selectRow(HWND,int);
}
