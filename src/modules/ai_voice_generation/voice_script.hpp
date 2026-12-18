#pragma once
#include "client.hpp"
#include <map>
#include <cstdint>

namespace eleven::script {
using std::string;
using Cast=std::map<string,string>;
constexpr size_t maxScriptBytes=1024*1024;
constexpr const char* models[]={"eleven_multilingual_v2","eleven_flash_v2_5","eleven_v3","eleven_v4"};
constexpr const char* names[]={"Multilingual v2","Flash v2.5","Eleven v3","Eleven v4"};
constexpr const char* tags[]={"happy","sad","angry","nervous","scared","surprised","curious",
    "whispers","shouts","sarcastically","excited","hesitant","laughs","crying","sighs","clears throat","gasps"};
constexpr const char* modes[]={"Whole script","By line","By paragraph"};
enum Mode { whole,lines,paragraphs };
struct Turn {string role,text;};
struct Cue {
    std::vector<Turn> turns;
    double start=-1;
    string source;
};
struct Plan {
    std::vector<Cue> cues;
    std::vector<string> roles;
    bool timed{},tagged{},dialogue{};
    string error;
};
struct Clip {
    string batch;
    int line{},version{};
    double start=-1;
    fs::path file;
};
struct Batch {
    std::vector<Cue> cues;
    Cast cast;
    string id;
    int versions=1,next=0;
    int lineOffset=0,versionOffset=0;
    int total()const{return int(cues.size())*versions;}
    Clip clip()const;
};
struct Import {string text,error;bool timed{};};
string timestamp(double seconds);
size_t dialogueOffset(const string& line);
Import parseFile(string data,string extension);
Plan parse(const string& script,Mode grouping);
string validate(const Plan&,const Request&,const Cast&,const std::vector<Voice>&);
Result perform(const Request&,const Cue&,const Cast&,Cancel,Send);
Result renderClip(const Request&,const Cue&,const Cast&,const Clip&,Cancel,Send);
Clip identify(const fs::path&);
Result autoTag(const string&,translation::Request,Cancel,translation::Transport=translation::postLong);
string saveCast(const Cast&);
Cast loadCast(const string&);
}
