#include "client.hpp"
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
    if(!validId(r.voice))return Result::fail("Select a voice first.");
    if((r.model!="eleven_multilingual_v2" && r.model!="eleven_flash_v2_5") ||
       !(r.speed>=.7 && r.speed<=1.2) || r.percent<0 || r.percent>100)
        return Result::fail("Check the voice model, speed and stability.");
    using json11::Json;
    Json data=Json::object{{"text",r.text},{"model_id",r.model},
        {"voice_settings",Json::object{{"speed",r.speed},{"stability",r.percent/100.}}}};
    return render(r,"/v1/text-to-speech/"+r.voice,data.dump(),stop,transport);
}
}
const Module voice{"Voice","AI voice generation","Generate voice",generate,voices};
}
