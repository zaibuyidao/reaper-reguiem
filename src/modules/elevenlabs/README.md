# ElevenLabs audio generation

The [sound effects](../ai_sound_generation/sound.cpp) and [voice](../ai_voice_generation/voice.cpp) libraries each export a module descriptor with request functions. Both link the shared `elevenlabs` target. It owns the binary transfer, MP3 checks, storage and file history. `library.cpp` merges local histories by timestamp, including previously configured directories and the legacy layout. The optional REAPER adapter in `generation_panel.cpp`, `folders.cpp` and `audio.cpp` handles the resizable history, settings, native Media Explorer shortcuts, asynchronous work, preview, drag and insert operations. Each instance keeps separate settings, files and cancellation state.

| CMake switch | Target | Main action | Media Explorer action |
| --- | --- | --- | --- |
| `REQUIEM_ENABLE_AI_SOUND_GENERATION` | `ai_sound_generation` | `_REQUIEM_AI_SOUND_GENERATION` | `_REQUIEM_ME_AI_SOUND_GENERATION` |
| `REQUIEM_ENABLE_AI_VOICE_GENERATION` | `ai_voice_generation` | `_REQUIEM_AI_VOICE_GENERATION` | `_REQUIEM_ME_AI_VOICE_GENERATION` |

Set either flag to `OFF` or remove its directory before configuring. Removing both omits the shared UI, actions, settings field and audio client. Removing this directory also disables both integrations. Existing audio stays on disk. The host adapter uses the AI tools framework under `REQUIEM_ENABLE_SEARCH_TRANSLATION`.

## Standalone client

```sh
cmake -S src/modules/elevenlabs -B build/generation -DREQUIEM_TEST_GENERATION=ON
cmake --build build/generation --config Release
ctest --test-dir build/generation -C Release --output-on-failure
```

To move the client, keep this directory, either or both generator directories and the sibling [search_translation](../search_translation/README.md) client. Point `REQUIEM_JSON11_DIR` at json11 if its path changes. The standalone build uses C++17 and system curl. It has no dependency on REAPER or a GUI toolkit.

Fill `eleven::Request` with the text, key and a writable output directory. Pass `eleven::send` and an atomic cancellation flag to the module's `generate` callback on a worker thread. Voice generation also exposes `voices` for listing permitted voices. Pass the chosen ID, model, speed and stability. The built-in REAPER adapter reads one ElevenLabs credential for both tools. Only optional effects polishing uses a separate text provider.

- [Sound effects endpoint](https://elevenlabs.io/docs/api-reference/text-to-sound-effects/convert)
- [Voice list](https://elevenlabs.io/docs/api-reference/voices/search)
- [Text to speech endpoint](https://elevenlabs.io/docs/api-reference/text-to-speech/convert)
- [REAPER media insertion](https://www.reaper.fm/sdk/reascript/reascripthelp.html#InsertMedia)
