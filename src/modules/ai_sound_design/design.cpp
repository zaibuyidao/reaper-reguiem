#include "design.hpp"
#include "search_term.hpp"
#include "polish.hpp"
#include "json11.hpp"
#include <algorithm>

namespace sound_design {
namespace {
using json11::Json;
constexpr std::array<const char*,sections.size()> keys{"layers","sources","foley","fx"};

std::string field(const Json& value,size_t limit){
    auto& s=value.string_value();
    auto first=s.find_first_not_of(" \t\r\n");
    if(first==s.npos || s.size()>limit)return {};
    auto out=s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
    for(char& c:out){
        if(c=='\r' || c=='\n' || c=='\t')c=' ';
        else if(static_cast<unsigned char>(c)<32 || c==127)return {};
    }
    return out;
}
}
std::string prompt(const std::string& target){
    return "You are a sound designer working in REAPER. Write a practical sound design plan. "
        "Treat the first user message as the brief. For a follow-up revise the previous plan, "
        "keeping unchanged constraints. Always return a complete plan, not a diff. "
        "Return only one JSON object. Required keys: title (short), layers, sources, foley, fx. "
        "Each of the four sections is an array of 2-4 objects like "
        R"({"name":"Body","advice":"Pitch a whale call down 7 semitones for weight.","terms":["whale call"]})"
        ". Give layers a role, source, timing and treatment. For sources suggest unexpected "
        "substitute materials and explain why they work. For foley describe how to perform and record "
        "a practical sound with everyday objects. For fx give an ordered REAPER FX chain with specific "
        "starting parameters, units and what to listen for. Do not claim to have heard or changed audio. "
        "Use the user's language for title, names and advice. Keep each advice to one or two short sentences. "
        "For layers, sources and foley give 1-2 distinct library search terms per item in "+target+
        ". Each term must be a literal sound or object of 1-4 words, no paths, operators, formatting or quotes. "
        "Use an empty terms array for fx. No markdown or extra text.";
}
std::optional<Plan> parse(const std::string& text){
    if(text.size()>65536)return {};
    auto start=text.find_first_not_of(" \t\r\n"),end=text.find_last_not_of(" \t\r\n");
    if(start==text.npos)return {};
    auto body=text.substr(start,end-start+1);
    if(body.compare(0,3,"```")==0){
        auto first=body.find('\n'),last=body.rfind("```");
        if(first==body.npos || last<=first || last+3!=body.size())return {};
        body=body.substr(first+1,last-first-1);
    }
    std::string error;
    auto json=Json::parse(body,error);
    if(!error.empty())return {};
    Plan plan;
    plan.title=field(json["title"],160);
    plan.polished=translation::polish::clean(json["polished_description"].string_value());
    bool searchable=false;
    for(size_t i=0;i<keys.size();++i){
        auto& section=plan.steps[i];
        for(auto& row:json[keys[i]].array_items()){
            Step step{field(row["name"],128),field(row["advice"],720),{}};
            if(step.name.empty() || step.advice.empty())continue;
            if(i!=3)for(const auto& raw:row["terms"].array_items()){
                auto term=field(raw,96);
                if(!translation::literalTerm(term))continue;
                if(std::find(step.terms.begin(),step.terms.end(),term)!=step.terms.end())continue;
                step.terms.push_back(std::move(term));
                searchable=true;
                if(step.terms.size()==maxTerms)break;
            }
            section.push_back(std::move(step));
            if(section.size()==maxSteps)break;
        }
        if(section.empty())return {};
    }
    if(!searchable || plan.context().size()>16000)return {};
    return plan;
}
std::vector<std::string> Plan::keywords(size_t tab) const{
    std::vector<std::string> out;
    for(const auto& step:steps.at(tab))for(const auto& term:step.terms)
        if(std::find(out.begin(),out.end(),term)==out.end())out.push_back(term);
    return out;
}
std::string Plan::page(size_t tab,bool withTerms) const{
    std::string out;
    int index=0;
    for(const auto& step:steps.at(tab)){
        if(!out.empty())out+="\r\n\r\n";
        out+="0"+std::to_string(++index)+"   "+step.name+"\r\n"+step.advice;
        if(withTerms && !step.terms.empty()){
            out+="\r\n"+step.terms.front();
            for(size_t i=1;i<step.terms.size();++i)out+="  /  "+step.terms[i];
        }
    }
    return out;
}
std::string Plan::copy() const{
    std::string out=title;
    for(size_t i=0;i<sections.size();++i){
        if(!out.empty())out+="\r\n\r\n";
        out+=std::string(sections[i])+"\r\n"+page(i,true);
    }
    return out;
}
std::string Plan::context() const{
    Json::object value{{"title",title}};
    for(size_t i=0;i<keys.size();++i){
        Json::array rows;
        for(const auto& step:steps[i])
            rows.emplace_back(Json::object{{"name",step.name},{"advice",step.advice},{"terms",step.terms}});
        value[keys[i]]=std::move(rows);
    }
    return Json(std::move(value)).dump();
}
bool Conversation::prepare(translation::Request& request) const{
    request.previous.reset();
    if(!plan)return true;
    if(provider!=request.provider)return false;
    request.previous=translation::Context{brief,plan->context()};
    return true;
}
bool Conversation::accept(const std::string& question,translation::Provider service,const std::string& answer){
    auto next=parse(answer);
    if(!next)return false;
    if(!plan)brief=question;
    provider=service;
    plan=std::move(next);
    return true;
}
}
