#ifdef _WIN32
#include <windows.h>
#endif
#include "ucs_columns.hpp"
#include "explorer_config.hpp"
#ifdef _WIN32
#include "preview_io.hpp"
#endif
#include <array>
#include <fstream>
#include <string>

namespace media::ucs {
#ifdef __APPLE__
HWND metadataDialog();
#endif
namespace {
struct Column {const char* name;const char* key;};
constexpr Column columns[]={{"Category","IXML:USER:CATEGORY"},
                            {"SubCategory","IXML:USER:SUBCATEGORY"},
                            {"CatID","IXML:USER:CATID"}};
struct Status {
    std::array<bool,std::size(columns)> found{};
    bool read(const std::filesystem::path& ini){
        std::ifstream input(ini);
        if(!input)return false;
        found.fill(false);
        // Titles and display order are user preferences. Only the key identifies a column.
        bool explorer=false;
        for(std::string line;std::getline(input,line);){
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
            if(!line.empty() && line.front()=='['){explorer=line==explorerSection;continue;}
            if(!explorer || line.compare(0,4,"user")!=0)continue;
            auto suffix=line.find_first_not_of("0123456789",4);
            if(suffix==4 || suffix==line.npos || line.compare(suffix,5,"_key=")!=0)continue;
            auto key=line.substr(suffix+5);
            for(char& c:key)if(c>='a' && c<='z')c=char(c-'a'+'A');
            for(size_t i=0;i<found.size();++i)if(key==columns[i].key)found[i]=true;
        }
        return !input.bad();
    }
    std::string list(bool missingOnly) const {
        std::string result;
        for(size_t i=0;i<found.size();++i){
            if(missingOnly && found[i])continue;
            if(!missingOnly)result+=found[i]?"Found    ":"Missing    ";
            result+=std::string(columns[i].name)+"  ("+columns[i].key+")\n";
        }
        return result;
    }
};
int prompt(HWND explorer,const std::string& text,int flags=MB_OK){
#ifdef _WIN32
    return MessageBoxW(explorer,audition::decode(text.c_str()).c_str(),L"UCS metadata columns",flags);
#else
    return MessageBox(explorer,text.c_str(),"UCS metadata columns",flags);
#endif
}

// Use REAPER's Add user metadata column action. REAPER owns its slots,
// column order, database integration and persistence. Never edit reaper.ini.
constexpr int addMetadata=42188,keyId=1000,descriptionId=1002,typeId=1088,helpId=1003;
const Column* pending{};
void CALLBACK fillDialog(HWND,UINT,UINT_PTR,DWORD){
    if(!pending)return;
#ifdef __APPLE__
    auto dialog=metadataDialog();
#else
    auto dialog=GetActiveWindow();
#endif
#ifdef __linux__
    // SWELL returns the focused child.
    for(int depth=0;dialog && depth<4 && !GetDlgItem(dialog,typeId);++depth)
        dialog=GetParent(dialog);
#endif
    if(!dialog || !GetDlgItem(dialog,keyId) || !GetDlgItem(dialog,descriptionId) ||
       !GetDlgItem(dialog,helpId) || !GetDlgItem(dialog,IDOK) || !GetDlgItem(dialog,IDCANCEL))return;
    auto type=GetDlgItem(dialog,typeId);
    if(!type || SendMessage(type,CB_GETCOUNT,0,0)!=2)return;
    // Only handle a fresh, blank Add dialog. Leave an unfamiliar dialog to the user.
#ifdef _WIN32
    wchar_t text[8]{};
    if(GetDlgItemTextW(dialog,keyId,text,8) || GetDlgItemTextW(dialog,descriptionId,text,8))return;
#else
    char text[8]{};
    if(!GetDlgItemText(dialog,keyId,text,sizeof(text)) || *text ||
       !GetDlgItemText(dialog,descriptionId,text,sizeof(text)) || *text)return;
#endif
    auto column=pending;
    pending=nullptr;
    constexpr int custom=1;
    if(SendMessage(type,CB_GETCURSEL,0,0)!=custom){
        SendMessage(type,CB_SETCURSEL,custom,0);
        SendMessage(dialog,WM_COMMAND,MAKEWPARAM(typeId,CBN_SELCHANGE),LPARAM(type));
    }
    if(SendMessage(type,CB_GETCURSEL,0,0)!=custom)return;
#ifdef _WIN32
    SetDlgItemTextW(dialog,keyId,audition::decode(column->key).c_str());
    SetDlgItemTextW(dialog,descriptionId,audition::decode(column->name).c_str());
#else
    SetDlgItemText(dialog,keyId,column->key);
    SetDlgItemText(dialog,descriptionId,column->name);
#endif
    SendMessage(dialog,WM_COMMAND,IDOK,LPARAM(GetDlgItem(dialog,IDOK)));
}
bool add(HWND explorer,const Column& column){
    if(!IsWindow(explorer) || pending)return false;
    auto timer=SetTimer(nullptr,0,25,fillDialog);
    if(!timer)return false;
    pending=&column;
    SendMessage(explorer,WM_COMMAND,addMetadata,0);
    pending=nullptr;
    KillTimer(nullptr,timer);
    return true;
}
}

bool columnsReady(const std::filesystem::path& ini){
    Status status;
    return status.read(ini) && status.list(true).empty();
}
void checkColumns(HWND explorer,const std::filesystem::path& ini,bool tagsEnabled){
    Status status;
    constexpr auto error="Could not read the active REAPER configuration.";
    if(!status.read(ini)){prompt(explorer,error);return;}
    auto missing=status.list(true);
    std::string reminder="\nSelect the audio files you want to filter in the database and run "
                         "\"Re-read metadata from media\" to update their UCS values.";
    if(!tagsEnabled)reminder+="\n\nTurn on \"Enable search tags and lock\" for UCS filtering.";
    if(!missing.empty()){
        auto question="Add the following missing metadata columns to Media Explorer?\n\n"+missing+reminder;
        if(prompt(explorer,question,MB_YESNO)!=IDYES)return;
        for(size_t i=0;i<status.found.size();++i){
            if(status.found[i])continue;
            if(!add(explorer,columns[i]))break;
            if(!status.read(ini)){prompt(explorer,error);return;}
            if(!status.found[i])break;
        }
    }
    auto report=status.list(false);
    if(!status.list(true).empty())report+="\nSome columns could not be verified. Check the custom metadata keys in Media Explorer.\n";
    prompt(explorer,report+reminder);
}
}
