# Requiem

Requiem 是 REAPER 的原生扩展。当前模块增强 Media Explorer 的文件列表和底部试听区域。

## 安装

打开 REAPER 的 **Options → Show REAPER resource path in explorer/finder**，退出 REAPER，将对应平台的单个扩展放入资源目录下的 `UserPlugins`，再启动 REAPER。保留宿主自带的 Media Explorer。扩展描述为 `REAPER enhancements`。

| 系统 | CPU | 文件 |
|---|---|---|
| Windows | x64 | `reaper_requiem-x64.dll` |
| macOS | Apple Silicon | `reaper_requiem-arm64.dylib` |
| macOS | Intel | `reaper_requiem-x86_64.dylib` |
| Linux | x86_64 | `reaper_requiem-x86_64.so` |
| Linux | ARM64 | `reaper_requiem-aarch64.so` |

macOS 构建采用本地临时签名，未经过 Apple 公证。

## 使用

打开媒体资源管理器并切换到详情视图。**Requiem** 位于 **Options** 之后。macOS 解除停靠并激活媒体资源管理器后，菜单出现在屏幕顶部。停靠时不会向 REAPER 主菜单或路径栏添加入口。可在浮动状态下更改选项，再切回停靠。Windows 菜单栏支持 **Alt + R**。

| 菜单项 | 初始状态 | 用途 |
|---|---|---|
| Show Waveform Column | 开启 | 在文件列表显示整条音频波形。点击试听遵循媒体资源管理器的自动播放设置。 |
| Skip Silence During Preview | 开启 | 跳过开头和中间达到阈值的静音。隐藏列表波形后仍可使用。 |
| Minimum Silence to Skip | Any Detected Silence | 设定要跳过的最短静音。默认处理所有检出的静音。 |
| Drag Audio Segments | 关闭 | 在底部预览区标出独立区块。拖动区块可将该段作为原生选区放入编排视图。 |
| Skip Segments Shorter Than | 1 s | 过滤较短的区块，等于阈值时保留。 |
| Play from Segment Start on Click | 开启 | 单击区块从段首试听。关闭后使用原生点击位置。 |
| Row height and text size... | 跟随 REAPER | 打开原生设置窗口，分别调整文件列表行高、文件列表文字大小和左侧栏文字大小。 |

在 **Row height and text size...** 中，用 **−**、**+** 或直接输入整数预览效果。**File list row height**（文件列表行高）范围为 16–64，**File list text size**（文件列表文字大小）和 **Sidebar text size**（左侧栏文字大小）范围为 10–24。行高会自动为文字留出足够空间。每一项的 **Use Default** 都可单独恢复 REAPER 默认值。**OK** 保存设置，**Cancel** 放弃本次更改。隐藏 Waveform 列后这些设置仍然有效。

两组时长互相独立，可选 100、200、300、400、500 ms 及 1 至 5 s。关闭主选项后，从属选项会置灰并保留设置。静音检测按所有声道逐帧检查，连续至少 5 ms 且幅度不超过 −90 dBFS 时才会形成静音区间。

## 构建和发布

需要 CMake 3.20 或更高版本和支持 C++17 的工具链。Windows 使用 MSVC x64，macOS 使用 Xcode Command Line Tools，Linux 使用 GCC 或 Clang。源码已包含 REAPER SDK 和 SWELL 所需文件。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix stage
```

安装文件位于 `stage/UserPlugins`。Windows 可在配置命令中添加 `-A x64`，macOS 可添加 `-DCMAKE_OSX_ARCHITECTURES=arm64` 或 `-DCMAKE_OSX_ARCHITECTURES=x86_64` 选择单一架构。

[GitHub Actions](.github/workflows/build.yml) 构建五个目标。默认分支的五项构建全部成功后，工作流读取根目录 CMake 的项目版本，校验五个扩展并将新版本发布到 GitHub Releases。已有版本保留原资产。
