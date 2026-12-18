#include "voice_script.hpp"
#include "json11.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
namespace {
using namespace eleven;
using namespace eleven::script;
void check(bool ok,const char* test){if(!ok)throw std::runtime_error(test);}
using json11::Json;
string url;
Json data;
int calls{};
translation::Response mock(const char* path,const string&,const string& body,Cancel){
    url=path;++calls;
    string error;
    data=Json::parse(body,error);
    check(error.empty(),"bad JSON");
    return {200,string("\xff\xfb\x90\0",4)+string(413,'\0')};
}
string ai;
translation::Response tagsReply(const char*,const string&,const string&,Cancel){
    return {200,Json(Json::object{{"choices",Json::array{Json::object{{"message",Json::object{{"content",ai}}}}}}}).dump()};
}
void test(const fs::path& base){
    auto txt=parseFile("\xef\xbb\xbf甲：你好\r\n乙: Hi\r\n\r\nOK",".TXT");
    auto scene=parse(txt.text,whole);
    check(scene.roles.size()==2 && scene.dialogue && scene.cues.size()==1,"roles");
    check(parse(txt.text,paragraphs).cues.size()==2 && parse(txt.text,lines).cues.size()==3,"split");
    check(parse("Please come at 12:30",whole).roles.empty(),"clock in prose");
    check(dialogueOffset("@00:00:03.200 甲：Hello")==string("@00:00:03.200 甲：").size(),"manual tag after prefix");
    auto csv=parseFile("role,text,start\r\n甲,\"A \"\"quote\"\", ok\",1.25\r\n乙,\"又一\n句\",3",".csv");
    check(csv.timed && csv.text=="@00:00:01.250 甲: A \"quote\", ok\n@00:00:03.000 乙: 又一 句","quoted csv");
    check(!parseFile("role,text\n甲,\"bad",".csv").error.empty(),"bad csv");
    check(!parseFile("\xc0\x80",".txt").error.empty(),"bad UTF8");
    auto srt=parseFile("1\r\n00:00:01,210 --> 00:00:03,000\r\n甲：别动！\r\n\r\n2\r\n01:01:03,012 --> 01:01:04,000\r\n乙: Hello\r\nthere",".srt");
    auto plan=parse(srt.text,lines);
    check(srt.timed && plan.cues.size()==2 && plan.cues[1].start==3663.012 &&
          plan.cues[1].turns[0].text=="Hello there","SRT timing");
    check(!parse(srt.text,whole).error.empty() && !parseFile("bad",".srt").error.empty(),"timing protection");
    check(timestamp(1.123456)=="@00:00:01.123456","region precision");
    std::atomic_bool stop{false};
    translation::Request task;
    task.key="offline";
    ai=R"(["angry","whispers"])";
    check(autoTag(srt.text,task,stop,tagsReply).polished=="@00:00:01.210 甲：[angry] 别动！\n@01:01:03.012 乙: [whispers] Hello there","preserve words");
    ai=R"(["happy"])";
    check(autoTag("Mary: Oh [sighs] no.\r\nJohn: hi",task,stop,tagsReply).polished==
          "Mary: Oh [sighs] no.\r\nJohn: [happy] hi","preserve embedded tags and CRLF");
    check(!autoTag(srt.text,task,stop,tagsReply).error.empty(),"reject missing labels");
    ai=R"(["sad","overwrite"])";
    check(!autoTag(srt.text,task,stop,tagsReply).error.empty(),"reject rewritten script");
    Cast cast{{"甲","Alice"},{"乙","Bob"}};
    check(loadCast(saveCast(cast))==cast,"save roles");
    Request req;req.voice="fallback";req.key="offline";req.directory=base;req.text="script";req.model=models[3];
    auto response=perform(req,scene.cues[0],cast,stop,mock);
    check(response.error.empty() && url.find("text-to-dialogue")!=url.npos && data["inputs"][1]["voice_id"]=="Bob","dialogue");
    check(!validate(plan,req,cast,{{"Alice","A"}}).empty(),"missing role");
    Batch batch{plan.cues,cast,"12345",3};
    for(;batch.next<batch.total();++batch.next){
        auto clip=batch.clip();
        auto r=renderClip(req,batch.cues[clip.line-1],cast,clip,stop,mock);
        auto saved=identify(r.file);
        check(r.error.empty() && fs::exists(r.file) && saved.batch=="12345" && saved.line==clip.line &&
              saved.version==clip.version && saved.start==clip.start,"clip metadata");
        check(data["model_id"]=="eleven_v4" && data["voice_settings"]["speed"].is_null() &&
              url.find(clip.line==1?"Alice":"Bob")!=url.npos,"voice selection");
    }
    check(history(base).size()==7,"distinct variations");
    check(plan.cues[0].source=="甲：别动！","saved text excludes timing");
    Batch redo{{plan.cues[1]},cast,"12345",1,0,1,5};
    auto clip=redo.clip();
    check(clip.line==2 && clip.version==6 && clip.start==3663.012,"single cue regeneration");
    auto sixth=renderClip(req,redo.cues.front(),cast,clip,stop,mock);
    check(identify(sixth.file).version==6,"additional version from history");
    req.model=models[2];req.percent=38;
    perform(req,plan.cues[0],cast,stop,mock);
    check(data["voice_settings"]["stability"].number_value()==.5,"v3 stability");
    check(data["voice_settings"]["speed"].is_null(),"skip v3 speed");
    req.model=models[1];
    check(!validate(parse("[sad] wait",lines),req,{},{}).empty(),"unsupported tags");
    stop=true;
    int n=calls;
    check(perform(req,plan.cues[0],cast,stop,mock).file.empty() && n==calls,"cancel");
}
}
int main(){
    auto root=std::filesystem::temp_directory_path()/("requiem-lines-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    try{
        if(!std::filesystem::create_directory(root))return 1;
        test(root);
        std::filesystem::remove_all(root);
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
