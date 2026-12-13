#ifdef _WIN32
#include <windows.h>
#include "preview_io.hpp"
#endif
#include "ucs_menu.hpp"
#include "ucs_languages.hpp"
#include "sidebar.hpp"
#include "options.hpp"
#include <string_view>

namespace media::ucs_menu {
namespace {
constexpr unsigned bilingualId=checkUcsId+1,firstLanguage=bilingualId+1;
constexpr unsigned catIdOnRight=firstLanguage+ucs::languageCount;
constexpr unsigned downloadId=catIdOnRight+1;
constexpr char languageKey[]="UcsLanguage",bilingualKey[]="UcsShowEnglish";
size_t selected{};
bool alongside{};
void (*save)(const char*,const char*,const char*,bool){};

bool add(HMENU menu,const char* text,UINT_PTR id,unsigned flags=MF_STRING){
#ifdef _WIN32
    return AppendMenuW(menu,flags,id,audition::decode(text).c_str())!=0;
#else
    auto position=GetMenuItemCount(menu);
    InsertMenu(menu,position,MF_BYPOSITION|flags,id,text);
    return GetMenuItemCount(menu)>position;
#endif
}
}
void init(reaper_plugin_info_t* info){
    auto get=reinterpret_cast<const char*(*)(const char*,const char*)>(info->GetFunc("GetExtState"));
    save=reinterpret_cast<decltype(save)>(info->GetFunc("SetExtState"));
    auto code=get?get("Requiem",languageKey):nullptr;
    selected=0;
    if(code)for(size_t i=1;i<ucs::languageCount;++i)
        if(std::string_view(code)==ucs::languages[i].code)selected=i;
    auto flag=get?get("Requiem",bilingualKey):nullptr;
    alongside=flag && *flag=='1';
}
size_t language(){return selected;}
bool sideBySide(){return alongside;}
bool owns(unsigned id){return id>=checkUcsId && id<=downloadId;}
HMENU submenu(HMENU root){
    if(root)for(int i=0;i<GetMenuItemCount(root);++i){
        auto child=GetSubMenu(root,i);
        if(child && GetMenuItemID(child,0)==checkUcsId)return child;
    }
    return nullptr;
}
HMENU languageMenu(HMENU root){
    auto menu=submenu(root);
    return menu?GetSubMenu(menu,1):nullptr;
}
void checks(HMENU root){
    auto menu=submenu(root);
    if(!menu)return;
    auto choices=GetSubMenu(menu,1);
    CheckMenuItem(menu,checkUcsId,sidebar::columnsReady()?MF_CHECKED:MF_UNCHECKED);
    CheckMenuItem(menu,bilingualId,alongside?MF_CHECKED:MF_UNCHECKED);
    CheckMenuItem(menu,catIdOnRight,alongside?MF_UNCHECKED:MF_CHECKED);
    for(unsigned i=0;i<ucs::languageCount;++i)
        CheckMenuItem(choices,firstLanguage+i,i==selected?MF_CHECKED:MF_UNCHECKED);
}
bool append(HMENU root){
    auto menu=CreatePopupMenu(),choices=CreatePopupMenu();
    bool ok=menu && choices && add(menu,"Check UCS metadata columns...",checkUcsId);
    for(unsigned i=0;ok && i<ucs::languageCount;++i)
        ok=add(choices,ucs::languages[i].title,firstLanguage+i);
    if(!ok || !add(menu,"Language",UINT_PTR(choices),MF_POPUP)){
        if(choices)DestroyMenu(choices);
        if(menu)DestroyMenu(menu);
        return false;
    }
    if(!add(menu,"Show English and translations side by side",bilingualId) ||
       !add(menu,"Show CatID on the right",catIdOnRight) ||
       !add(menu,"",0,MF_SEPARATOR) ||
       !add(menu,"Download latest Universal Category List...",downloadId) ||
       !add(root,"UCS",UINT_PTR(menu),MF_POPUP)){
        DestroyMenu(menu);
        return false;
    }
    checks(root);
    return true;
}
bool command(HWND explorer,unsigned id){
    if(!owns(id))return false;
    if(id==downloadId){
        sidebar::downloadList(explorer);
        return true;
    }
    if(id==checkUcsId){
        sidebar::checkColumns(explorer);
        return true;
    }
    const bool layoutChoice=id==bilingualId || id==catIdOnRight;
    if(layoutChoice){
        if(alongside==(id==bilingualId))return true;
        alongside=id==bilingualId;
        if(save)save("Requiem",bilingualKey,alongside?"1":"0",true);
    }else{
        if(selected==id-firstLanguage)return true;
        selected=id-firstLanguage;
        if(save)save("Requiem",languageKey,ucs::languages[selected].code,true);
    }
    sidebar::displayChanged(!layoutChoice);
    return true;
}
}
