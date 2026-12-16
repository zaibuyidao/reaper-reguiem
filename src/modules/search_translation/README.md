# Search translation

The `search_translation` C++17 static library accepts UTF-8 strings. It builds independently of REAPER, SWELL, Media Explorer, CLAP and Python. Its default transport uses system curl over HTTPS. The provider table in [translation.hpp](translation.hpp) defines the available endpoints and default models.

## Reuse the client

Link the `search_translation` target and include `translation.hpp`. When moving the library to a different tree, keep `translation.hpp`, `translation.cpp`, `transport.cpp` and `CMakeLists.txt` together. Set `REQUIEM_JSON11_DIR` to the directory containing the two [json11](../../../vendor/json11) sources and retain its license. Callers provide their own credentials.

```cpp
translation::Session session;  // One per search field, kept across UI ticks.

void begin(const std::string& text, const std::string& key, bool append) {
    translation::Request request;
    request.provider = translation::Provider::zhipu;
    request.key = key;
    request.text = text;
    request.target = "English";
    request.append = append;
    request.style = translation::Style::keywords;
    session.start(std::move(request));
}
```

Call `session.poll()` on each UI tick. The first poll starts the worker. A completed request yields a single `Result`. Submit its `text` when `error` is empty. Call `cancel()` on edits, plain Enter or a scope change and `shutdown()` before unloading a plugin. Starting another request supersedes the previous one. A background caller can instead invoke the synchronous `translation::translate(request, cancellationFlag)`. The optional transport argument allows offline tests.

## REAPER integration

The optional [description polishing helper](polish.hpp) adds a `polished_description` field to the existing structured requests for sound search and sound design. Direct Similarity text submissions use a separate same-language prompt when the option is enabled. Translations and searches initiated by a suggestion skip that prompt.

[settings.cpp](settings.cpp), [settings.rc](settings.rc), [credentials.cpp](credentials.cpp) and [binding.cpp](binding.cpp) implement the host adapter. The [Media Explorer interface](../media_explorer/search_translation.hpp) supplies no-op functions when built with `-DREQUIEM_ENABLE_SEARCH_TRANSLATION=OFF`. This excludes the library, json11, credential handling, keyboard interception and settings resources. The Similarity build option is independent.

The main field uses Media Explorer's existing filter parser and submit path. The Similarity description field requests a natural sound description and invokes its existing text or combined search. Returning text never simulates a second keystroke.

## Build and test without REAPER

Run these commands from the repository root. Tests use simulated provider responses and require no credentials.

```sh
cmake -S src/modules/search_translation -B build/translation -DREQUIEM_TEST_TRANSLATION=ON
cmake --build build/translation --config Release
ctest --test-dir build/translation -C Release --output-on-failure
```
