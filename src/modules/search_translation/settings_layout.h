#pragma once

// Shared by the Windows dialog resource and SWELL.
#if !defined(REQUIEM_ENABLE_AI_TOOLS) && defined(REQUIEM_ENABLE_SIMILARITY)
#define POLISH_LABEL "Auto-polish Similarity text with AI"
#endif

#ifdef REQUIEM_ENABLE_ELEVENLABS
#define SETTINGS_HEIGHT 216
#elif defined(POLISH_LABEL)
#define SETTINGS_HEIGHT 163
#else
#define SETTINGS_HEIGHT 148
#endif
