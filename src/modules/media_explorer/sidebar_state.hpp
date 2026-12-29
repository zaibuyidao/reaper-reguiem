#pragma once
#include <string>
#include <vector>

namespace media::sidebar {
struct State {
    int page{};
    std::string query,category,catId;
    std::vector<std::string> expanded;
};
}
