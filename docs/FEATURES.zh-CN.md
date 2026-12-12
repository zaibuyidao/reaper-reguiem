# Requiem 功能介绍

[English](FEATURES.md) · 简体中文 · [返回项目主页](../README.zh-CN.md)

## 打开 Requiem 菜单

在 REAPER 中打开媒体资源管理器（Media Explorer），切换到详情视图。**Requiem** 菜单位于 **Options** 旁边。在 Windows 上也可按 **Alt + R** 打开菜单。

在 macOS 上，先将媒体资源管理器解除停靠并激活窗口，菜单就会出现在屏幕顶部。调整设置后可以重新停靠。停靠时，Requiem 不会在 REAPER 主菜单或路径栏添加入口。

## 侧栏

### My Computer（Windows）

**Requiem → Show drives under My Computer**（在 My Computer 下显示驱动器）默认勾选。点击 **My Computer** 即可展开驱动器列表，右侧仍显示当前目录。每个驱动器显示盘符和卷标，例如 `E:\ [SFX]`。没有卷标或无法读取卷标时只显示盘符，例如 `E:\`。

点击箭头可展开或收起分支，点击驱动器或文件夹名称可在右侧打开对应目录。取消勾选即可恢复 REAPER 原有的 My Computer 快捷方式。重启后会保留设置。

## 文件列表

### 列布局

右键点击表头，打开 **Show/hide column**，即可分别显示或隐藏两个扩展列。也可以通过 **Requiem** 菜单切换。

| 列名 | Requiem 菜单项 | 默认显示 | 默认位置 | 默认宽度 |
| --- | --- | --- | --- | --- |
| Waveform | Show waveform column | 是 | 第一列 | 144 px |
| Artwork | Show artwork column | 否 | 第二列 | 48 px |

在默认布局中，同时显示这两列时，REAPER 的原生列排在它们之后。拖动表头可调整列的位置，拖动表头边界可调整列宽。Requiem 会分别记住两个扩展列的显示状态、位置和宽度，重启后仍然生效。

### Waveform 波形

**Waveform** 显示整个音频文件的波形。点击波形上的某一点，可以从该位置开始试听。单击和双击行为遵循媒体资源管理器的播放设置。

### Artwork 封面

**Artwork** 显示音频文件内嵌的封面，无图时单元格留空。图片在行高和列宽范围内等比缩放，相邻行的图片之间至少保留 1 px 间隔。

滚动时，Requiem 按需加载可见行的封面。回滚时会复用最近缓存的缩略图。Linux 需安装 GdkPixbuf 运行库才能解码图片。

点击 **Artwork** 表头或选择 **Sort column → Artwork**，即可按 REAPER 的 **Image** 元数据排序。再次点击表头可反向排序。在文件夹中首次排序时，REAPER 可能需要一些时间补读缺失的元数据。

## 预览区

### 文件路径

**Requiem → Show preview file path**（显示试听文件路径）默认勾选，重启后保留设置。当前试听文件的完整路径显示在 **Channels** 按钮右侧，沿媒体资源管理器的右边缘对齐。

整条路径默认同色，不显示下划线。鼠标悬停时，仅当前文件夹名称变色。点击即可在媒体资源管理器中打开该目录。文件名和分隔符保持原色。

空间不足时，路径从左侧省略，优先保留文件名和最近的几级目录，播放控件的空间不受影响。只显示部分名称的文件夹也可以点击，跳转目标仍为完整目录。

### Artwork 封面

勾选 **Requiem → Show artwork in preview**（在预览区显示封面），即可在底部试听波形左侧查看当前文件的内嵌封面。此选项默认关闭，独立于文件列表的 Artwork 列，重启后仍会保留设置。

封面区域固定宽度为 130 px。图片在该宽度和预览区高度内等比缩放。当前文件没有封面或关闭此选项时，波形使用全部可用宽度。

### 跳过静音

**Skip silence during preview** 默认开启。试听时会跳过文件开头和声音之间的静音，即使隐藏 Waveform 列也能使用。

**Minimum silence to skip** 默认为 **Any detected silence**，即跳过所有检测到的静音。调高最短时长可保留短暂停顿。当所有声道的幅度均不超过 −90 dBFS，且持续至少 5 ms 时，Requiem 会将这段音频识别为静音。

## 音频片段

开启 **Drag audio segments** 后，媒体资源管理器底部的预览区会高亮显示独立的声音片段。将高亮片段拖入编排视图，即可只插入该段音频。此功能默认关闭。

- **Skip segments shorter than** 默认为 **1 s**。短于设定时长的片段会被过滤，等于设定时长的片段仍会保留。
- **Play from segment start on click** 默认开启。点击片段会从段首试听，关闭后则从点击位置开始试听。

静音和音频片段的时长设置互相独立。两者均可选择 100、200、300、400、500 ms，以及 1、2、3、4、5 s。关闭任一功能后，其相关选项会置灰并保留原设置。

## 行高与文字大小

打开 **Requiem → Row height and text size...**，即可分别调整以下四项设置。初始值均采用 REAPER 默认值，隐藏 Waveform 列后仍然生效。

| 设置 | 范围 |
| --- | --- |
| File list row height（文件列表行高） | 16–64 px |
| File list text size（文件列表文字大小） | 10–24 px |
| Sidebar text size（侧栏文字大小） | 10–24 px |
| Tree arrow size（树形箭头大小） | Windows 和 Linux 为 10–24 px，macOS 为 12–24 px |

展开和折叠箭头的大小可独立于侧栏字号调整。在 Windows 上，放大箭头时，箭头右侧与文件夹名称之间、系统虚线的两端都会相应留出空白。点击 **Use Default** 可恢复 REAPER 原有的箭头和间距。

点击 **−**、**+** 或直接输入整数即可预览效果。行高会自动为文字留出足够空间。**Use Default** 仅恢复该项的 REAPER 默认值。点击 **OK** 保存更改，重启后仍然生效。点击 **Cancel** 放弃本次更改。
