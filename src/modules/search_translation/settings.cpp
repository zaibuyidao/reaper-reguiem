#ifdef _WIN32
#include <windows.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
#include "search_translation.hpp"
#include "settings.hpp"
#include "settings_layout.h"
#include "credentials.hpp"
#ifdef REQUIEM_ENABLE_ELEVENLABS
#include "client.hpp"
#include "folders.hpp"
#include <chrono>
#endif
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
constexpr char polishKey[]="AIPolishDescriptions";
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
constexpr char groupsKey[]="AISoundSearchGroups",termsKey[]="AISoundSearchTermsPerGroup";
#endif
const char* (*read)(const char*,const char*){};
void (*save)(const char*,const char*,const char*,bool){};
struct Options {
    size_t provider=size_t(Provider::zhipu),language=0;
    bool polish{};
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    ::sound_search::Counts counts;
#endif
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
enum Id { ProviderId=1300,ModelId,KeyId,LanguageId,StatusId,TestId,GroupsId,TermsId,PolishId,ElevenId,ElevenTestId,
          FolderId,BrowseId,DefaultId,ShortcutId };
struct Draft {
    Options values;
    std::array<std::optional<std::string>,std::size(services)> keys;
    std::array<std::string,std::size(services)> original;
    Session test;
#ifdef REQUIEM_ENABLE_ELEVENLABS
    std::string elevenOriginal;
    std::atomic_bool cancelEleven{false};
    std::future<std::string> elevenTest;
    ~Draft(){cancelEleven=true;}
#endif
    bool loading{};
};
Draft* draft{};

#ifndef _WIN32
constexpr int settingsHeight=SETTINGS_HEIGHT;
#ifdef REQUIEM_ENABLE_AI_TOOLS
constexpr char title[]="AI settings";
#else
constexpr char title[]="Search translation";
#endif
void controls(HWND h,int){
    SWELL_MakeSetCurParms(2,2,0,0,h,false,false);
    SWELL_MakeLabel(-1,"Provider",-1,7,8,55,12,0);
    SWELL_MakeCombo(ProviderId,64,7,177,13,CBS_DROPDOWNLIST);
    SWELL_MakeLabel(-1,"Model",-1,7,25,55,12,0);
    SWELL_MakeEditField(ModelId,64,24,177,13,0);
    SWELL_MakeLabel(-1,"API key",-1,7,42,55,12,0);
    SWELL_MakeEditField(KeyId,64,41,177,13,ES_PASSWORD);
    SWELL_MakeLabel(-1,"Target language",-1,7,59,55,12,0);
    SWELL_MakeCombo(LanguageId,64,58,177,13,CBS_DROPDOWNLIST);
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    SWELL_MakeGroupBox("AI sound search",-1,7,74,234,32,0);
    SWELL_MakeLabel(-1,"Groups",-1,14,87,30,12,0);
    SWELL_MakeCombo(GroupsId,44,86,59,13,CBS_DROPDOWNLIST);
    SWELL_MakeLabel(-1,"Terms per group",-1,118,87,57,12,0);
    SWELL_MakeCombo(TermsId,175,86,59,13,CBS_DROPDOWNLIST);
#else
    SWELL_MakeLabel(-1,"Ctrl+Enter translates and searches. Ctrl+Shift+Enter appends.",-1,7,78,234,12,0);
    SWELL_MakeLabel(-1,"For the main search box, enable REAPER's Enter-only search.",-1,7,91,234,12,0);
#endif
#ifdef POLISH_LABEL
    SWELL_MakeCheckBox(POLISH_LABEL,PolishId,7,110,234,12,BS_AUTOCHECKBOX);
#endif
    SWELL_MakeLabel(-1,"",StatusId,7,settingsHeight-38,234,16,0);
#ifdef REQUIEM_ENABLE_ELEVENLABS
    SWELL_MakeGroupBox("ElevenLabs",-1,7,109,234,65,0);
    SWELL_MakeLabel(-1,"API key",-1,14,121,48,12,0);
    SWELL_MakeEditField(ElevenId,64,120,170,13,ES_PASSWORD);
    SWELL_MakeLabel(-1,"Save folder",-1,14,139,48,12,0);
    SWELL_MakeEditField(FolderId,64,138,147,13,ES_AUTOHSCROLL);
    SWELL_MakeButton(0,"...",BrowseId,214,137,20,15,0);
    SWELL_MakeButton(0,"Default",DefaultId,194,154,40,15,0);
    SWELL_MakeCheckBox("Add folder to Media Explorer shortcuts",ShortcutId,14,156,176,10,BS_AUTOCHECKBOX);
    SWELL_MakeButton(0,"Test connection",TestId,7,settingsHeight-22,84,15,0);
#else
    SWELL_MakeButton(0,"Test connection",TestId,7,settingsHeight-22,73,15,0);
#endif
    SWELL_MakeButton(1,"OK",IDOK,136,settingsHeight-22,50,15,0);
    SWELL_MakeButton(0,"Cancel",IDCANCEL,191,settingsHeight-22,50,15,0);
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
    if(GetDlgItem(h,PolishId))draft->values.polish=IsDlgButtonChecked(h,PolishId)==BST_CHECKED;
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    draft->values.counts.groups=int(SendMessage(GetDlgItem(h,GroupsId),CB_GETCURSEL,0,0));
    draft->values.counts.terms=int(SendMessage(GetDlgItem(h,TermsId),CB_GETCURSEL,0,0));
#endif
}
void status(HWND h){
#ifdef __linux__
    label(h,StatusId,std::string("Session key only. To keep it, set ")+services[draft->values.provider].environment+".");
#else
    label(h,StatusId,"The provider receives your text. API charges may apply.");
#endif
}
#ifdef REQUIEM_ENABLE_ELEVENLABS
int chooseTest(HWND h){
    auto menu=CreatePopupMenu();
    if(!menu)return 0;
    auto name=services[draft->values.provider].name;
#ifdef _WIN32
    AppendMenuW(menu,MF_STRING,TestId,audition::decode(name).c_str());
    AppendMenuW(menu,MF_STRING,ElevenTestId,L"ElevenLabs");
#else
    InsertMenu(menu,0,MF_BYPOSITION|MF_STRING,TestId,name);
    InsertMenu(menu,1,MF_BYPOSITION|MF_STRING,ElevenTestId,"ElevenLabs");
#endif
    RECT button{};
    GetWindowRect(GetDlgItem(h,TestId),&button);
    int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_BOTTOMALIGN,
                          button.left,button.top-3,0,h,nullptr);
    DestroyMenu(menu);
    return id;
}
void testEleven(HWND h){
    if(draft->elevenTest.valid())return;
    draft->test.cancel();
    KillTimer(h,1);
    auto key=text(h,ElevenId);
    if(key.empty()){label(h,StatusId,"Enter an ElevenLabs API key first.");return;}
    draft->cancelEleven=false;
    try{
        draft->elevenTest=std::async(std::launch::async,[state=draft,key=std::move(key)]{
            return eleven::connectionError(key,state->cancelEleven);
        });
    }catch(...){label(h,StatusId,"Could not start the ElevenLabs test.");return;}
    EnableWindow(GetDlgItem(h,TestId),FALSE);
    label(h,StatusId,"Testing ElevenLabs connection...");
    SetTimer(h,2,50,nullptr);
}
void pollEleven(HWND h){
    auto& test=draft->elevenTest;
    if(!test.valid() || test.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    KillTimer(h,2);
    std::string error;
    try{error=test.get();}catch(...){error="ElevenLabs connection test failed.";}
    EnableWindow(GetDlgItem(h,TestId),TRUE);
    if(!draft->cancelEleven)label(h,StatusId,error.empty()?"ElevenLabs connection successful.":error);
}
#endif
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
#ifdef REQUIEM_ENABLE_ELEVENLABS
    bool shortcut=IsDlgButtonChecked(h,ShortcutId)==BST_CHECKED;
    if(auto error=generation::configureFolder(text(h,FolderId),shortcut)){
        label(h,StatusId,error);
        return false;
    }
#endif
    for(size_t i=0;i<std::size(services);++i){
        auto& key=draft->keys[i];
        if(key && *key!=draft->original[i] && !storeKey(Provider(i),*key)){
            label(h,StatusId,std::string("Could not save the API key for ")+services[i].name+".");
            return false;
        }
    }
#ifdef REQUIEM_ENABLE_ELEVENLABS
    auto key=text(h,ElevenId);
    if(key!=draft->elevenOriginal && !storeElevenKey(key)){
        label(h,StatusId,"Could not save the ElevenLabs API key.");
        return false;
    }
#endif
    options=draft->values;
    if(save){
        save(section,providerKey,services[options.provider].id,true);
        save(section,languageKey,ucs::languages[options.language].code,true);
        if(GetDlgItem(h,PolishId))save(section,polishKey,options.polish?"1":"0",true);
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
        save(section,groupsKey,std::to_string(options.counts.groupCount()).c_str(),true);
        save(section,termsKey,std::to_string(options.counts.termCount()).c_str(),true);
#endif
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
#ifdef REQUIEM_ENABLE_ELEVENLABS
        draft->elevenOriginal=elevenKey();
        label(h,ElevenId,draft->elevenOriginal);
        auto store=generation::library();
        label(h,FolderId,store.root.u8string());
        CheckDlgButton(h,ShortcutId,generation::shortcutEnabled(store)?BST_CHECKED:BST_UNCHECKED);
        label(h,TestId,"Test connection  ▾");
#endif
        for(auto& language:ucs::languages)add(h,LanguageId,language.title);
        SendMessage(GetDlgItem(h,ProviderId),CB_SETCURSEL,options.provider,0);
        SendMessage(GetDlgItem(h,LanguageId),CB_SETCURSEL,options.language,0);
        if(GetDlgItem(h,PolishId))CheckDlgButton(h,PolishId,options.polish?BST_CHECKED:BST_UNCHECKED);
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
        auto countMenu=[&](int id,const char* automatic,int maximum,int value){
            add(h,id,automatic);
            for(int n=1;n<=maximum;++n)add(h,id,std::to_string(n).c_str());
            SendMessage(GetDlgItem(h,id),CB_SETCURSEL,value,0);
        };
        auto counts=options.counts;
        countMenu(GroupsId,"Auto (2-5)",counts.maxGroups,counts.groupCount());
        countMenu(TermsId,"Auto (2-3)",counts.maxTerms,counts.termCount());
#endif
        load(h,options.provider);
        return TRUE;
    }
#ifdef REQUIEM_ENABLE_ELEVENLABS
    if(msg==WM_TIMER && w==2){pollEleven(h);return TRUE;}
#endif
    if(msg==WM_TIMER && w==1){
        if(auto result=draft->test.poll()){
            KillTimer(h,1);
            auto name=std::string(services[draft->values.provider].name);
            label(h,StatusId,result->error.empty()?name+" connection successful.":result->error);
        }
        return TRUE;
    }
    if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(w)==IDCANCEL)){
        EndDialog(h,IDCANCEL);
        return TRUE;
    }
    if(msg!=WM_COMMAND || draft->loading)return FALSE;
    int id=LOWORD(w);
