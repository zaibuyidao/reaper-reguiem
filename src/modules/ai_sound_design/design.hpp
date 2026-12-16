#pragma once
#include "translation.hpp"
#include <array>
#include <vector>

namespace sound_design {
inline constexpr std::array<const char*,4> sections{"Layers","Sources","Foley","FX chain"};
inline constexpr int maxSteps=4,maxTerms=2;
struct Step {
    std::string name,advice;
    std::vector<std::string> terms;
};
struct Plan {
    std::string title;
    std::array<std::vector<Step>,sections.size()> steps;
    std::string polished;
    std::vector<std::string> keywords(size_t tab) const;
    std::string page(size_t tab,bool withTerms=false) const;
    std::string copy() const;
    std::string context() const;
};
std::string prompt(const std::string& target);
std::optional<Plan> parse(const std::string& text);

// Only a successful, validated revision replaces the current plan.
struct Conversation {
    std::optional<Plan> plan;
    std::string brief;
    translation::Provider provider{};
    bool prepare(translation::Request& request) const;
    bool accept(const std::string& question,translation::Provider service,const std::string& answer);
};
}
