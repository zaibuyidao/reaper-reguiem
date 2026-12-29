#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace media::similarity {
struct Reference {
    std::wstring file;
    double start{},end{};
    bool selected{};
    std::wstring label() const;
};
struct SearchState {
    std::vector<Reference> refs;
    std::string scope,prompt;
    int anchor{},first{},limit=100,textWeight=30;
    bool matchAll{},combine{};
};
// The live MediaDB file is temporary. Keep a copy only for saved tabs.
struct Result {
    std::wstring caption;
    std::string files;
    std::vector<std::pair<std::string,std::string>> scores;
    int sort{};
};
struct State : SearchState {
    std::string draft;
    std::shared_ptr<const Result> result;
};
}
