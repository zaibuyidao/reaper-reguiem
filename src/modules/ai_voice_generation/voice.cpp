#include "voice_script.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>
#include "json11.hpp"
#include <set>

namespace eleven {
namespace {
std::string encode(const std::string& token){
    constexpr char hex[]="0123456789ABCDEF";
    std::string text;
    for(unsigned char c:token){
        text+='%';
        text+=hex[c>>4];
        text+=hex[c&15];
    }
    return text;
}
Result voices(const Request& r,Cancel stop,Send transport){
    if(!validId(r.key))return Result::fail("Set the ElevenLabs API key in AI settings.");
    std::set<std::string> seen,pages;
    Result result;
    std::string token;
    while(!stop){
        std::string url="/v2/voices?page_size=100";
        if(!token.empty())url+="&next_page_token="+encode(token);
        auto reply=transport(url.c_str(),r.key,{},stop);
        if(stop)return {};
        if(reply.status!=200)return Result::fail(failure(reply.status));
        std::string error;
        auto root=json11::Json::parse(reply.body,error);
        if(!error.empty() || !root["voices"].is_array())return Result::fail("Invalid voice list.");
        for(auto& item:root["voices"].array_items()){
            auto id=item["voice_id"].string_value(),name=item["name"].string_value();
            if(validId(id) && seen.insert(id).second)
                result.voices.push_back({id,name.empty()?id:name});
        }
        if(!root["has_more"].bool_value())break;
        token=root["next_page_token"].string_value();
        if(token.empty() || token.size()>4096 || pages.size()>=99 || !pages.insert(token).second)
            return Result::fail("Could not load all voice pages.");
    }
    if(result.voices.empty())return Result::fail("No voices found. Check your ElevenLabs voice library.");
    return result;
}
Result generate(const Request& r,Cancel stop,Send transport){
    return script::perform(r,{{{"",r.text}}},{},stop,transport);
}
}
const Module voice{"Voice","AI voice generation","Generate voice",generate,voices};

namespace script {
namespace {
using json11::Json;
string voiceFor(const Turn& turn,const Request& req,const Cast& cast){
    auto it=cast.find(turn.role);
    return it==cast.end()?req.voice:it->second;
}
string build(const Request& r,const Cue& cue,const Cast& cast,string& url,string& body){
    if(std::find(std::begin(models),std::end(models),r.model)==std::end(models) ||
       !(r.speed>=.7 && r.speed<=1.2) || r.percent<0 || r.percent>100)
        return "Check the voice model, speed and stability.";
    bool v3=r.model==models[2],v4=r.model==models[3],dialogue=cue.turns.size()>1;
    if(cue.turns.empty())return "Enter a script.";
    if(dialogue && !v3 && !v4)return "Choose Eleven v3 or v4 for multi-speaker dialogue.";
    Json::array inputs;
    std::set<string> ids;
    size_t count=0;
    for(auto& turn:cue.turns){
        auto id=voiceFor(turn,r,cast);
        if(!validId(id))return "Select a valid voice.";
        ids.insert(id);
        if(turn.text.find_first_not_of(" \t\r\n")==string::npos)return "Empty dialogue line.";
        for(unsigned char c:turn.text)if((c&0xc0)!=0x80)++count;
        inputs.emplace_back(Json::object{{"voice_id",id},{"text",turn.text}});
    }
    if(ids.size()>10)return "Split dialogue into groups of at most 10 voices.";
    if(dialogue && count>2000)return "Split long dialogue by paragraph or line (2000 characters per scene).";
    if(count>(v3?5000u:v4?100000u:r.model==models[1]?40000u:10000u))
        return "Script too long for this model. Split by line or paragraph.";
    double stability=v3?std::round(r.percent/50.)*.5:r.percent/100.;
    Json::object data{{"model_id",r.model}},settings{{"stability",stability}};
    if(dialogue){
        url="/v1/text-to-dialogue";
        data["inputs"]=std::move(inputs);
        data["settings"]=std::move(settings);
    }else{
        url="/v1/text-to-speech/"+*ids.begin();
        data["text"]=cue.turns.front().text;
        if(!v3 && !v4)settings["speed"]=r.speed;
        data["voice_settings"]=std::move(settings);
    }
    body=Json(data).dump();
    if(body.size()>27000)return "Split long text into smaller lines or paragraphs.";
    return {};
}
}
string validate(const Plan& plan,const Request& req,const Cast& cast,const std::vector<Voice>& voices){
    if(!plan.error.empty())return plan.error;
    if(plan.tagged && req.model!=models[2] && req.model!=models[3])
        return "Choose Eleven v3 or v4 to use audio tags.";
    for(auto& role:plan.roles){
        auto selected=cast.find(role);
        if(selected!=cast.end() && std::none_of(voices.begin(),voices.end(),[&](const auto& v){
            return v.id==selected->second;
        }))return "Voice unavailable for "+role+". Reassign it under Roles.";
    }
    for(size_t i=0;i<plan.cues.size();++i){
        string url,body;
        auto error=build(req,plan.cues[i],cast,url,body);
        if(!error.empty())return "Cue "+std::to_string(i+1)+": "+error;
    }
    return {};
}
Result perform(const Request& req,const Cue& cue,const Cast& cast,Cancel stop,Send send){
    string url,body;
    auto error=build(req,cue,cast,url,body);
    if(!error.empty())return Result::fail(error);
    Request job=req;
    job.text=cue.turns.front().text;
    return render(job,url,body,stop,send);
}
Clip Batch::clip()const{
    int line=next/versions;
    return {id,lineOffset+line+1,versionOffset+next%versions+1,cues.at(line).start,{}};
}
Result renderClip(const Request& req,const Cue& cue,const Cast& cast,const Clip& clip,Cancel stop,Send send){
    auto result=perform(req,cue,cast,stop,send);
    if(result.file.empty() || clip.batch.empty())return result;
    // Store only structural data. No script, voice ID or API keys in filenames.
    auto suffix="-B"+clip.batch+"-L"+std::to_string(clip.line)+"-V"+std::to_string(clip.version);
    if(clip.start>=0)suffix+="-T"+std::to_string(std::llround(clip.start*1000000.));
    auto path=result.file.parent_path()/(result.file.stem().u8string()+suffix+".mp3");
    std::error_code ec;
    fs::rename(result.file,path,ec);
    if(ec)result.error="Audio saved but could not store batch details.";
    else result.file=std::move(path);
    return result;
}
Clip identify(const fs::path& file){
    auto name=file.stem().u8string();
    auto pos=name.find("-B");
    if(pos==string::npos)return {};
    std::istringstream in(name.substr(pos+2));
    Clip clip;
    char dash{},l{},v{},t{};
    if(!std::getline(in,clip.batch,'-') || clip.batch.empty() ||
       clip.batch.find_first_not_of("0123456789")!=string::npos ||
       !(in>>l>>clip.line>>dash>>v>>clip.version) || dash!='-' || l!='L' || v!='V' ||
       clip.line<1 || clip.version<1 || clip.version>1000000)return {};
    if(!in.eof()){
        long long start{};
        if(!(in>>dash>>t>>start) || dash!='-' || t!='T' || start<0 || !in.eof())return {};
        clip.start=start/1000000.;
    }
    clip.file=file;
    return clip;
}
}
}
