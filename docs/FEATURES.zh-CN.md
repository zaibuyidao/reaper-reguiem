# Requiem 功能介绍

[English](FEATURES.md) · 简体中文 · [返回项目主页](../README.zh-CN.md)

## 打开 Requiem 菜单

在 REAPER 中打开媒体资源管理器（Media Explorer），切换到详情视图。**Requiem** 菜单位于 **Options** 旁边。在 Windows 上也可按 **Alt + R** 打开菜单。

在 macOS 上，先将媒体资源管理器解除停靠并激活窗口，菜单就会出现在屏幕顶部。调整设置后可以重新停靠。停靠时，Requiem 不会在 REAPER 主菜单或路径栏添加入口。

## 侧栏

### PeekTree 和 UCS

侧栏底部的两个分页按钮各占一半宽度。默认打开 **PeekTree**，保留媒体资源管理器原有的快捷方式。切换到 **UCS** 可浏览通用分类系统，并在当前数据库中筛选音频。

1. 选择 **Requiem → UCS → Download latest Universal Category List...**。Requiem 通过系统的 `curl` 在后台下载[官方多语言工作簿](https://www.dropbox.com/scl/fo/lw1i20cgsm4edsvj3awn1/AP_ZhzG3LlpfFLbX309FbOU?dl=1&e=1&preview=UCS+v8.2.1+Full+Translations.xlsx&rlkey=wa2onzo0difpew1nze6odztlp)。Linux 用户需确保 `/usr/bin/curl` 可用。
2. 如果分类表已存在，确认覆盖后才会下载。Requiem 将工作簿转为 UTF-8 CSV，校验通过后替换分类表，并清理临时下载文件。取消或更新失败会保留原表。
3. 打开 **UCS**。侧栏只读取 REAPER 资源目录下的 `Requiem/Data/_categorylist.csv`，可离线使用。分类树默认折叠，展开 **Category**（主分类）可查看其下的 **SubCategory**（子分类）。

主分类和子分类的文字左边缘对齐。折叠时箭头向右，展开时箭头向下。两个分页共用 **Row height and text size → Tree arrow size** 设置。Windows 下的 UCS 分类树也沿用系统虚线。

在 **Requiem → UCS → Language** 中可选择 21 种语言，默认为英文。**UCS** 菜单中的两种显示模式始终只勾选一项。

- **Show English and translations side by side** 在左侧保留英文，右侧显示所选语言的译名。选择英文时，名称只显示一次。
- **Show CatID on the right** 在左侧按所选语言显示名称，右侧显示子分类的 CatID。主分类没有独立的 CatID，右侧留空。

Requiem 分别记忆语言和显示模式，默认在右侧显示 CatID。切换任一设置都会保留当前数据库的筛选条件。

在 UCS 搜索框中输入英文或所选语言的名称可同时筛选两级分类。匹配主分类时显示其全部子分类，匹配子分类时保留对应的主分类。**Clear** 清空搜索并恢复完整列表，**Fold** 折叠所有主分类并保留搜索内容。

### UCS 元数据与数据库筛选

1. 选择 **Requiem → UCS → Check UCS metadata columns...**。Requiem 会检查自定义列的键名 `IXML:USER:CATEGORY`、`IXML:USER:SUBCATEGORY` 和 `IXML:USER:CATID`。菜单项前的勾号表示三列均已配置。确认后仅补齐缺失的列，已有列的名称和位置不变。
2. 在数据库中选中需要筛选的音频文件，执行 **Re-read metadata from media**。该操作会将文件中已有的标签重新读入数据库。添加列不会给音频写入标签。
3. 保持 **Enable search tags and lock** 和 REAPER 的用户自定义元数据列搜索选项开启。点击子分类名称，按对应的 CatID 筛选。点击主分类名称，筛选该分类下的全部子分类，包括在 UCS 搜索框中过滤掉的子分类。点击箭头只展开或折叠分类。

标签栏显示一个 **CatID** 或 **Category** 标签，选择其他分类会替换当前标签。主搜索框仍可输入关键词。点击标签上的 **×** 可移除 UCS 条件，保留路径和关键词。**Clear** 和 **Fold** 只影响侧栏。

### My Computer（Windows）

**Requiem → Show drives under My Computer**（在 My Computer 下显示驱动器）默认勾选。点击 **My Computer** 即可展开驱动器列表，右侧仍显示当前目录。每个驱动器显示盘符和卷标，例如 `E:\ [SFX]`。没有卷标或无法读取卷标时只显示盘符，例如 `E:\`。

点击箭头可展开或收起分支，点击驱动器或文件夹名称可在右侧打开对应目录。取消勾选即可恢复 REAPER 原有的 My Computer 快捷方式。重启后会保留设置。

## 文件列表

### 搜索标签

**Requiem → Enable search tags and lock**（启用搜索标签和搜索锁）统一控制标签栏、路径过滤和搜索锁。该选项默认勾选，重启后保留设置。取消勾选会恢复原生布局，清除路径和锁定的搜索条件。未锁定时，普通关键词会保留。

搜索框下方用一行显示当前生效的筛选条件。刷新按钮右侧的锁默认打开，新搜索会替换原有的 **Search**（关键词）标签。如果设置了按回车键才搜索，按回车键后标签才会更新。

点击锁按钮启用 **Search within current results**（在当前结果中继续搜索）。搜索一个关键词后，选中搜索框内的全部内容，输入下一个关键词。每次搜索都会新增一个标签。例如先搜索 `magic`，再搜索 `attack`，会显示匹配任意一个词的文件（`magic OR attack`）。解锁会清空所有筛选条件，包括路径。

**Pathname**（路径）标签将所有关键词的搜索范围限制在指定目录及其子目录内。通过试听路径链接或数据库文件夹菜单选择目录时，路径只显示在标签中，搜索框只显示关键词。更换关键词时路径仍然生效。将鼠标悬停在标签上，点击 **×** 即可单独移除该条件。标签过多时，可在标签栏上滚动鼠标滚轮查看。

### 按数据库文件夹筛选

勾选 **Enable search tags and lock** 后，浏览包含已索引文件路径的数据库时，锁右侧会显示文件夹按钮。按钮隐藏时仍保留原位。

点击 **Filter by database folder**（按数据库文件夹筛选），将鼠标悬停在文件夹上即可展开下一级。点击任意文件夹（包括父目录），即可查看该目录及其子目录中已收录的文件。所选目录会替换 **Pathname** 路径标签，已有关键词继续生效。点击标签上的 **×** 可移除该条件。离开当前数据库时，通过此菜单选择的文件夹筛选会自动清除。

### 网格线

勾选 **Requiem → Show grid lines in file list**（显示文件列表网格线），即可在详情视图中显示横线和竖线。Requiem 保留原生分隔线，按当前列表的网格线颜色补齐缺失的线条。取消勾选后恢复 REAPER 原有显示。此选项默认关闭，重启后保留设置。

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

整条路径默认同色，不显示下划线。鼠标悬停时，仅当前文件夹名称变色。可以反复点击路径中的各级文件夹，播放不中断，暂停时进度不变。直到试听其他文件，波形和路径都保留当前音频的内容。

- 勾选 **Enable search tags and lock** 后，如果数据库已收录该文件，点击文件夹会将 **Pathname** 标签设为该目录，搜索范围包含其子目录，原有关键词继续生效。多个数据库收录同一文件时，优先使用开始试听时所在的数据库。
- 如果没有数据库收录该文件，或已关闭 **Enable search tags and lock**，媒体资源管理器会直接打开对应文件夹。

如果原先未勾选 **Leading path**（前导路径），Requiem 会在路径筛选期间临时启用该选项，移除 **Pathname** 标签后恢复原设置。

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
