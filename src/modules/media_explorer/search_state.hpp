#pragma once
#include "search_filter.hpp"

namespace media::search_tags {
struct State {
    Filter filter;
    std::wstring text;
    bool scoped{},locked{},fresh{};
};
}
