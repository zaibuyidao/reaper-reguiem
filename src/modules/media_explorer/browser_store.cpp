#include "browser_state.hpp"
#include "saved_search_store.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include "json11.hpp"
#include <algorithm>
#include <cmath>
#include <climits>
#include <fstream>

namespace media {
namespace {
using json11::Json;
using Object=Json::object;
using Array=Json::array;
using silence::utf8;
namespace fs=std::filesystem;
constexpr size_t maxBytes=64*1024*1024;
std::wstring wide(const Json& value){return audition::decode(value.string_value().c_str());}
int number(const Json& value,int low,int high,int fallback=0){
    auto n=value.number_value();
    return value.is_number() && n>=low && n<=high?int(n):fallback;
}
Json encodeSearch(const search_tags::State& search){
    const auto& f=search.filter;
    Array prior;
    for(auto& term:f.previous)prior.emplace_back(utf8(term));
    return Object{{"text",utf8(search.text)},{"locked",search.locked},{"fresh",search.fresh},
        {"scoped",search.scoped},{"path",utf8(f.path)},{"words",utf8(f.search)},{"previous",std::move(prior)},
        {"ucs",utf8(f.ucs.label)},{"expression",utf8(f.ucs.expression)},{"compact",utf8(f.ucs.compact)},
        {"metadata",utf8(f.metadata.label)},{"match",utf8(f.metadata.expression)},
        {"field",f.metadata.searchField},{"leading",f.metadata.leadingPath}};
}
search_tags::State decodeSearch(const Json& q){
    search_tags::State search;
    search.text=wide(q["text"]);
    search.locked=q["locked"].bool_value();
    search.fresh=q["fresh"].bool_value();
    search.scoped=q["scoped"].bool_value();
    auto& f=search.filter;
    f.path=wide(q["path"]);
    f.search=wide(q["words"]);
    for(auto& word:q["previous"].array_items())f.previous.push_back(wide(word));
    f.ucs={wide(q["ucs"]),wide(q["expression"]),wide(q["compact"])};
    int field=number(q["field"],42027,42037);
    if(q["field"].number_value()==42189)field=42189;
    if(field)f.metadata={wide(q["metadata"]),wide(q["match"]),field,q["leading"].bool_value()};
    return search;
}
Json readData(const fs::path& path){
    std::error_code ec;
    auto size=fs::file_size(path,ec);
    if(ec || !size || size>maxBytes)return {};
    std::ifstream input(path,std::ios::binary);
    std::string bytes(size,'\0'),error;
    if(!input.read(bytes.data(),size))return {};
    auto data=Json::parse(bytes,error);
    if(!error.empty() || data["version"].number_value()!=1)return {};
    return data;
}
bool writeData(const fs::path& path,const Json& data){
    auto bytes=data.dump();
    if(bytes.size()>maxBytes)return false;
    std::error_code ec;
    if(path.has_parent_path())fs::create_directories(path.parent_path(),ec);
    if(ec)return false;
    auto temp=path;
    temp+=".tmp";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    if(!out)return false;
    out.write(bytes.data(),bytes.size());
    out.close();
    if(out)fs::rename(temp,path,ec);
    if(out && !ec)return true;
    fs::remove(temp,ec);
    return false;
}
Json encodeSimilarity(const similarity::State& s){
    Array refs;
    for(auto& ref:s.refs)refs.emplace_back(Object{{"file",utf8(ref.file)},{"start",ref.start},
        {"end",ref.end},{"selected",ref.selected}});
    Object similar{{"references",std::move(refs)},{"scope",s.scope},{"prompt",s.prompt},{"draft",s.draft},
        {"anchor",s.anchor},{"first",s.first},{"limit",s.limit},{"weight",s.textWeight},
        {"all",s.matchAll},{"combine",s.combine}};
    if(s.result){
        Array scores;
        for(auto& row:s.result->scores)scores.emplace_back(Array{row.first,row.second});
        similar["result"]=Object{{"caption",utf8(s.result->caption)},{"files",s.result->files},
            {"scores",std::move(scores)},{"sort",s.result->sort}};
    }
    return similar;
}
similarity::State decodeSimilarity(const Json& sim){
    similarity::State s;
    for(auto& item:sim["references"].array_items()){
        auto file=wide(item["file"]);
        double start=item["start"].number_value(),end=item["end"].number_value();
        if(file.empty() || file.find_first_of(L"\r\n\t")!=file.npos || !std::isfinite(start) ||
           !std::isfinite(end) || start<0 || end<0)continue;
        s.refs.push_back({std::move(file),start,end,item["selected"].bool_value()});
    }
    s.scope=sim["scope"].string_value();
    s.prompt=sim["prompt"].string_value();
    s.draft=sim["draft"].string_value();
    s.anchor=number(sim["anchor"],0,int(s.refs.size())-1);
    s.first=number(sim["first"],0,int(s.refs.size())-1);
    for(int n:{50,100,200,500})if(sim["limit"].number_value()==n)s.limit=n;
    s.textWeight=number(sim["weight"],0,100,30);
    s.matchAll=sim["all"].bool_value();
    s.combine=sim["combine"].bool_value();
    auto& result=sim["result"];
    if(result["files"].is_string() && result["scores"].is_array()){
        auto snapshot=std::make_shared<similarity::Result>();
        snapshot->files=result["files"].string_value();
        snapshot->caption=wide(result["caption"]);
        snapshot->sort=number(result["sort"],-512,512,1);
        for(auto& score:result["scores"].array_items())
            snapshot->scores.emplace_back(score[0].string_value(),score[1].string_value());
        s.result=std::move(snapshot);
    }
    return s;
}
}

namespace browser_tabs {
namespace {
Json encode(const Tab& t){
    Array selection;
    for(auto& item:t.selected)selection.emplace_back(Array{item.index,utf8(item.name)});
    return Object{{"location",utf8(t.location)},{"address",utf8(t.address)},{"name",utf8(t.name)},{"page",t.side.page},
        {"ucs",Object{{"query",t.side.query},{"expanded",t.side.expanded},{"category",t.side.category},{"id",t.side.catId}}},
        {"top",t.top},{"selection",std::move(selection)},{"selectAll",t.selectAll},{"sort",t.sort},{"metadata",t.metadata},
        {"search",encodeSearch(t.search)},{"similarity",encodeSimilarity(t.similar)}};
}
Tab decode(const Json& data){
    Tab t;
    t.location=wide(data["location"]);
    t.address=wide(data["address"]);
    t.name=wide(data["name"]);
    t.side.page=number(data["page"],0,3);
    auto& u=data["ucs"];
    t.side.query=u["query"].string_value();
    t.side.category=u["category"].string_value();
    t.side.catId=u["id"].string_value();
    for(auto& name:u["expanded"].array_items())t.side.expanded.push_back(name.string_value());
    t.top=number(data["top"],0,INT_MAX);
    t.selectAll=number(data["selectAll"],0,INT_MAX);
    t.sort=number(data["sort"],-512,512);
    t.metadata=data["metadata"].bool_value();
    for(auto& row:data["selection"].array_items()){
        int index=number(row[0],0,INT_MAX,-1);
        if(index>=0 && row[1].is_string())t.selected.push_back({index,wide(row[1])});
    }
    t.search=decodeSearch(data["search"]);
    t.similar=decodeSimilarity(data["similarity"]);
    return t;
}
}
Session load(const fs::path& path){
    auto data=readData(path);
    Session session;
    for(auto& row:data["tabs"].array_items())
        if(row["location"].is_string() && row["page"].is_number())session.tabs.push_back(decode(row));
    session.current=number(data["current"],0,int(session.tabs.size())-1);
    return session;
}
bool save(const fs::path& path,const Session& session){
    if(session.tabs.empty())return false;
    Array tabs;
    for(auto& t:session.tabs)tabs.emplace_back(encode(t));
    return writeData(path,Object{{"version",1},{"current",session.current},{"tabs",std::move(tabs)}});
}
}

namespace saved_searches {
bool load(const fs::path& path,std::vector<Entry>& entries){
    std::error_code ec;
    if(!fs::exists(path,ec)){
        if(ec)return false;
        entries.clear();
        return true;
    }
    auto data=readData(path);
    if(!data["searches"].is_array())return false;
    std::vector<Entry> loaded;
    for(auto& row:data["searches"].array_items()){
        if(!row["location"].is_string() || !row["address"].is_string() ||
           !row["alias"].is_string() || !row["search"]["text"].is_string())return false;
        Entry entry{wide(row["location"]),wide(row["address"]),wide(row["alias"]),decodeSearch(row["search"]),{}};
        if(!row["similarity"].is_null()){
            entry.similar=decodeSimilarity(row["similarity"]);
            if(!entry.similar.result)return false;
        }
        loaded.push_back(std::move(entry));
    }
    entries=std::move(loaded);
    return true;
}
bool save(const fs::path& path,const std::vector<Entry>& entries){
    Array searches;
    for(auto& entry:entries){
        Object row{{"location",utf8(entry.location)},{"address",utf8(entry.address)},
            {"alias",utf8(entry.alias)},{"search",encodeSearch(entry.search)}};
        if(entry.similar.result)row["similarity"]=encodeSimilarity(entry.similar);
        searches.emplace_back(std::move(row));
    }
    return writeData(path,Object{{"version",1},{"searches",std::move(searches)}});
}
}
}
