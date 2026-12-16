#include "translation.hpp"
#include "polish.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace translation;
using namespace std::chrono_literals;
namespace {
#define CHECK(cond) do {if(!(cond)){std::cerr<<"Failed at "<<__LINE__<<": "<<#cond<<"\n";std::exit(1);}}while(false)
std::string payload,endpoint;
Response reply;
int calls=0;
Response capture(const char* url,const std::string& key,const std::string& json,const std::atomic_bool&){
    CHECK(key=="fake-secret");
    ++calls;
    payload=json;
    endpoint=url;
    return reply;
}
std::atomic_bool started{false};
Response late(const char*,const std::string&,const std::string& json,const std::atomic_bool& stop){
    if(json.find("first")!=json.npos){
        started=true;
        while(!stop)std::this_thread::sleep_for(1ms);
        return {200,R"({"choices":[{"message":{"content":"stale"}}]})"};
    }
    return {200,R"({"choices":[{"message":{"content":"latest"}}]})"};
}
}
int main(){
    std::atomic_bool stop{false};
    Request q;
    q.key="fake-secret";
    q.text="雨打\"车窗\" \\ test";
    CHECK(q.target=="English");
    reply={200,R"({"choices":[{"finish_reason":"stop","message":{"reasoning_content":"ignore","content":" rain \u9732 \ud83c\udf27\n"}}]})"};
    for(auto p:{Provider::openai,Provider::google,Provider::deepseek,Provider::zhipu}){
        q.provider=p;
        q.model=services[size_t(p)].model;
        CHECK(translate(q,stop,capture).text=="rain 露 🌧");
        CHECK(endpoint==services[size_t(p)].url);
        CHECK(payload.find(q.key)==payload.npos && payload.find(q.model)!=payload.npos);
        CHECK(payload.find(R"(雨打\"车窗\" \\ test)")!=payload.npos);
        CHECK(payload.find("keywords")!=payload.npos && payload.find("English")!=payload.npos);
    }
    q.target="日本語";
    q.append=true;
    q.style=Style::description;
    CHECK(translate(q,stop,capture).text==q.text+" rain 露 🌧");
    CHECK(payload.find(q.target)!=payload.npos && payload.find("description")!=payload.npos);
    CHECK(payload.find("polished_description")==payload.npos && payload.find("Polish only")==payload.npos);
    CHECK(polish::clean("  雨夜，鞋底踩过水洼。\n")=="雨夜，鞋底踩过水洼。");
    CHECK(polish::clean(" \r\n").empty() && polish::clean("one\nanother").empty());
    CHECK(polish::clean(std::string(4097,'x')).empty() && polish::clean("{\"bad\":1}").empty());
    CHECK(complete(q,polish::standalone(),stop,capture).text=="rain 露 🌧");
    CHECK(payload.find("original language")!=payload.npos && payload.find(q.target)==payload.npos);
    CHECK(payload.find("Translate the user's")==payload.npos);
    for(auto body:{"bad",R"({"choices":[]})",R"({"choices":[{"message":{"content":"  "}}]})",
                   R"({"choices":[{"finish_reason":"length","message":{"content":"partial"}}]})",
                   R"({"choices":[{"message":{"content":"two\nlines"}}]})"}){
        reply={200,body};
        auto value=translate(q,stop,capture);
        CHECK(value.text.empty() && !value.error.empty());
    }
    for(int status:{0,400,401,403,404,429,500}){
        reply={status,"fake-secret"};
        auto value=translate(q,stop,capture);
        CHECK(value.text.empty() && !value.error.empty() && value.error.find("fake-secret")==value.error.npos);
    }
    calls=0;
    q.key="bad\r\nheader";
    CHECK(!translate(q,stop,capture).error.empty());
    q.key="fake-secret";
    q.text=" \t";
    CHECK(!translate(q,stop,capture).error.empty() && calls==0);
    q.text="first";
    q.append=false;
    Session session(late);
    session.start(q);
    CHECK(!session.poll());
    for(int i=0;i<2000 && !started;++i)std::this_thread::sleep_for(1ms);
    CHECK(started);
    q.text="second";
    session.start(q);
    std::optional<Result> value;
    for(int i=0;i<2000 && !value;++i){
        value=session.poll();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(value && value->text=="latest" && !session.poll());
    session.start(q);
    session.cancel();
    CHECK(!session.poll());
    session.shutdown();
    std::cout<<"Search translation tests passed.\n";
}
