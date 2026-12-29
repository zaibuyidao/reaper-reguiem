#include "browser_state.hpp"
#include "preview_io.hpp"
#include "silence.hpp"
#include "json11.hpp"
#include <algorithm>
#include <cmath>
#include <climits>
#include <fstream>

namespace media::browser_tabs {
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
Json encode(const Tab& t){
    const auto& f=t.search.filter;
    Array prior,refs,selection;
    for(auto& term:f.previous)prior.emplace_back(utf8(term));
    Object search{{"text",utf8(t.search.text)},{"locked",t.search.locked},{"fresh",t.search.fresh},
        {"scoped",t.search.scoped},{"path",utf8(f.path)},{"words",utf8(f.search)},{"previous",std::move(prior)},
        {"ucs",utf8(f.ucs.label)},{"expression",utf8(f.ucs.expression)},{"compact",utf8(f.ucs.compact)},
        {"metadata",utf8(f.metadata.label)},{"match",utf8(f.metadata.expression)},
        {"field",f.metadata.searchField},{"leading",f.metadata.leadingPath}};
    auto& s=t.similar;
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
    for(auto& item:t.selected)selection.emplace_back(Array{item.index,utf8(item.name)});
    return Object{{"location",utf8(t.location)},{"address",utf8(t.address)},{"name",utf8(t.name)},{"page",t.side.page},
        {"ucs",Object{{"query",t.side.query},{"expanded",t.side.expanded},{"category",t.side.category},{"id",t.side.catId}}},
        {"top",t.top},{"selection",std::move(selection)},{"selectAll",t.selectAll},{"sort",t.sort},{"metadata",t.metadata},
        {"search",std::move(search)},{"similarity",std::move(similar)}};
}
Tab decode(const Json& data){
    Tab t;
    t.location=wide(data["location"]);
    t.address=wide(data["address"]);
    t.name=wide(data["name"]);
    t.side.page=number(data["page"],0,2);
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
    auto& q=data["search"];
    t.search.text=wide(q["text"]);
    t.search.locked=q["locked"].bool_value();
    t.search.fresh=q["fresh"].bool_value();
    t.search.scoped=q["scoped"].bool_value();
    auto& f=t.search.filter;
    f.path=wide(q["path"]);
    f.search=wide(q["words"]);
    for(auto& word:q["previous"].array_items())f.previous.push_back(wide(word));
    f.ucs={wide(q["ucs"]),wide(q["expression"]),wide(q["compact"])};
    int field=number(q["field"],42027,42037);
    if(q["field"].number_value()==42189)field=42189;
    if(field)f.metadata={wide(q["metadata"]),wide(q["match"]),field,q["leading"].bool_value()};
    auto& sim=data["similarity"];
    auto& s=t.similar;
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
    return t;
}
}
Session load(const fs::path& path){
    std::error_code ec;
    auto size=fs::file_size(path,ec);
    if(ec || !size || size>maxBytes)return {};
    std::ifstream input(path,std::ios::binary);
    std::string bytes(size,'\0'),error;
    if(!input.read(bytes.data(),size))return {};
    auto data=Json::parse(bytes,error);
    if(!error.empty() || data["version"].number_value()!=1)return {};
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
    Json data=Object{{"version",1},{"current",session.current},{"tabs",std::move(tabs)}};
    auto bytes=data.dump();
    if(bytes.size()>maxBytes)return false;
    std::error_code ec;
    fs::create_directories(path.parent_path(),ec);
    if(ec)return false;
    auto temp=path;
    temp+=".tmp";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    out.write(bytes.data(),bytes.size());
    out.close();
    if(!out)return false;
    fs::rename(temp,path,ec);
    return !ec;
}
}
