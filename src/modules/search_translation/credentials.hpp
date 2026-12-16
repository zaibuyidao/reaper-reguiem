#pragma once
#include "translation.hpp"

namespace translation {
std::string readKey(Provider provider);
bool storeKey(Provider provider,const std::string& key);
}
