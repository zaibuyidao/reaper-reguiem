#include "client.hpp"
#include "json11.hpp"
#include "polish.hpp"

namespace eleven {
namespace {
Result generate(const Request& r,Cancel stop,Send transport){
    if(stop)return {};
    if(!validId(r.key))return Result::fail("Check the ElevenLabs API key in AI settings.");
    if(r.seconds && !(*r.seconds>=.5 && *r.seconds<=30))
        return Result::fail("Choose a duration or time selection between 0.5 and 30 seconds.");
    if(r.percent<0 || r.percent>100)return Result::fail("Prompt influence must be 0–100%.");
    auto prompt=r.text;
    if(r.polish){
        auto task=*r.polish;
        task.text=prompt;
        auto result=translation::complete(task,translation::polish::standalone(),stop,translation::postLong);
        if(stop)return {};
        if(!result.error.empty())return Result::fail("Polish: "+result.error);
        prompt=translation::polish::clean(result.text);
        if(prompt.empty())return Result::fail("Invalid polished text. Try disabling auto-polish.");
    }
    using json11::Json;
    Json::object data{{"text",prompt},{"model_id","eleven_text_to_sound_v3"},
                      {"loop",r.loop},{"prompt_influence",r.percent/100.}};
    if(r.seconds)data["duration_seconds"]=*r.seconds;
    auto result=render(r,"/v1/sound-generation",Json(data).dump(),stop,transport);
    if(r.polish)result.polished=prompt;
    return result;
}
}
const Module sound{"Sound","AI sound generation","Generate SFX",generate,nullptr};
}
