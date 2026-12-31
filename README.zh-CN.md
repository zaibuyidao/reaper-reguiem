# Requiem

[English](README.md) · 简体中文

Requiem 是一款 REAPER 原生扩展，可直接在媒体资源管理器（Media Explorer）中浏览和试听音频，并将所需片段拖入编排视图。

## 核心功能

- 在文件列表和预览区查看波形和内嵌封面。
- 用本地 CLAP 模型根据参考音频或英文描述检索媒体资源管理器数据库。
- 用快捷键翻译主搜索框或 Similarity 中的文字，选择用译文搜索或把译文追加到原文后搜索。
- 在 **Requiem → AI → AI sound search...** 中描述场景，按 **Enter** 分析。单击选中一个或多个词条，再按 **Ctrl+Enter** 在主搜索框或 Similarity 中搜索。
- 在 **Requiem → AI → AI sound design...** 中生成分层、创意素材、拟音和 FX 建议。可继续追问、复制整份方案或单击素材词搜索。
- 通过 **AI sound generation** 和 **AI voice generation** 分别生成音效和配音。在 **AI settings** 填写一个共用的 ElevenLabs API Key，即可试听不同版本并将音频插入工程。
- 试听时跳过静音，将独立音频片段拖入编排视图。
- 调整文件列表行高，以及文件列表和侧栏的文字大小。
- 在编排视图按住快捷键临时独奏，设置新 MIDI 音符的默认力度，或为同一 Take 打开多个原生 MIDI 编辑器窗口。

[功能介绍](docs/FEATURES.zh-CN.md) · [更新日志](release-notes.zh-CN.md)

## 安装

1. 从 [GitHub Releases](https://github.com/zaibuyidao/reaper-reguiem/releases) 下载与系统和处理器匹配的文件。
2. 在 REAPER 中选择 **Options → Show REAPER resource path in explorer/finder** 打开资源目录，然后退出 REAPER。
3. 将下载的文件复制到资源目录下的 `UserPlugins` 文件夹，保留 REAPER 自带的媒体资源管理器。重新启动 REAPER 并打开媒体资源管理器。

| 系统 | 处理器 | 文件 |
| --- | --- | --- |
| Windows | x64 | `reaper_requiem-x64.dll` |
| macOS | Apple Silicon | `reaper_requiem-arm64.dylib` |
| macOS | Intel | `reaper_requiem-x86_64.dylib` |
| Linux | x86_64 | `reaper_requiem-x86_64.so` |
| Linux | ARM64 | `reaper_requiem-aarch64.so` |

macOS 版本采用临时签名，未经 Apple 公证。Linux 版本需要 GdkPixbuf 运行库才能显示封面。可选的侧栏磁盘缓存使用 `libsqlite3.so.0`。

## 从源码构建

需要 CMake 3.20 或更高版本。原生 MIDI 多窗口模块使用 C++20，其余模块使用 C++17。Windows 使用 MSVC x64，macOS 使用 Xcode Command Line Tools，Linux 使用 GCC 或 Clang。仓库已包含所需的 REAPER SDK 和 SWELL 文件。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix stage
```

Windows 和 macOS 默认将[媒体资源管理器窗口控制模块](src/modules/explorer_frame)静态链接到插件。配置后可用 `cmake --build build --config Release --target requiem_explorer_frame` 单独编译该模块。更新插件时还需重新构建 `requiem`。

在第一条命令中添加 `-DREQUIEM_ENABLE_EXPLORER_FRAME=OFF` 并重新构建插件，即可恢复 REAPER 原有的窗口行为。Linux 始终使用窗口管理器提供的按钮，无需编译此模块。

默认构建包含 Similarity。如需排除相似度页签、菜单和本地 CLAP 工作进程，请在第一条命令中添加 `-DREQUIEM_ENABLE_SIMILARITY=OFF`。

构建时可用 `-DREQUIEM_ENABLE_AI_SOUND_SEARCH=OFF` 移除[智能音效搜索](src/modules/ai_sound_search/README.md)，用 `-DREQUIEM_ENABLE_AI_SOUND_DESIGN=OFF` 移除[音效设计助手](src/modules/ai_sound_design/README.md)。[ElevenLabs 两个模块](src/modules/elevenlabs/README.md) 可分别用 `-DREQUIEM_ENABLE_AI_SOUND_GENERATION=OFF` 和 `-DREQUIEM_ENABLE_AI_VOICE_GENERATION=OFF` 移除。`-DREQUIEM_ENABLE_SEARCH_TRANSLATION=OFF` 会移除搜索翻译、所有 AI 窗口和[共用的模型客户端](src/modules/search_translation/README.md)。

构建产物位于 `stage/UserPlugins`。各平台的配置选项请参阅[构建工作流](.github/workflows/build.yml)。
