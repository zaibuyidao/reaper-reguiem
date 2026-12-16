#include "suggestions.hpp"
#include "choices.hpp"
#include "panel_size.hpp"
#include "polish.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace sound_search;
namespace {
#define CHECK(expr) do{if(!(expr)){std::cerr<<"Failed line "<<__LINE__<<" "<<#expr<<"\n";std::exit(1);}}while(false)
std::string body,endpoint;
int calls{};
translation::Response fake(const char* url,const std::string& key,const std::string& text,const std::atomic_bool&){
    CHECK(key=="test-secret");
    ++calls;
    body=text;
    endpoint=url;
    return {200,R"({"choices":[{"message":{"content":"{\n\"groups\":[{\"group\":\"雨声\",\"ucs\":\"WEATHER\",\"keywords\":[\"rain\",\"rainfall\"]}]}"}}]})"};
}
}
int main(){
    auto restore=[](const char* saved){
        return PanelSize::restore(saved,595,304,402,46,1904,995);
    };
    auto initial=restore(nullptr);
    CHECK(initial.width+16==418 && initial.input+46+39==131 && initial.results==0);
    CHECK(restore("bad data").width==initial.width);
    CHECK(restore("800 100 210 0 304").input==initial.input);
    auto stored=PanelSize{573,83,157}.encode(595,304);
    auto restored=restore(stored.c_str());
    CHECK(restored.width==573 && restored.input==83 && restored.results==157);
    auto scaled=PanelSize::restore(stored.c_str(),1190,608,805,93,2400,1300);
    CHECK(scaled.width==1146 && scaled.input==166 && scaled.results==314);
    auto limited=restore("5000 3000 0 595 304");
    CHECK(limited.width==1904 && limited.input==995 && limited.results==0);
    auto tiny=restore("1 1 0 595 304");
    CHECK(tiny.width==initial.width && tiny.input==initial.input);
    std::atomic_bool stop{false};
    translation::Request req;
    req.text="雨夜的街道\n皮鞋踩过水坑";
    req.key="test-secret";
    req.target="Français";
    for(auto p:{translation::Provider::openai,translation::Provider::google,
                translation::Provider::deepseek,translation::Provider::zhipu}){
        req.provider=p;
        auto result=generate(req,stop,fake);
        CHECK(result.error.empty() && parse(result.text).size()==2);
        CHECK(endpoint==translation::services[size_t(p)].url);
        CHECK(body.find(req.key)==body.npos && body.find("Français")!=body.npos);
        CHECK(body.find("groups")!=body.npos && body.find("街道\\n皮鞋")!=body.npos);
    }
    auto rows=parse(R"json({"groups":[{"group":"脚步","ucs":"FOOTSTEPS","keywords":[" Shoes ","shoes","",42,"evil\ntext","footsteps"]},
                   {"group":"Rain","keywords":["rain","OR","x OR y","/private/file","( wind )","^WAT$"]}]})json");
    CHECK(rows.size()==3 && rows[0].keywords=="Shoes" && rows[1].ucs=="FOOTSTEPS" && rows[2].group=="Rain");
    CHECK(parse("bad").empty() && parse("{}").empty() && parse(R"({"groups":["string"]})").empty());
    const auto varied=R"({"groups":[{"group":"x","keywords":["OR"]},
        {"group":"rain","keywords":["one","two","three","four","five"]},
        {"group":"rain","keywords":["extra"]},{"group":"city","keywords":["two","bus","tram"]}]})";
    CHECK(parse(varied).size()==5);
    CHECK(parse(varied,{1,4}).size()==4);
    CHECK(parse(varied,{1,1}).size()==1);
    CHECK(parse(varied,{0,2}).size()==4);
    CHECK(parse(varied,{2,1})[1].keywords=="two");
    CHECK(parse(varied,{-2,12}).size()==5);
    CHECK(prompt(req.target).find("2-5 groups with 2-3")!=std::string::npos);
    CHECK(prompt(req.target,{0,4}).find("2-5 groups with exactly 4")!=std::string::npos);
    CHECK(prompt(req.target,{1,0}).find("exactly 1 group with 2-3")!=std::string::npos);
    CHECK(generate(req,stop,fake,{6,4}).error.empty());
    CHECK(body.find("exactly 6 groups with exactly 4")!=body.npos);
    auto json=generate(req,stop,fake).text;
    std::string polished;
    auto system=prompt(req.target);
    CHECK(system.find("polished_description")==system.npos);
    translation::polish::includeIn(system);
    CHECK(system.find("polished_description")!=system.npos && system.find(req.target)!=system.npos);
    auto response=json;
    response.insert(1,R"("polished_description":"夜雨中，皮鞋踩过水洼。",)");
    CHECK(parse(response,{},&polished).size()==2 && polished=="夜雨中，皮鞋踩过水洼。");
    CHECK(parse(json,{},&polished).size()==2 && polished.empty());
    CHECK(parse(R"({"polished_description":"bad"})",{},&polished).empty() && polished.empty());
    CHECK(parse("```json\n"+json+"\n```").size()==2);
    CHECK(combine({"rain","wet pavement"},Match::any)=="rain OR wet pavement");
    CHECK(combine({"rain","wet pavement"},Match::all)=="rain wet pavement");
    CHECK(combine({"rain","wet pavement"},Match::description)=="rain, wet pavement");
    Choices chips;
    chips.assign({{"Shoes","hard soles","FOOTSTEPS"},{"Water","splash","WATER"},
                  {"Shoes","running","FOOTSTEPS"}});
    auto measure=[](const std::string& word){return int(word.size()*7);};
    chips.layout(400,30,measure);
    CHECK(chips.lines==2 && chips.items[1].line==0 && chips.selected().empty());
    chips.toggle(2);
    chips.toggle(0);
    CHECK(combine(chips.selected(),Match::any)=="hard soles OR splash");
    chips.layout(185,30,measure);
    CHECK(chips.lines==3 && combine(chips.selected(),Match::description)=="hard soles, splash");
    chips.toggle(0);
    CHECK(combine(chips.selected(),Match::any)=="splash");
    chips.toggle(2);
    CHECK(chips.selected().empty());
    chips.assign({{"Wind","A",""},{"Wind","B",""}});
    for(int pitch:{30,35,42,70}){
        chips.layout(600,pitch,measure);
        int gap=2*Choices::inset(pitch);
        CHECK(chips.items[0].width>=(pitch-gap)*3/2);
        CHECK(chips.items[1].x==chips.items[0].x+chips.items[0].width+gap);
    }
    chips.assign(Suggestions(18,{"Rain","extended outdoor summer rain",""}));
    chips.layout(150,30,measure);
    CHECK(chips.lines==18 && chips.visible()==6);
    chips.focus(17);
    chips.toggle(17);
    CHECK(chips.first==12 && chips.selected().size()==1);
    chips.setPageSize(10);
    CHECK(chips.visible()==10 && chips.first==8);
    chips.setPageSize(2);
    chips.focus(17);
    CHECK(chips.visible()==2 && chips.first==16);
    chips.setPageSize(0);
    chips.focus(17);
    CHECK(chips.visible()==1 && chips.first==17);
    chips.setPageSize(22);
    CHECK(chips.visible()==18 && chips.first==0 && chips.selected().size()==1);
    chips.setPageSize(6);
    chips.focus(17);
    chips.scroll(-20);
    CHECK(chips.first==0 && chips.selected().size()==1);
    chips.assign({});
    CHECK(chips.items.empty() && chips.selected().empty() && chips.cursor==-1);
    calls=0;
    stop=true;
    CHECK(generate(req,stop,fake).text.empty() && !calls);
    stop=false;
    req.key.clear();
    CHECK(!generate(req,stop,fake).error.empty() && !calls);
    req.key="test-secret";
    translation::Session session(fake);
    session.start(req,prompt(req.target));
    session.cancel();
    CHECK(!session.poll() && !calls);
    session.start(req,prompt(req.target,{3,2}));
    std::optional<translation::Result> result;
    for(int i=0;i<2000 && !result;++i){
        result=session.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(result && parse(result->text).size()==2 && calls==1);
    CHECK(body.find("exactly 3 groups with exactly 2")!=body.npos);
    session.shutdown();
    std::cout<<"AI sound search tests passed.\n";
}
