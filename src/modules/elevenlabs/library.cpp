#include "library.hpp"
#include "json11.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>

namespace eleven {
namespace {
fs::path clean(fs::path path){
    path=path.lexically_normal();
    if(path.has_relative_path() && !path.has_filename())path=path.parent_path();
    return path;
}
fs::path subfolder(const fs::path& root,bool voice){
    if(root.empty())return {};
    return root/(voice?"Voice":"Sound Effects");
}
std::string lower(std::string s){
    for(char& c:s)if(c>='A' && c<='Z')c+='a'-'A';
    return s;
}
}
bool sameFolder(const fs::path& a,const fs::path& b){
    if(clean(a)==clean(b))return true;
    std::error_code ec;
    return fs::equivalent(a,b,ec);
}
Library::Library(fs::path base,const std::string& settings):resource(std::move(base)),root(defaultRoot()){
    std::string error;
    auto data=json11::Json::parse(settings,error);
    if(data["addShortcut"].is_bool())addShortcut=data["addShortcut"].bool_value();
    auto folder=fs::u8path(data["directory"].string_value());
    if(folder.is_absolute())root=clean(folder);
    for(auto& value:data["previous"].array_items()){
        auto path=fs::u8path(value.string_value());
        if(path.is_absolute())previous.push_back(clean(path));
    }
}
fs::path Library::defaultRoot()const{
    if(resource.empty())return {};
    return resource/"Requiem"/"ElevenLabs";
}
fs::path Library::directory(bool voice)const{return subfolder(root,voice);}
void Library::change(fs::path folder){
    folder=clean(folder);
    if(!folder.is_absolute() || folder==root)return;
    if(!root.empty())previous.push_back(root);
    previous.erase(std::remove(previous.begin(),previous.end(),folder),previous.end());
    root=std::move(folder);
}
std::string Library::settings()const{
    json11::Json::array paths;
    for(auto& path:previous)paths.emplace_back(path.u8string());
    json11::Json::object data{{"directory",root==defaultRoot()?"":root.u8string()},{"previous",paths}};
    if(addShortcut.has_value())data["addShortcut"]=*addShortcut;
    return json11::Json(data).dump();
}
std::vector<fs::path> history(const fs::path& dir){
    std::vector<fs::path> files;
    std::error_code ec;
    if(dir.empty())return files;
    for(fs::directory_iterator i(dir,ec),end;!ec && i!=end;i.increment(ec)){
        auto path=i->path();
        std::error_code status;
        if(path.extension()==".mp3" && path.filename().u8string().find("EL-")==0 &&
           fs::is_regular_file(i->symlink_status(status)))files.push_back(path);
    }
    std::sort(files.begin(),files.end());
    return files;
}
std::vector<fs::path> Library::files(bool voice)const{
    std::vector<fs::path> result,visited;
    auto append=[&](const fs::path& path){
        if(path.empty())return;
        for(auto& seen:visited)if(sameFolder(seen,path))return;
        visited.push_back(path);
        for(auto& file:history(path))result.push_back(std::move(file));
    };
    append(directory(voice));
    for(auto& path:previous)append(subfolder(path,voice));
    if(!resource.empty())append(resource/"Requiem"/"Data"/"Generated"/(voice?"Voice":"Sound"));
    // The EL timestamp is sortable across independent roots, including 0.0.34 files.
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){
        return a.filename()==b.filename()?a<b:a.filename()<b.filename();
    });
    return result;
}
std::optional<bool> hasShortcut(const fs::path& ini,const std::string& section,const fs::path& folder){
    std::ifstream in(ini,std::ios::binary);
    if(!in)return {};
    bool active=false;
    int count=-1;
    std::map<int,std::string> paths;
    auto number=[](const std::string& s){
        int n{};
        auto end=s.data()+s.size();
        auto result=std::from_chars(s.data(),end,n);
        return result.ec==std::errc{} && result.ptr==end && n>=0?n:-1;
    };
    for(std::string line;std::getline(in,line);){
        if(!line.empty() && line.back()=='\r')line.pop_back();
        if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
        if(line.empty())continue;
        if(line.front()=='['){active=lower(line)==section;continue;}
        if(!active)continue;
        auto split=line.find('=');
        if(split==line.npos)continue;
        auto key=lower(line.substr(0,split)),value=line.substr(split+1);
        if(key=="nbshortcuts")count=number(value);
        else if(key.compare(0,8,"shortcut")==0){
            int slot=number(key.substr(8));
            if(slot>=0)paths[slot]=value;
        }
    }
    if(in.bad())return {};
    for(auto& entry:paths){
        if(count>=0 && entry.first>=count)continue;
        auto value=fs::u8path(entry.second);
        if(value.is_absolute() && sameFolder(value,folder))return true;
    }
    return false;
}
}
