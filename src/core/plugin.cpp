#include "module_registry.hpp"
#include <vector>

namespace {
enum class Phase { idle, starting, running, stopping };
Phase phase = Phase::idle;
reaper_plugin_info_t* host{};
std::vector<requiem::Module> active;
bool timerRegistered{};
char description[] = "REAPER enhancements";

void service() noexcept {
    if (phase != Phase::running) return;
    for (std::size_t i = 0; i < active.size(); ++i) {
        if (!active[i].service) continue;
        try { active[i].service(); }
        catch (...) {
            // Quarantine only the failing callback until the next load.
            if (i < active.size()) active[i].service = nullptr;
        }
    }
}

bool start(const requiem::Module& module) noexcept {
    try {
        if (!module.initialize(host)) return false;
        if (module.service && !timerRegistered)
            timerRegistered = host->Register("timer", reinterpret_cast<void*>(service)) != 0;
        return !module.service || timerRegistered;
    } catch (...) { return false; }
}

void stopLast() noexcept {
    try { active.back().shutdown(); }
    catch (...) {} // Always continue unwinding the remaining modules.
    active.pop_back();
}

void unload() noexcept {
    phase = Phase::stopping;
    if (timerRegistered) {
        try { host->Register("-timer", reinterpret_cast<void*>(service)); }
        catch (...) {}
        timerRegistered = false;
    }
    while (!active.empty()) stopLast();
    host = nullptr;
    phase = Phase::idle;
}
}

extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(
        REAPER_PLUGIN_HINSTANCE, reaper_plugin_info_t* info) {
    if (!info) {
        if (phase == Phase::running) unload();
        return 0;
    }
    if (phase != Phase::idle || info->caller_version != REAPER_PLUGIN_VERSION ||
        !info->GetFunc || !info->Register) return 0;

    phase = Phase::starting;
    host = info;
    try {
        active.reserve(requiem::moduleCount);
        for (std::size_t i = 0; i < requiem::moduleCount; ++i) {
            const auto& module = requiem::modules[i];
            if (!module.initialize || !module.shutdown) {
                if (module.requirement == requiem::Requirement::optional) continue;
                unload();
                return 0;
            }
            // Include partially initialized modules in rollback.
            active.push_back(module);
            if (start(module)) continue;
            if (module.requirement == requiem::Requirement::required) {
                unload();
                return 0;
            }
            stopLast();
        }
        host->Register("ext_name", description);
        phase = Phase::running;
        return 1;
    } catch (...) { unload(); return 0; }
}
