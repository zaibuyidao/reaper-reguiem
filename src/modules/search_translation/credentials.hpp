#pragma once
#include "translation.hpp"

namespace translation {
std::string readKey(Provider provider);
bool storeKey(Provider provider,const std::string& key);
#ifdef REQUIEM_ENABLE_ELEVENLABS
std::string elevenKey();
bool storeElevenKey(const std::string& key);
#endif
}
