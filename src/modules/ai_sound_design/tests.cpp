#include "design.hpp"
#include <cstdlib>
#include <iostream>

using namespace sound_design;
namespace {
#define CHECK(v) do{if(!(v)){std::cerr<<"Failed line "<<__LINE__<<" "<<#v<<"\n";std::exit(1);}}while(false)
std::string sent,endpoint;
translation::Response fake(const char* url,const std::string&,const std::string& body,const std::atomic_bool&){
    sent=body;endpoint=url;
    return {200,R"({"choices":[{"message":{"content":"ok"}}]})"};
}
const std::string example=R"({
    "title":"雨夜",
    "layers":[{"name":"近景","advice":"加入鞋底触地声","terms":["running shoes","running shoes","puddle splash","extra"]}],
    "sources":[{"name":"雨点","advice":"用碎米落盘","terms":["x OR y","C:\\file","metal tray"]}],
    "foley":[{"name":"脚步","advice":"录制皮鞋","terms":["leather shoes"]}],
    "fx":[{"name":"ReaEQ","advice":"高通 70 Hz","terms":["ignored"]}]
})";
}
int main(){
    CHECK(!parse("") && !parse("invalid") && !parse("{}") && !parse(R"({"layers":[{}]})"));
    CHECK(!parse(std::string(65537,'x')));
    auto plan=parse("```json\n"+example+"\n```");
    CHECK(plan && plan->keywords(0).size()==2 && plan->keywords(1).size()==1);
    CHECK(plan->keywords(1).front()=="metal tray" && plan->keywords(3).empty());
    CHECK(plan->page(2).find("录制皮鞋")!=std::string::npos);
    CHECK(plan->copy().find("70 Hz")!=std::string::npos && plan->copy().find("OR")==std::string::npos);
    CHECK(plan->copy().find("puddle splash")!=std::string::npos && plan->copy().find("extra")==std::string::npos);
    CHECK(parse(plan->context())->copy()==plan->copy());
    CHECK(plan->polished.empty());
    auto rewritten=example;
    rewritten.insert(1,R"("polished_description":"雨夜，皮鞋踏过水洼。",)");
    auto result=parse(rewritten);
    CHECK(result && result->polished=="雨夜，皮鞋踏过水洼。");
    CHECK(result->copy()==plan->copy() && result->context()==plan->context());
    auto invalid=example;
    invalid.insert(1,R"("polished_description":["wrong type"],)");
    CHECK(parse(invalid)->polished.empty());
    for(auto& service:translation::services){
        Conversation history;
        translation::Request r;
        r.provider=translation::Provider(&service-translation::services);
        r.key="test-only";r.text="雨天";r.target="French";
        std::atomic_bool stop{};
        CHECK(history.prepare(r) && !r.previous);
        CHECK(translation::complete(r,prompt(r.target),stop,fake).text=="ok");
        CHECK(sent.find("French")!=sent.npos && sent.find("assistant")==sent.npos);
        CHECK(endpoint==service.url && sent.find(r.key)==sent.npos);
        CHECK(history.accept(r.text,r.provider,example));
        r.text="更近";
        CHECK(history.prepare(r) && r.previous && r.previous->question=="雨天");
        CHECK(translation::complete(r,prompt(r.target),stop,fake).text=="ok");
        CHECK(sent.find("雨天")<sent.find("assistant") && sent.find("assistant")<sent.find("更近"));
        CHECK(sent.find("metal tray")!=sent.npos && sent.find("ignored")==sent.npos);
        CHECK(!history.accept(r.text,r.provider,"bad") && history.plan->copy()==plan->copy());
        auto revised=example;revised.replace(revised.find("70 Hz"),5,"90 Hz");
        CHECK(history.accept(r.text,r.provider,revised) && history.prepare(r));
        CHECK(r.previous->question=="雨天" && r.previous->answer.find("90 Hz")!=sent.npos);
        r.provider=r.provider==translation::Provider::openai?translation::Provider::google:translation::Provider::openai;
        CHECK(!history.prepare(r) && !r.previous);
        history={};
        CHECK(history.prepare(r) && !r.previous);
    }
    std::cout<<"Sound design tests passed.\n";
}
