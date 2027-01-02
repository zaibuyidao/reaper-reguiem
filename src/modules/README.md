# 接入独立模块

新增功能放在 `src/modules/<模块名>/`，与 `media_explorer/` 同级。模块负责自己的动作、窗口、设置和后台任务。核心入口只处理 REAPER 宿主和通用生命周期。

以下模块默认启用，可分别用 CMake 的 `-D选项名=OFF` 排除。它们与搜索翻译、AI 和相似度的构建开关相互独立。

| 模块 | CMake 选项 | 动作分区 |
| --- | --- | --- |
| [高级独奏](advanced_solo/advanced_solo.cpp) | `REQUIEM_ENABLE_ADVANCED_SOLO` | Main |
| [默认 MIDI 力度](midi_velocity/midi_velocity.cpp) | `REQUIEM_ENABLE_MIDI_VELOCITY` | MIDI Editor |
| [原生 MIDI 多窗口](midi_editors/README.md) | `REQUIEM_ENABLE_MIDI_EDITORS` | Main，全局快捷键 |
| [媒体资源管理器首次布局](explorer_startup/explorer_startup.cpp) | `REQUIEM_ENABLE_EXPLORER_STARTUP` | 无新增动作 |

首次布局模块在窗口打开时调用媒体资源管理器现有的更新流程。Windows 只监听 REAPER 主线程中媒体资源管理器窗口的创建和显示，macOS 和 Linux 使用主分区动作 50124 的执行后回调。禁用该模块或注册失败时，原来的定时扫描仍然生效。窗口按钮模块 `REQUIEM_ENABLE_EXPLORER_FRAME` 可独立开关。

默认力度只读写 REAPER 资源目录下 `Requiem/requiem.ini` 的 `[MIDIEditor]` 节和 `DefaultMidiNoteVelocity` 键。第一次保存时创建目录，写入时保留其他设置。

## 接入步骤

1. 在新目录中声明和实现启动与清理函数。启动函数接收 `reaper_plugin_info_t*` 并返回 `bool`，清理函数无参数。需要定时处理时再提供 `void service()`。
2. 在模块的 `CMakeLists.txt` 中用 `target_sources(requiem PRIVATE ...)` 加入源码，在根构建文件中调用 `add_subdirectory(src/modules/<模块名>)`。独立模块的构建开关放在翻译和 AI 的条件块外。
3. 在 [registry.cpp](registry.cpp) 中包含模块头文件，按启动顺序添加一项。依赖的模块排在前面。编译可选模块时，让头文件和注册项使用相同的编译条件。

例如，一个只注册动作的可选模块可以这样加入 `modules[]`。

```cpp
{example::initialize, example::shutdown, nullptr, Requirement::optional},
```

## 生命周期约定

- [Module](../core/module_registry.hpp) 默认是必需模块。启动返回 `false` 或抛出异常时，当前模块也会收到一次 `shutdown()`。清理函数应能处理只完成部分注册的情况，只撤销自己成功注册的资源。
- 可选模块失败时立即清理该模块并继续启动。必需模块失败或扩展卸载时，先注销公共定时器，再按注册表逆序清理。清理时应停止后台任务并等待退出。
- 第一个需要定时回调的模块启动后，核心注册一个 REAPER 定时器。全部启动完成后才依次调用各模块的 `service()`。回调抛出异常时，本次加载期间停用该回调，卸载时仍会清理该模块。
- 媒体资源管理器的波形和静音分析由 [lifecycle.cpp](media_explorer/lifecycle.cpp) 管理。与其窗口绑定的子功能继续跟随窗口的连接和断开，不重复注册。

配置时开启 `-DREQUIEM_TEST_CORE=ON`，构建后运行 `ctest --test-dir <构建目录> -C Release --output-on-failure`。模拟宿主会验证模块生命周期。启用高级独奏时，还会验证鼠标目标、选择优先级、松键恢复和按住期间卸载。
