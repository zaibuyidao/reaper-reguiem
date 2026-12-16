#pragma once

// Shared by the Windows dialog resource and SWELL.
#if defined(REQUIEM_ENABLE_AI_TOOLS) && defined(REQUIEM_ENABLE_SIMILARITY)
#define POLISH_LABEL "Auto-polish descriptions in AI tools and Similarity"
#elif defined(REQUIEM_ENABLE_AI_TOOLS)
#define POLISH_LABEL "Auto-polish descriptions in AI tools"
#elif defined(REQUIEM_ENABLE_SIMILARITY)
#define POLISH_LABEL "Auto-polish Similarity text with AI"
#endif

#ifdef POLISH_LABEL
#define SETTINGS_HEIGHT 163
#else
#define SETTINGS_HEIGHT 148
#endif
