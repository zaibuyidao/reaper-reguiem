#pragma once
#include "reaper_plugin.h"
#include <cstddef>

namespace requiem {
enum class Requirement { required, optional };

struct Module {
    bool (*initialize)(reaper_plugin_info_t*);
    // Must also release resources acquired before a failed initialize().
    void (*shutdown)();
    void (*service)() = nullptr;
    Requirement requirement = Requirement::required;
};

// Defined by the product (or the test host), in startup order.
extern const Module modules[];
extern const std::size_t moduleCount;
}
