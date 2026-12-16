#pragma once
#include "translation.hpp"
#include <vector>

namespace sound_search {
struct Suggestion {
    std::string group,keywords,ucs;
};
using Suggestions=std::vector<Suggestion>;
// Zero lets the model choose a count within the automatic range.
struct Counts {
    static constexpr int maxGroups=6,maxTerms=4;
    int groups{},terms{};
    int groupCount() const{return groups>0 && groups<=maxGroups?groups:0;}
    int termCount() const{return terms>0 && terms<=maxTerms?terms:0;}
};
std::string prompt(const std::string& target,Counts counts={});
translation::Result generate(const translation::Request&,const std::atomic_bool&,
                             translation::Transport=translation::post,Counts counts={});
Suggestions parse(const std::string& content,Counts counts={},std::string* polished=nullptr);
enum class Match { any, all, description };
std::string combine(const std::vector<std::string>& terms,Match match);
}
