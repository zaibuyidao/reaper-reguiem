#ifdef _WIN32
#include <windows.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "search_translation.hpp"
#include "credentials.hpp"
#include "ucs_languages.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include <array>

#ifndef _WIN32
struct SWELL_DialogResourceIndex {
    const char* resid;
    const char* title;
    int flags;
    void (*create)(HWND,int);
    int width,height;
    SWELL_DialogResourceIndex* next;
};
#endif

namespace media::translate {
namespace {
using namespace translation;
constexpr char section[]="Requiem";
constexpr char providerKey[]="TranslationProvider",languageKey[]="TranslationTarget";
const char* (*read)(const char*,const char*){};
void (*save)(const char*,const char*,const char*,bool){};
struct Options {
    size_t provider=size_t(Provider::zhipu),language=0;
    std::array<std::string,std::size(services)> models;
    Request makeRequest() const{
        Request request;
        request.provider=Provider(provider);
        request.model=models[provider];
        request.target=ucs::languages[language].title;
        return request;
    }
} options;
std::string modelKey(size_t i){return std::string("TranslationModel_")+services[i].id;}
enum Id { ProviderId=1300,ModelId,KeyId,LanguageId,StatusId,TestId };
struct Draft {
    Options values;
    std::array<std::optional<std::string>,std::size(services)> keys;
    std::array<std::string,std::size(services)> original;
    Session test;
    bool loading{};
};
Draft* draft{};

#ifndef _WIN32
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeLabel(-1,"Provider",-1,10,12,78,14,0);
    SWELL_MakeCombo(ProviderId,91,10,199,15,CBS_DROPDOWNLIST);
    SWELL_MakeLabel(-1,"Model",-1,10,35,78,14,0);
    SWELL_MakeEditField(ModelId,91,33,199,15,0);
    SWELL_MakeLabel(-1,"API key",-1,10,58,78,14,0);
    SWELL_MakeEditField(KeyId,91,56,199,15,ES_PASSWORD);
    SWELL_MakeLabel(-1,"Target language",-1,10,81,78,14,0);
    SWELL_MakeCombo(LanguageId,91,79,199,15,CBS_DROPDOWNLIST);
    SWELL_MakeLabel(-1,"Ctrl+Enter translates and searches. Ctrl+Shift+Enter appends.",-1,10,104,280,14,0);
    SWELL_MakeLabel(-1,"For the main search box, enable REAPER's Enter-only search.",-1,10,118,280,14,0);
    SWELL_MakeLabel(-1,"",StatusId,10,136,280,24,0);
    SWELL_MakeButton(0,"Test connection",TestId,10,165,85,17,0);
    SWELL_MakeButton(1,"OK",IDOK,174,165,55,17,0);
    SWELL_MakeButton(0,"Cancel",IDCANCEL,235,165,55,17,0);
}
#endif
void label(HWND h,int id,const std::string& value){
#ifdef _WIN32
    SetDlgItemTextW(h,id,audition::decode(value.c_str()).c_str());
#else
    SetDlgItemText(h,id,value.c_str());
#endif
}
std::string text(HWND h,int id){
#ifdef _WIN32
    wchar_t buf[4096]{};
    GetDlgItemTextW(h,id,buf,4096);
    auto s=silence::utf8(buf);
#else
    char buf[4096]{};
    GetDlgItemText(h,id,buf,sizeof(buf));
    std::string s=buf;
#endif
    auto first=s.find_first_not_of(" \r\n\t");
    if(first==s.npos)return {};
    return s.substr(first,s.find_last_not_of(" \r\n\t")-first+1);
}
void add(HWND h,int id,const char* value){
#ifdef _WIN32
    SendDlgItemMessageW(h,id,CB_ADDSTRING,0,LPARAM(audition::decode(value).c_str()));
#else
    SendMessage(GetDlgItem(h,id),CB_ADDSTRING,0,LPARAM(value));
#endif
}
void capture(HWND h){
    auto i=draft->values.provider;
    auto model=text(h,ModelId);
    draft->values.models[i]=model.empty()?services[i].model:model;
    draft->keys[i]=text(h,KeyId);
    auto language=size_t(SendMessage(GetDlgItem(h,LanguageId),CB_GETCURSEL,0,0));
    if(language<ucs::languageCount)draft->values.language=language;
}
void status(HWND h){
#ifdef __linux__
    label(h,StatusId,std::string("Session key only. To keep it, set ")+services[draft->values.provider].environment+".");
#else
    label(h,StatusId,"Only translation shortcuts send your search text to the selected provider.");
#endif
}
void load(HWND h,size_t i){
    draft->loading=true;
    draft->values.provider=i;
    if(!draft->keys[i])draft->keys[i]=draft->original[i]=readKey(Provider(i));
    label(h,ModelId,draft->values.models[i]);
    label(h,KeyId,*draft->keys[i]);
    status(h);
    draft->loading=false;
}
bool apply(HWND h){
    for(size_t i=0;i<std::size(services);++i){
        auto& key=draft->keys[i];
        if(key && *key!=draft->original[i] && !storeKey(Provider(i),*key)){
            label(h,StatusId,std::string("Could not save the API key for ")+services[i].name+".");
            return false;
        }
    }
    options=draft->values;
    if(save){
        save(section,providerKey,services[options.provider].id,true);
        save(section,languageKey,ucs::languages[options.language].code,true);
        for(size_t i=0;i<std::size(services);++i)
            save(section,modelKey(i).c_str(),options.models[i].c_str(),true);
    }
    return true;
}
INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM w,LPARAM){
    if(!draft)return FALSE;
    if(msg==WM_INITDIALOG){
        draft->loading=true;
        for(auto& service:services)add(h,ProviderId,service.name);
        for(auto& language:ucs::languages)add(h,LanguageId,language.title);
        SendMessage(GetDlgItem(h,ProviderId),CB_SETCURSEL,options.provider,0);
        SendMessage(GetDlgItem(h,LanguageId),CB_SETCURSEL,options.language,0);
        load(h,options.provider);
        return TRUE;
    }
    if(msg==WM_TIMER && w==1){
        if(auto result=draft->test.poll()){
            KillTimer(h,1);
            label(h,StatusId,result->error.empty()?"Connection successful.":result->error);
        }
        return TRUE;
    }
    if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(w)==IDCANCEL)){
        EndDialog(h,IDCANCEL);
        return TRUE;
    }
    if(msg!=WM_COMMAND || draft->loading)return FALSE;
    int id=LOWORD(w);
    if(id==IDOK || id==TestId){
        capture(h);
        if(id==IDOK){
            if(apply(h))EndDialog(h,IDOK);
        }else{
            auto request=draft->values.makeRequest();
            request.key=*draft->keys[draft->values.provider];
            request.text="rain";
            draft->test.start(std::move(request));
            label(h,StatusId,"Testing with the word 'rain'...");
            SetTimer(h,1,50,nullptr);
        }
        return TRUE;
    }
    if((id==ProviderId || id==LanguageId) && HIWORD(w)==CBN_SELCHANGE){
        capture(h);
        auto i=size_t(SendMessage(GetDlgItem(h,ProviderId),CB_GETCURSEL,0,0));
        if(i<std::size(services) && i!=draft->values.provider)load(h,i);
    }else if((id!=ModelId && id!=KeyId) || HIWORD(w)!=EN_CHANGE)return FALSE;
    draft->test.cancel();
    KillTimer(h,1);
    status(h);
    return TRUE;
}
}

