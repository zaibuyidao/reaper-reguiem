#pragma once
#include "translation.hpp"
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
#include "suggestions.hpp"
#endif

namespace media::translate {
// Read the credential only when the user requests an operation.
translation::Request configuredRequest();
bool polishDescriptions();
#ifdef REQUIEM_ENABLE_AI_SOUND_SEARCH
::sound_search::Counts configuredCounts();
#endif
}
