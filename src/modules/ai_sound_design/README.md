# AI sound design

The C++17 library in `design.cpp` builds separately from the REAPER adapter. It depends on json11 and the [shared completion client](../search_translation/README.md), including `search_term.hpp` and `polish.hpp`. The optional [AI sound search module](../ai_sound_search/README.md) can be built or removed independently.

## Using the library

1. Fill a `translation::Request` with the provider, model, key, target language for keywords and user text. Call `Conversation::prepare(request)`. A false return means the provider changed. Start a fresh conversation or switch back before sending.
2. Use `sound_design::prompt(request.target)` as the system message. Run `translation::complete` off the main thread or pass the request and prompt to a `translation::Session`. The REAPER panel uses `translation::postLong` to allow up to 60 seconds for a full plan.
3. If the request succeeds, pass the submitted question, provider and response text to `Conversation::accept`. A complete plan replaces the previous one. The next request carries the original brief and the latest validated plan. Credentials stay outside the conversation.
4. Use `Plan::page` and `Plan::keywords` for each section, or `Plan::copy` for the full text. Only an explicit user click submits a keyword. FX instructions remain text.

## REAPER adapter

The modeless panel in `design_panel.cpp` shares the [action and menu dispatcher](../search_translation/ai_tools.cpp), [theme and window helpers](../search_translation/ai_ui.cpp) and AI settings. Named actions are `_REQUIEM_AI_SOUND_DESIGN` in Main and `_REQUIEM_ME_AI_SOUND_DESIGN` in Media Explorer. Closing the panel cancels pending work and clears the plan.

Set `REQUIEM_ENABLE_AI_SOUND_DESIGN=OFF` or remove this directory and regenerate the plugin build to omit design. Set `REQUIEM_ENABLE_SIMILARITY=OFF` for Media Explorer search only.

## Offline tests

```sh
cmake -S src/modules/ai_sound_design -B build/sound-design
cmake --build build/sound-design --config Release
ctest --test-dir build/sound-design -C Release --output-on-failure
```
