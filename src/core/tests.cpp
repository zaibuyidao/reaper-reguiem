#include "module_registry.hpp"
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

extern "C" int REAPER_PLUGIN_ENTRYPOINT(REAPER_PLUGIN_HINSTANCE, reaper_plugin_info_t*);

namespace {
using Timer = void (*)();
Timer timer{};
std::string events;
enum class Fault { none, first, optional, timer, late, tick, stop, metadata };
Fault fault{};

void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << "\nObserved: " << events << '\n';
        std::exit(1);
    }
}
void expect(const char* expected) {
    check(events == expected, expected);
    events.clear();
}
int registerHook(const char* name, void* data) {
    std::string_view key(name);
    if (key == "timer") {
        check(!timer, "Duplicate timer");
        events += "+timer ";
        if (fault == Fault::timer) return 0;
        timer = reinterpret_cast<Timer>(data);
        timer(); // No services may run during startup.
    } else if (key == "-timer") {
        check(timer && timer == reinterpret_cast<Timer>(data), "Unmatched timer");
        events += "-timer ";
        timer(); // No services may run during teardown either.
        timer = nullptr;
    } else if (key == "ext_name") {
        check(std::string_view(static_cast<char*>(data)) == "REAPER enhancements", "Name changed");
        events += "name ";
        if (fault == Fault::metadata) throw 1;
    } else check(false, "Unknown registration");
    return 1;
}
reaper_plugin_info_t host{REAPER_PLUGIN_VERSION, nullptr, registerHook,
                         [](const char*) -> void* { return nullptr; }};
int load() { return REAPER_PLUGIN_ENTRYPOINT(nullptr, &host); }
void unload() {
    check(!REAPER_PLUGIN_ENTRYPOINT(nullptr, nullptr), "Unload result");
    check(!timer, "Timer survived shutdown");
}
}

namespace requiem {
const Module modules[] = {
    {nullptr, nullptr, nullptr, Requirement::optional},
    {[](reaper_plugin_info_t* info) {
        check(info == &host && !load(), "Invalid host or reentrant load");
        events += "+base ";
        return fault != Fault::first;
    }, [] { events += "-base "; }},
    {[](reaper_plugin_info_t*) {
        events += "+extra ";
        if (fault == Fault::optional) throw 1;
        return true;
    }, [] { events += "-extra "; }, [] {
        events += "extra ";
        if (fault == Fault::tick) throw 1;
    }, Requirement::optional},
    {[](reaper_plugin_info_t*) { events += "+main "; return true; },
     [] { events += "-main "; if (fault == Fault::stop) throw 1; },
     [] { events += "main "; }},
    {[](reaper_plugin_info_t*) { events += "+last "; return fault != Fault::late; },
     [] { events += "-last "; }}
};
const std::size_t moduleCount = std::size(modules);
}

int main() {
    unload();
    host.caller_version = 0;
    check(!load(), "Incompatible SDK accepted");
    host.caller_version = REAPER_PLUGIN_VERSION;
    host.Register = nullptr;
    check(!load(), "Missing Register accepted");
    host.Register = registerHook;
    auto getFunc = host.GetFunc;
    host.GetFunc = nullptr;
    check(!load(), "Missing GetFunc accepted");
    host.GetFunc = getFunc;
    expect("");

    fault = Fault::first;
    check(!load(), "Required failure ignored");
    expect("+base -base ");
    fault = Fault::timer;
    check(!load(), "Unavailable timer ignored");
    expect("+base +extra +timer -extra +main +timer -main -base ");
    fault = Fault::late;
    check(!load(), "Late failure ignored");
    expect("+base +extra +timer +main +last -timer -last -main -extra -base ");
    fault = Fault::metadata;
    check(!load(), "Exception escaped registration");
    unload();
    expect("+base +extra +timer +main +last name -timer -last -main -extra -base ");

    fault = Fault::optional;
    check(load() && timer, "Optional failure blocked startup");
    timer();
    unload();
    expect("+base +extra -extra +main +timer +last name main -timer -last -main -base ");

    fault = Fault::tick;
    check(load() && timer && !load(), "Duplicate load");
    timer();
    timer();
    expect("+base +extra +timer +main +last name extra main main ");
    fault = Fault::stop;
    unload();
    unload();
    expect("-timer -last -main -extra -base ");

    fault = Fault::none;
    check(load() && timer, "Reload failed");
    timer();
    unload();
    expect("+base +extra +timer +main +last name extra main -timer -last -main -extra -base ");
}
