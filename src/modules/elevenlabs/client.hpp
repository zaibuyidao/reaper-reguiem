#pragma once
#include "translation.hpp"
#include <filesystem>
#include <vector>

namespace eleven {
namespace fs=std::filesystem;
struct Voice { std::string id,name; };
struct Request {
    std::string key,text;
    std::optional<double> seconds;
    bool loop{};
    std::optional<translation::Request> polish;
    std::string voice,model;
    double speed=1;
    int percent=30;
    fs::path directory;
};
struct Result {
    std::string error,polished;
    std::vector<Voice> voices;
    fs::path file;
    static Result fail(std::string error){
        Result result;
        result.error=std::move(error);
        return result;
    }
};
using Cancel=const std::atomic_bool&;
using Send=translation::Transport;
using Run=Result (*)(const Request&,Cancel,Send);
struct Module {
    const char *name,*title,*button;
    Run generate,voices;
};
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
extern const Module sound;
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
extern const Module voice;
#endif
translation::Response send(const char*,const std::string&,const std::string&,Cancel);
std::string connectionError(const std::string& key,Cancel,Send transport=send);
bool validId(const std::string&);
std::string failure(int code);
Result render(const Request&,const std::string& endpoint,const std::string& body,Cancel,Send);
std::vector<fs::path> history(const fs::path&);
}
