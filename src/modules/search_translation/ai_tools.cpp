#include "ai_ui.hpp"
#include "similarity.hpp"
#ifdef REQUIEM_ENABLE_ELEVENLABS
#include "generation.hpp"
#endif
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
#include "panel.hpp"
#endif
#ifdef REQUIEM_ENABLE_AI_SOUND_DESIGN
#include "design_panel.hpp"
#endif
#include <iterator>

namespace media::sound_search {
namespace {
reaper_plugin_info_t* host{};
HWND (*openExplorer)(const char*,bool){};
HWND explorer{};
bool registered{},hooked{};
unsigned pendingOpen{};
struct Tool {
    unsigned menu;
    const char* label;
    custom_action_register_t actions[2];
    void (*open)(HWND,bool);
    int (*key)(MSG*,HWND);
    void (*close)();
    void (*stop)();
    bool standalone{};
    int ids[2]{};
};
Tool tools[]={
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    {menuId,"AI sound search...",
     {{0,"REQUIEM_AI_SOUND_SEARCH","Requiem: AI sound search...",nullptr},
      {32063,"REQUIEM_ME_AI_SOUND_SEARCH","Requiem: AI sound search...",nullptr}},
     [](HWND h,bool similar){showPanel(h,similar,false);},panelKey,closePanel,stopPanel},
#endif
#ifdef REQUIEM_ENABLE_AI_SOUND_DESIGN
    {designId,"AI sound design...",
     {{0,"REQUIEM_AI_SOUND_DESIGN","Requiem: AI sound design...",nullptr},
      {32063,"REQUIEM_ME_AI_SOUND_DESIGN","Requiem: AI sound design...",nullptr}},
     sound_design::showPanel,sound_design::panelKey,sound_design::closePanel,sound_design::stopPanel},
#endif
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
    {0xe798,"AI sound generation...",
     {{0,"REQUIEM_AI_SOUND_GENERATION","Requiem: AI sound generation...",nullptr},
      {32063,"REQUIEM_ME_AI_SOUND_GENERATION","Requiem: AI sound generation...",nullptr}},
     generation::Sound::open,generation::Sound::key,generation::Sound::close,generation::Sound::stop,true},
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    {0xe799,"AI voice generation...",
     {{0,"REQUIEM_AI_VOICE_GENERATION","Requiem: AI voice generation...",nullptr},
      {32063,"REQUIEM_ME_AI_VOICE_GENERATION","Requiem: AI voice generation...",nullptr}},
     generation::Voice::open,generation::Voice::key,generation::Voice::close,generation::Voice::stop,true},
#endif
};
bool inSimilarity(HWND focus){
#ifdef REQUIEM_ENABLE_SIMILARITY
    auto field=similarity::descriptionBox();
    auto pane=field?GetParent(field):nullptr;
    return pane && focus && (pane==focus || IsChild(pane,focus));
#else
    return false;
#endif
}
int intercept(MSG* msg,accelerator_register_t*){
    if(msg->message==WM_KEYDOWN){
        auto focus=GetFocus();
        for(auto& tool:tools)if(int handled=tool.key(msg,focus))return handled;
    }
    return 0;
}
accelerator_register_t accelerator{intercept,true,nullptr};
bool action(KbdSectionInfo*,int id,int,int,int,HWND){
    if(!id)return false;
    for(auto& tool:tools)if(id==tool.ids[0] || id==tool.ids[1]){
        if(tool.standalone)tool.open(host->hwnd_main,false);
        else if(explorer && IsWindow(explorer) && IsWindowVisible(explorer))
            tool.open(explorer,inSimilarity(GetFocus()));
        else if(openExplorer && openExplorer("",false))pendingOpen=tool.menu;
        return true;
    }
    return false;
}
}
void* hostFunction(const char* name){
    return host?host->GetFunc(name):nullptr;
}
HWND activeExplorer(){return explorer;}
bool down(int key){
#ifdef _WIN32
    return (GetKeyState(key)&0x8000)!=0;
#else
    return (GetAsyncKeyState(key)&0x8000)!=0;
#endif
}
bool control(){
#ifdef __APPLE__
    return down(VK_LWIN) && !down(VK_CONTROL);
#else
    return down(VK_CONTROL) && !down(VK_LWIN);
#endif
}
bool fromEdit(bool similarity){
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    if(!explorer || !control() || !down(VK_MENU) || down(VK_SHIFT))return false;
    showPanel(explorer,similarity,true);
    return true;
#else
    (void)similarity;
    return false;
#endif
}
void init(reaper_plugin_info_t* info){
    host=info;
    tooltip=reinterpret_cast<decltype(tooltip)>(info->GetFunc("TrackCtl_SetToolTip"));
    themeColor=reinterpret_cast<decltype(themeColor)>(info->GetFunc("GetThemeColor"));
    openExplorer=reinterpret_cast<decltype(openExplorer)>(info->GetFunc("OpenMediaExplorer"));
    registered=info->Register("<accelerator",&accelerator) || info->Register("accelerator",&accelerator);
    hooked=info->Register("hookcommand2",reinterpret_cast<void*>(action))!=0;
    if(hooked)for(auto& tool:tools)for(int i=0;i<2;++i)
        tool.ids[i]=info->Register("custom_action",&tool.actions[i]);
}
void update(HWND window){
    if(explorer && explorer!=window)detach();
    explorer=window;
    if(pendingOpen){
        auto id=pendingOpen;
        pendingOpen=0;
        command(explorer,id);
    }
}
void detach(){
    for(auto& tool:tools)if(!tool.standalone)tool.close();
    explorer=nullptr;
}
void shutdown(){
    if(!host)return;
    if(registered)host->Register("-accelerator",&accelerator);
    for(auto& tool:tools)for(int i=0;i<2;++i)if(tool.ids[i]){
        host->Register("-custom_action",&tool.actions[i]);
        tool.ids[i]=0;
    }
    if(hooked)host->Register("-hookcommand2",reinterpret_cast<void*>(action));
    detach();
    for(auto& tool:tools)tool.stop();
    tooltip=nullptr;
    themeColor=nullptr;
    host=nullptr;
    pendingOpen=0;
    hooked=registered=false;
}
bool owns(unsigned id){
    for(auto& tool:tools)if(id==tool.menu)return true;
    return false;
}
HMENU submenu(HMENU root){
    if(root)for(int i=0;i<GetMenuItemCount(root);++i){
        auto child=GetSubMenu(root,i);
        if(child && GetMenuItemID(child,0)==tools[0].menu)return child;
    }
    return nullptr;
}
bool append(HMENU root){
    auto menu=CreatePopupMenu();
    if(!menu)return false;
    auto add=[&](unsigned id,const char* name){
#ifdef _WIN32
        AppendMenuA(menu,MF_STRING,id,name);
#else
        InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|MF_STRING,id,name);
#endif
    };
    for(auto& tool:tools)add(tool.menu,tool.label);
    add(translate::settingsId,"AI settings...");
    if(GetMenuItemCount(menu)==int(std::size(tools))+1){
#ifdef _WIN32
        if(AppendMenuW(root,MF_POPUP,UINT_PTR(menu),L"AI"))return true;
#else
        int pos=GetMenuItemCount(root);
        InsertMenu(root,pos,MF_BYPOSITION|MF_POPUP,UINT_PTR(menu),"AI");
        if(GetMenuItemCount(root)>pos)return true;
#endif
    }
    DestroyMenu(menu);
    return false;
}
bool command(HWND window,unsigned id){
    for(auto& tool:tools)if(id==tool.menu){
        tool.open(tool.standalone?host->hwnd_main:window,inSimilarity(GetFocus()));
        return true;
    }
    return false;
}
}
