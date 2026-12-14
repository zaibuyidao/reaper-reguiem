#pragma once
#include <filesystem>
#include <string>

namespace media::similarity {
namespace fs=std::filesystem;
struct Worker {
    fs::path root,job;
    std::string error;
    bool busy{};
    bool start(std::string request,const std::string& python);
    bool poll(std::string& details);
    void cancel();
    void stop();
    std::string detect() const;
    fs::path managed() const;
private:
    std::string executable;
    bool running();
#ifdef _WIN32
    void* process{};
#else
    int process{};
#endif
};
}
