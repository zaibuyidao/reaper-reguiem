#pragma once
#include "translation.hpp"

namespace translation {
enum class Auth { bearer, xiKey };
// Only call with a trusted endpoint and serialized JSON. Empty body selects GET.
Response sendRequest(const char*,const std::string&,const std::string&,
                     const std::atomic_bool&,int timeout,size_t limit,Auth);
}
