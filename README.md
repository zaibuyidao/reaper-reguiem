# Requiem

English · [简体中文](README.zh-CN.md)

Requiem is a native REAPER extension for browsing, previewing, and arranging audio directly from Media Explorer.

## Core features

- View waveforms and embedded cover art in the file list and preview pane.
- Search Media Explorer databases locally with CLAP using reference audio or English descriptions.
- Translate on demand in the main search box or Similarity. Search with the translation alone or append it to the original text.
- Skip silence during preview and drag individual audio segments into the arrange view.
- Adjust the file list row height and the text size of the file list and sidebar.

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

Use CMake 3.20 or later and a C++17 toolchain. Use MSVC x64 on Windows, Xcode Command Line Tools on macOS, or GCC or Clang on Linux. The repository includes the required REAPER SDK and SWELL files.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix stage
```

Similarity is included by default. To omit the tab, menu and local CLAP worker, add `-DREQUIEM_ENABLE_SIMILARITY=OFF` to the first command.

Add `-DREQUIEM_ENABLE_SEARCH_TRANSLATION=OFF` independently to omit the translation client, settings and shortcuts. See the [standalone module and offline tests](src/modules/search_translation/README.md).

The extension is written to `stage/UserPlugins`. See the [build workflow](.github/workflows/build.yml) for platform-specific configuration.
