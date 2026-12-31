# Requiem

English · [简体中文](README.zh-CN.md)

Requiem is a native REAPER extension for browsing, previewing, and arranging audio directly from Media Explorer.

## Core features

- View waveforms and embedded cover art in the file list and preview pane.
- Search Media Explorer databases locally with CLAP using reference audio or English descriptions.
- Open **Requiem → AI → AI sound search...**, describe a scene and press **Enter**. Click one or more suggested phrases, then press **Ctrl+Enter** to search Media Explorer or Similarity.
- Open **Requiem → AI → AI sound design...** for layers, alternative sources, Foley and an FX chain. Refine the plan, copy it or click a source phrase to search.
- Generate sound effects and voiceovers from text with **AI sound generation** and **AI voice generation**. Enter one ElevenLabs API key in **AI settings**. Preview versions and insert the chosen audio into REAPER.
- Translate on demand in the main search box or Similarity. Search with the translation alone or append it to the original text.
- Skip silence during preview and drag individual audio segments into the arrange view.
- Adjust the file list row height and the text size of the file list and sidebar.
- Hold a shortcut to solo items, set the default velocity for new MIDI notes or open additional native MIDI editor windows for the same take.

[Feature guide](docs/FEATURES.md) · [Release notes](release-notes.md)

## Installation

1. Download the file for your system and processor from [GitHub Releases](https://github.com/zaibuyidao/reaper-reguiem/releases).
2. In REAPER, choose **Options → Show REAPER resource path in explorer/finder**, then quit REAPER.
3. Copy the file into the resource folder’s `UserPlugins` directory. Keep the built-in Media Explorer installed. Restart REAPER and open Media Explorer.

| System | Processor | File |
| --- | --- | --- |
| Windows | x64 | `reaper_requiem-x64.dll` |
| macOS | Apple Silicon | `reaper_requiem-arm64.dylib` |
| macOS | Intel | `reaper_requiem-x86_64.dylib` |
| Linux | x86_64 | `reaper_requiem-x86_64.so` |
| Linux | ARM64 | `reaper_requiem-aarch64.so` |

macOS builds use ad hoc signing and have no Apple notarization. On Linux, cover art requires the GdkPixbuf runtime. The optional sidebar disk cache uses `libsqlite3.so.0`.

## Build from source

Use CMake 3.20 or later. The native MIDI editor module requires C++20. The other modules use C++17. Use MSVC x64 on Windows, Xcode Command Line Tools on macOS, or GCC or Clang on Linux. The repository includes the required REAPER SDK and SWELL files.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix stage
```

Windows and macOS builds link the [Media Explorer window controls](src/modules/explorer_frame) into the plugin as a static library by default. After configuring, run `cmake --build build --config Release --target requiem_explorer_frame` to build the library alone. Rebuild `requiem` to update the plugin.

Add `-DREQUIEM_ENABLE_EXPLORER_FRAME=OFF` to the first command and rebuild the plugin to keep REAPER's original window behavior. Linux always uses the window manager's controls and skips this module.

Similarity is included by default. To omit the tab, menu and local CLAP worker, add `-DREQUIEM_ENABLE_SIMILARITY=OFF` to the first command.

Build without [AI sound search](src/modules/ai_sound_search/README.md) using `-DREQUIEM_ENABLE_AI_SOUND_SEARCH=OFF` or without [AI sound design](src/modules/ai_sound_design/README.md) using `-DREQUIEM_ENABLE_AI_SOUND_DESIGN=OFF`. Disable either [ElevenLabs module](src/modules/elevenlabs/README.md) with `-DREQUIEM_ENABLE_AI_SOUND_GENERATION=OFF` or `-DREQUIEM_ENABLE_AI_VOICE_GENERATION=OFF`. Setting `-DREQUIEM_ENABLE_SEARCH_TRANSLATION=OFF` removes translation, all AI panels and the [shared client](src/modules/search_translation/README.md).

The extension is written to `stage/UserPlugins`. See the [build workflow](.github/workflows/build.yml) for platform-specific configuration.
