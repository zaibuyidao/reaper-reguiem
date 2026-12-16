# AI sound search

The `ai_sound_search` C++17 library turns a scene description into candidate search phrases. It links to the [shared provider client](../search_translation/README.md) and json11. Its public header has no REAPER or SWELL dependencies.

## Reuse the library

Keep `suggestions.cpp`, `suggestions.hpp` and the CMake target together. Link your application to `ai_sound_search`. If you move the library, provide the `search_translation` target and set `REQUIEM_JSON11_DIR` to the json11 include directory. A caller supplies a model, credential, target language and the text to process.

```cpp
translation::Request request;
request.key = apiKey;
request.text = "A runner splashes across a wet street at night";
std::atomic_bool cancelled{false};
auto result = sound_search::generate(request, cancelled); // run off the UI thread
if (result.error.empty()) {
    auto rows = sound_search::parse(result.text);
    // Each row has a group, a keyword phrase and an optional suggested UCS category.
}
```

A UI can keep a `translation::Session session`, call `session.start(request, sound_search::prompt(request.target, counts))`, and poll on a timer. Pass the same `sound_search::Counts` to `sound_search::parse(result.text, counts)` to limit the accepted groups and phrases. Zero selects Auto for either count. Cancel on edits and call `shutdown()` before unloading. Supply another transport in tests. Only the user-selected phrases go to the search host. The model cannot trigger a search or change a filter. UCS labels are suggestions.

## REAPER adapter

- The shared [`ai_tools.cpp`](../search_translation/ai_tools.cpp) handles the menu, panel keyboard routing and action registration. The named commands are `_REQUIEM_AI_SOUND_SEARCH` in Main and `_REQUIEM_ME_AI_SOUND_SEARCH` in Media Explorer.
- `choices.hpp` groups and lays out phrases, tracks selections and handles scrolling independently of REAPER. `choice_view.cpp` draws them and handles mouse and keyboard selection. Selection updates the preview only.
- `panel.cpp` and `panel.rc` implement the modeless Win32 and SWELL dialog. The host adapter calls the existing main and Similarity submission functions. The generated phrases can be combined locally with `Match::any`, `Match::all` or `Match::description`.
- Set `REQUIEM_ENABLE_AI_SOUND_SEARCH=OFF` or remove this directory and regenerate the build. The panel, shortcut, actions and library are then excluded. Turning off `REQUIEM_ENABLE_SEARCH_TRANSLATION` excludes the shared provider, translation and both AI panels. Turning off `REQUIEM_ENABLE_SIMILARITY` leaves the main destination available.

## Offline tests

Run from the repository root. Tests use simulated responses for each provider.

```sh
cmake -S src/modules/ai_sound_search -B build/sound-search
cmake --build build/sound-search --config Release
ctest --test-dir build/sound-search -C Release --output-on-failure
```
