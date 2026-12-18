#include "client.hpp"
#include "library.hpp"
#include "history.hpp"
#include "json11.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace eleven;
using json11::Json;
void check(bool value,const char* label){if(!value)throw std::runtime_error(label);}
std::string path;
Json payload;
int calls{};
std::string audio=std::string("\xff\xfb\x90\0",4)+std::string(413,'\0');
translation::Response reply{200,audio};
translation::Response mock(const char* url,const std::string& key,const std::string& json,Cancel){
    check(key=="offline-key","shared key");
    path=url;
    ++calls;
    if(json.empty()){
        if(path.find("next_page_token")==path.npos)
            return {200,R"({"voices":[{"name":"林澜","voice_id":"id_A"}],"has_more":true,"next_page_token":"b="})"};
        return {200,R"({"voices":[{"voice_id":"id_A"},{"voice_id":"B2"},{"voice_id":"a/b"}]})"};
    }
    std::string error;
    payload=Json::parse(json,error);
    check(error.empty(),"valid JSON");
    return reply;
}
void testConnection(){
    std::atomic_bool stop{false};
    auto probe=[](const char* url,const std::string& key,const std::string& json,Cancel){
        check(std::string(url)=="/v2/voices?page_size=1&include_total_count=false" &&
              key=="draft-key" && json.empty(),"read-only test with current key");
        return reply;
    };
    check(!connectionError("",stop,probe).empty(),"missing ElevenLabs key");
    check(!connectionError("invalid key",stop,probe).empty(),"malformed ElevenLabs key");
    reply={200,R"({"voices":[]})"};
    check(connectionError("draft-key",stop,probe).empty(),"connected without saved voices");
    reply={200,"<html>error</html>"};
    check(!connectionError("draft-key",stop,probe).empty(),"reject unexpected reply");
    reply={401,R"({"detail":{"status":"missing_permissions"}})"};
    check(connectionError("draft-key",stop,probe).find("Voices Read")!=std::string::npos,"limited key");
    reply={401,"draft-key"};
    auto message=connectionError("draft-key",stop,probe);
    check(!message.empty() && message.find("draft-key")==message.npos,"redacted connection error");
    stop=true;
    check(connectionError("cancelled",stop,probe).empty(),"cancelled check");
    reply={200,audio};
}
void testLibrary(const fs::path& base){
    Library lib(base,{});
    check(lib.root==base/"Requiem"/"ElevenLabs","default library");
    check(!Library(base,lib.settings()).addShortcut.has_value(),"legacy shortcut preference");
    lib.addShortcut=true;
    check(Library(base,lib.settings()).addShortcut==true,"shortcut at default folder");
    auto effects=lib.directory(false),voiceDir=lib.directory(true);
    auto legacy=base/"Requiem"/"Data"/"Generated";
    check(effects==lib.root/"Sound Effects" && voiceDir==lib.root/"Voice","separate directories");
    auto write=[](const fs::path& path){
        fs::create_directories(path.parent_path());
        std::ofstream(path,std::ios::binary)<<"fixture";
    };
    write(legacy/"Sound"/"EL-20261215-082050-123456.mp3");
    write(legacy/"Voice"/"EL-20261215-082051-123456.mp3");
    for(int i=0;i<64;++i)write(effects/("EL-20261216-120000-"+std::to_string(100000+i)+".mp3"));
    write(effects/"EL-unfinished.mp3.part");
    write(effects/"other.mp3");
    write(voiceDir/"EL-20261216-120000-000000.mp3");
    check(lib.files(false).size()==65 && lib.files(true).size()==2,"uncapped local and legacy history");
    auto custom=base/fs::u8path("音频 files");
    lib.change(custom/"");
    write(lib.directory(false)/"EL-20261217-021011-000000.mp3");
    write(lib.directory(true)/"EL-20261217-021011-000001.mp3");
    Library reopened(base,lib.settings());
    check(reopened.addShortcut==true,"shortcut follows custom folder");
    reopened.addShortcut=false;
    check(Library(base,reopened.settings()).addShortcut==false,"explicit unchecked shortcut");
    check(reopened.root==custom && reopened.files(true).size()==3,"custom folder round trip");
    auto paths=reopened.files(false);
    check(paths.size()==66 && paths.front().parent_path()==legacy/"Sound" &&
          paths.back().parent_path()==custom/"Sound Effects","merge in timestamp order");
    reopened.change(reopened.defaultRoot());
    reopened.change(custom/".");
    check(reopened.files(false)==paths && reopened.previous.size()==1,"switch without duplicates");
    check(Library(base,"bad JSON").root==lib.defaultRoot(),"invalid settings");
    auto ini=base/"shortcuts.ini";
    check(!hasShortcut(ini,"[reaper_explorer]",custom).has_value(),"unreadable INI");
    std::ofstream(ini,std::ios::binary)<<"[REAPER]\r\nShortcut0="<<custom.u8string()
        <<"\r\n[reaper_explorer]\r\nNbShortcuts=2\r\nShortcut0=sounds.ReaperFileList\r\n"
        <<"ShortcutT0="<<effects.u8string()<<"\r\nShortcut1="<<(custom/"").u8string()
        <<"\r\nShortcut2="<<effects.u8string()<<"\r\n[reaper_sexplorer]\r\nNbShortcuts=1\r\nShortcut0="
        <<voiceDir.u8string()<<"\r\n";
    check(hasShortcut(ini,"[reaper_explorer]",custom).value_or(false),"native shortcut with separator");
    check(!hasShortcut(ini,"[reaper_explorer]",effects).value_or(true),"ignore caption and stale slots");
    check(hasShortcut(ini,"[reaper_sexplorer]",voiceDir).value_or(false),"SWELL section");
}
void testJournal(const fs::path& root){
    Journal log;
    auto state=root/"state"/"voice.json";
    check(log.load(state),"new journal");
    log.draft="甲：你好！\r\n乙：是我。";log.count=3;log.autoplay=true;
    std::vector<fs::path> files;
    for(int i=0;i<5;++i){
        files.push_back(root/(std::to_string(i)+".mp3"));
        auto& item=log.records[files.back()];
        item.batch="456";item.line=i==4?1:i/2+1;item.version=i==4?3:i%2+1;
        item.favorite=i==1;item.loop=true;item.seconds=2.7;item.percent=46;
        item.text="rain";item.original="原始描述";
    }
    log.pick(files[1]);log.pick(files[2]);log.last=files[1];
    check(log.nextVersion(files[0])==4,"regeneration number");
    check(log.save() && log.save(),"replace journal");
    Journal reload;
    check(reload.load(state) && reload.draft==log.draft && reload.last==files[1] &&
          reload.autoplay && reload.count==3,"restore workspace");
    auto rows=reload.rows(files,true);
    check(rows.size()==2 && rows.back().versions.size()==3 &&
          rows.back().selected==files[1] && rows.front().selected==files[2],"per-line picks");
    check(reload.rows(files,false).size()==5,"independent sound candidates");
    check(reload.rows(files,true,true).size()==1,"favorites only");
    reload.records[files[1]].removed=true;
    check(reload.rows(files,true,true).empty() && reload.rows(files,true).back().selected==files[0],"hidden version");
    Request req;
    reload.get(files[2]).apply(req);
    check(req.text=="rain" && req.seconds==2.7 && req.loop && req.percent==46 && req.key.empty(),"reuse parameters");
    std::ofstream(state)<<"not JSON";
    check(!reload.load(state) && !reload.save(),"protect unreadable journal");
}
void test(const fs::path& root){
    std::atomic_bool stop{false};
    Request r;
    r.key="offline-key";r.text="雨夜 \"鞋子\"\nwater";r.directory=root/"audio";
    Run run{};
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
    run=sound.generate;
    r.loop=true;
    auto fx=run(r,stop,mock);
    check(fx.error.empty() && fs::file_size(fx.file)==audio.size(),"binary MP3");
    check(path=="/v1/sound-generation?output_format=mp3_44100_128" &&
          payload["text"]==r.text && payload["loop"].bool_value() &&
          payload["prompt_influence"].number_value()==.30 &&
          !payload.object_items().count("duration_seconds"),"auto duration and loop");
    r.seconds=30.1;
    auto count=calls;
    check(!run(r,stop,mock).error.empty() && calls==count,"duration outside limits");
    r.seconds=2.5;
    check(run(r,stop,mock).error.empty() && payload["duration_seconds"].number_value()==2.5,"selection");
    check(history(r.directory).size()==2,"separate versions");
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    r.directory=root/"voice";
    auto list=voice.voices(r,stop,mock);
    check(list.voices.size()==2 && list.voices[0].name=="林澜" &&
          path.find("next_page_token=%62%3D")!=path.npos,"paginated voices");
    run=voice.generate;
    r.model="eleven_multilingual_v2";r.voice="../bad";r.percent=55;r.speed=1.2;
    auto before=calls;
    check(!run(r,stop,mock).error.empty() && calls==before,"voice ID validation");
    r.voice="id_A";
    auto vo=run(r,stop,mock);
    check(vo.error.empty() && path=="/v1/text-to-speech/id_A?output_format=mp3_44100_128" &&
          payload["text"]==r.text && payload["voice_settings"]["speed"].number_value()==1.2 &&
          payload["voice_settings"]["stability"].number_value()==.55 &&
          payload["model_id"]==r.model,"voice settings and verbatim script");
    check(history(r.directory).size()==1,"independent voice history");
#endif
    auto files=history(r.directory);
    reply={200,"{\"detail\":\"no audio\"}"};
    check(!run(r,stop,mock).error.empty(),"non audio");
    reply={200,audio.substr(0,40)};
    check(!run(r,stop,mock).error.empty(),"truncated audio");
    reply={401,"offline-key"};
    auto error=run(r,stop,mock).error;
    check(!error.empty() && error.find(r.key)==error.npos,"redact API error");
    int n=calls;
    stop=true;
    check(run(r,stop,mock).file.empty() && n==calls,"cancelled");
    stop=false;r.key="bad\nheader";
    check(!run(r,stop,mock).error.empty() && n==calls,"invalid key");
    check(files==history(r.directory),"failures preserve history");
    for(auto& file:fs::directory_iterator(r.directory))
        check(file.path().extension()==".mp3","no partial files");
}
}
int main(){
    auto dir=fs::temp_directory_path()/("requiem-generation-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    try{
        testConnection();
        if(!fs::create_directory(dir))return 1;
        testLibrary(dir);
        testJournal(dir);
        test(dir);
        fs::remove_all(dir);
        std::cout<<"Offline generation tests passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