#ifdef REQUIEM_ENABLE_ELEVENLABS
    if(id==DefaultId || id==BrowseId){
        auto path=id==DefaultId?generation::library().defaultRoot().u8string():
            generation::pickFolder(h,text(h,FolderId));
        if(!path.empty())label(h,FolderId,path);
        return TRUE;
    }
    if(id==TestId){
        int choice=chooseTest(h);
        if(choice==ElevenTestId){testEleven(h);return TRUE;}
        if(choice!=TestId)return TRUE;
    }
    if(id==TestId || id==IDOK)draft->cancelEleven=true;
#endif
    if(id==IDOK || id==TestId){
        capture(h);
        if(id==IDOK){
            if(apply(h))EndDialog(h,IDOK);
        }else{
            auto request=draft->values.makeRequest();
            request.key=*draft->keys[draft->values.provider];
            request.text="rain";
            draft->test.start(std::move(request));
            label(h,StatusId,std::string("Testing ")+services[draft->values.provider].name+" with 'rain'...");
            SetTimer(h,1,50,nullptr);
        }
        return TRUE;
    }
    if((id==ProviderId || id==LanguageId) && HIWORD(w)==CBN_SELCHANGE){
        capture(h);
        auto i=size_t(SendMessage(GetDlgItem(h,ProviderId),CB_GETCURSEL,0,0));
        if(i<std::size(services) && i!=draft->values.provider)load(h,i);
    }else if((id!=ModelId && id!=KeyId && id!=ElevenId) || HIWORD(w)!=EN_CHANGE)return FALSE;
#ifdef REQUIEM_ENABLE_ELEVENLABS
    draft->cancelEleven=true;
#endif
    draft->test.cancel();
    KillTimer(h,1);
    status(h);
    return TRUE;
}
}

#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
::sound_search::Counts configuredCounts(){return options.counts;}
#endif
bool polishDescriptions(){return options.polish;}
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
    options.polish=setting(polishKey)=="1";
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
    auto number=[&](const char* key){
        auto value=setting(key);
        return value.size()==1 && value[0]>='1' && value[0]<='9'?value[0]-'0':0;
    };
    options.counts={number(groupsKey),number(termsKey)};
#endif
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
    SWELL_DialogResourceIndex resource{MAKEINTRESOURCE(304),title,4,controls,2*248,2*settingsHeight,nullptr};
    SWELL_DialogBox(&resource,resource.resid,owner,dialog,0);
#endif
    draft=nullptr;
    return true;
}
}
