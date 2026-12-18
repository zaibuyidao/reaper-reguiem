#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "history.hpp"
#include "json11.hpp"
#include <algorithm>
#include <fstream>
#include <tuple>

namespace eleven {
using json11::Json;
using std::string;
void Recording::apply(Request& r)const{
    r.text=text;
    r.model=model;
    r.voice=voice;
    r.speed=speed;
    r.percent=percent;
    r.loop=loop;
    if(seconds>=.5)r.seconds=seconds;
}
const Recording& Journal::get(const fs::path& path)const{
    static const Recording none;
    auto it=records.find(path);
    return it==records.end()?none:it->second;
}
bool Journal::sameCue(const fs::path& a,const fs::path& b)const{
    if(a==b)return true;
    auto& x=get(a);
    auto& y=get(b);
    return !x.batch.empty() && x.batch==y.batch && x.line==y.line && a.parent_path()==b.parent_path();
}
int Journal::nextVersion(const fs::path& path)const{
    int version=0;
    for(auto& item:records)if(sameCue(item.first,path))version=std::max(version,item.second.version);
    return version+1;
}
void Journal::pick(const fs::path& path){
    for(auto& item:records)if(sameCue(item.first,path))item.second.picked=item.first==path;
}

// Rows are stored bottom to top. Keep a batch together in script order even
// when one of its lines is re-rendered much later.
std::vector<Row> Journal::rows(const std::vector<fs::path>& paths,bool voice,bool favorites)const{
    struct Batch {size_t newest{};std::map<int,Row,std::greater<int>> lines;};
    std::map<std::pair<fs::path,string>,Batch> batches;
    for(size_t i=0;i<paths.size();++i){
        auto& file=paths[i];
        auto& entry=get(file);
        if(entry.removed || (favorites && !entry.favorite))continue;
        bool grouped=voice && !entry.batch.empty();
        auto& batch=batches[{file.parent_path(),grouped?entry.batch:file.filename().u8string()}];
        batch.newest=i;
        auto& row=batch.lines[entry.line];
        row.versions.push_back(file);
        if(entry.picked || row.selected.empty())row.selected=file;
    }
    std::vector<Batch*> order;
    for(auto& item:batches)order.push_back(&item.second);
    std::sort(order.begin(),order.end(),[](auto a,auto b){return a->newest<b->newest;});
    std::vector<Row> result;
    for(auto batch:order)for(auto& item:batch->lines){
        auto& row=item.second;
        std::stable_sort(row.versions.begin(),row.versions.end(),[&](auto& a,auto& b){
            return get(a).version<get(b).version;
        });
        result.push_back(std::move(row));
    }
    return result;
}

bool Journal::load(const fs::path& file){
    *this={};
    if(file.empty())return false;
    std::error_code ec;
    if(fs::exists(file,ec)){
        std::ifstream in(file,std::ios::binary);
        if(!in)return false;
        string raw{std::istreambuf_iterator<char>(in),{}},error;
        auto root=Json::parse(raw,error);
        if(in.bad() || !error.empty() || !root["records"].is_object())return false;
        draft=root["draft"].string_value();
        last=fs::u8path(root["last"].string_value());
        count=std::clamp(root["count"].int_value(),1,5);
        autoplay=root["autoplay"].bool_value();
        for(auto& pair:root["records"].object_items()){
            auto& data=pair.second;
            auto& r=records[fs::u8path(pair.first)];
            r.text=data["text"].string_value();
            r.original=data["original"].string_value();
            r.model=data["model"].string_value();
            r.voice=data["voice"].string_value();
            r.cast=data["cast"].string_value();
            r.batch=data["batch"].string_value();
            r.line=std::max(1,data["line"].int_value());
            r.version=std::clamp(data["version"].int_value(),1,1000000);
            r.percent=std::clamp(data["percent"].int_value(),0,100);
            r.seconds=data["seconds"].number_value();
            r.speed=data["speed"].number_value();
            r.loop=data["loop"].bool_value();
            r.polish=data["polish"].bool_value();
            r.favorite=data["favorite"].bool_value();
            r.removed=data["removed"].bool_value();
            r.picked=data["picked"].bool_value();
        }
    }else if(ec)return false;
    storage=file;
    return true;
}
bool Journal::save()const{
    if(storage.empty())return false;
    std::error_code ec;
    fs::create_directories(storage.parent_path(),ec);
    if(ec)return false;
    Json::object entries;
    for(auto& item:records){
        auto& r=item.second;
        entries.emplace(item.first.u8string(),Json::object{
            {"text",r.text},{"original",r.original},{"model",r.model},{"voice",r.voice},
            {"cast",r.cast},{"batch",r.batch},{"line",r.line},{"version",r.version},
            {"percent",r.percent},{"seconds",r.seconds},{"speed",r.speed},{"loop",r.loop},
            {"polish",r.polish},{"favorite",r.favorite},{"removed",r.removed},{"picked",r.picked}});
    }
    Json root=Json::object{{"draft",draft},{"last",last.u8string()},{"autoplay",autoplay},
                           {"count",count},{"records",std::move(entries)}};
    auto tmp=storage;
    tmp+=".tmp";
    std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
    if(!out)return false;
    out<<root.dump();
    out.close();
    if(!out)return false;
#ifdef _WIN32
    return MoveFileExW(tmp.c_str(),storage.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
    fs::rename(tmp,storage,ec);
    return !ec;
#endif
}
}