Request configuredRequest(){
    auto request=options.makeRequest();
    request.key=readKey(request.provider);
    return request;
}
void loadOptions(reaper_plugin_info_t* info){
    read=reinterpret_cast<decltype(read)>(info->GetFunc("GetExtState"));
    save=reinterpret_cast<decltype(save)>(info->GetFunc("SetExtState"));
    auto setting=[](const char* key){
        auto value=read?read(section,key):nullptr;
        return std::string(value?value:"");
    };
    options={};
    auto name=setting(providerKey);
    for(size_t i=0;i<std::size(services);++i){
        if(name==services[i].id)options.provider=i;
        auto model=setting(modelKey(i).c_str());
        options.models[i]=model.empty()?services[i].model:model;
    }
    auto language=setting(languageKey);
    for(size_t i=0;i<ucs::languageCount;++i)if(language==ucs::languages[i].code)options.language=i;
}
bool append(HMENU root){
#ifdef _WIN32
    return AppendMenuW(root,MF_STRING,settingsId,L"Search translation...")!=0;
#else
    auto n=GetMenuItemCount(root);
    InsertMenu(root,n,MF_BYPOSITION|MF_STRING,settingsId,"Search translation...");
    return GetMenuItemCount(root)>n;
#endif
}
bool command(HWND owner,unsigned id){
    if(!owns(id))return false;
    if(draft)return true;
    cancel(Field::main);
    cancel(Field::similarity);
    Draft state;
    state.values=options;
    draft=&state;
#ifdef _WIN32
    DialogBoxW(reinterpret_cast<HINSTANCE>(&__ImageBase),MAKEINTRESOURCEW(304),owner,dialog);
#else
    SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(304),"Search translation",4,controls,600,384,nullptr};
    SWELL_DialogBox(&resource,resource.resid,owner,dialog,0);
#endif
    draft=nullptr;
    return true;
}
}
