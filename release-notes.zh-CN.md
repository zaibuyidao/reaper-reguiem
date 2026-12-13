# Requiem 更新日志

## 0.0.17

- 勾选 **Show preview file path** 时隐藏波形下方重复的文件名，取消勾选即可恢复。
- 文件夹按钮固定在搜索锁右侧。普通浏览时显示闭合的文件夹，浏览数据库时显示打开的文件夹。

## 0.0.16

- 右侧栏新增 **Metadata** 和 **Artwork** 分页。首次打开时显示 Metadata，之后记住上次选择的分页。
- **Metadata** 显示选中文件的封面和当前可见列中的非空值，包括 UCS 字段。点击字段值即可筛选列表。
- 点击 **Pathname** 可按文件所在目录筛选。新路径会替换旧标签。仅标签宽度限制为 300 px，优先显示路径末尾，Metadata 中分开显示完整的文件夹路径和文件名。
- 修复 Windows 下重新打开媒体资源管理器或切换数据库时表格线加粗的问题，并恢复 UCS 搜索框的原生焦点高亮。
- Windows 下点击 **My Computer** 名称恢复原生行为，在右侧列出驱动器。点击左侧箭头可展开或收起驱动器树。

## 0.0.15

- 新增 **Requiem → Show right sidebar**。拖动分隔条可调整封面栏宽度，封面自动排列，重复封面只在首次出现时显示。
- 点击封面可按所在文件夹筛选当前数据库，或在浏览普通目录时直接进入该文件夹。当前试听音频会保留。
- 右侧栏使用 SQLite 保存缩略图和文件指纹，再次打开数据库时复用已有结果，增量处理新增、修改和删除的音频。
- 移除数据库后保留索引 7 天，后台分批清理时保留其他数据库和文件夹仍在使用的封面。
- 修复 REAPER 返回相对于图片块的偏移量时，部分 FLAC 文件封面无法显示的问题。

## 0.0.14

- 修复数据库中不同文件夹的同名音频在隐藏路径时 **Waveform** 和 **Artwork** 两列留空的问题。Requiem 会结合时长和专辑信息区分同名文件。
- 侧栏底部新增 **PeekTree** 和 **UCS** 两个分页，PeekTree 保留原有快捷方式。
- 选择 **Requiem → UCS → Download latest Universal Category List...** 即可下载多语言分类表，保存为 `Requiem/Data/_categorylist.csv` 供离线使用。更新前会询问是否覆盖已有文件。**Clear** 清空搜索，**Fold** 折叠所有分类。
- 两个分页共用 **Tree arrow size**（树形箭头大小）设置。
- 点击 UCS 子分类或主分类可筛选当前数据库。CatID 或分类名称显示在标签栏中，搜索框仍可输入关键词。
- **Requiem → UCS → Language** 提供 21 种语言，默认为英文。**Show English and translations side by side** 与 **Show CatID on the right** 二选一。选择后者时，左侧按所选语言显示名称，右侧显示子分类的 CatID。
- **Requiem → UCS → Check UCS metadata columns...** 检查并询问是否补齐缺失的列。选中目标音频，执行 **Re-read metadata from media** 更新数据库。
- 修复 UCS 搜索框退格键失效的问题，为分页按钮上下留白，并给 UCS 内容区域添加外框。

## 0.0.13

- 搜索锁右侧新增 **Filter by database folder**（按数据库文件夹筛选）。悬停可展开子目录，点击任意文件夹（包括父目录）即可筛选数据库。**Pathname** 路径标签可与已有关键词同时生效。
- 通过试听路径链接或数据库文件夹菜单选择目录时，路径只显示在 **Pathname** 标签中，搜索框只显示关键词。
- 修复 Windows 下日文数据库名称和文件夹路径中的字符被错误转换，导致 **Artwork** 和 **Waveform** 两列空白或文件夹筛选无结果的问题。
- 修复 Windows 下横向滚动文件列表时出现的竖向网格线残影。

## 0.0.12

- 新增 **Requiem → Enable search tags and lock**（启用搜索标签和搜索锁），统一控制标签栏、路径过滤和搜索锁，默认勾选。
- 搜索框下方新增单行标签栏，显示 **Search**（关键词）和 **Pathname**（路径）。悬停后点击 **×** 即可单独移除标签。
- 刷新按钮右侧新增 **Search within current results**（在当前结果中继续搜索）。锁定后，多次搜索按 `OR` 合并，均受当前路径限制。解锁会清空所有筛选条件。

## 0.0.11

- 新增 **Show grid lines in file list**（显示文件列表网格线），按列表网格线颜色补齐缺失的横线和竖线，默认关闭。
- 点击试听路径中的文件夹时，保留波形、播放进度和播放或暂停状态。已收录的文件会在数据库中搜索所选文件夹及其子目录，未收录的文件则直接打开对应文件夹。

## 0.0.10

- 修复了 Windows 上媒体资源管理器右键菜单中 **Requiem** 重复显示的问题。

## 0.0.9

- 新增 **Row height and text size... → Tree arrow size**（树形箭头大小），可独立调整侧栏箭头大小，不影响文字大小。在 Windows 上，间距随箭头放大而调整，让箭头与文件夹名称、系统绘制的连接虚线之间保持空隙。

## 0.0.8

- 在 Windows 上，可展开侧栏的 **My Computer**，按层级浏览驱动器和文件夹。驱动器显示盘符和卷标。**Requiem → Show drives under My Computer**（在 My Computer 下显示驱动器）默认勾选。

## 0.0.7

- 修复预览区透明封面下残留波形或上一张封面的问题。切换文件或开启 **Show artwork in preview** 后，透明区域会显示当前主题的背景色。

## 0.0.6

- 新增 **Requiem → Show preview file path**（显示试听文件路径），默认勾选。路径显示在播放栏的 **Channels** 按钮右侧。点击文件夹名称即可在媒体资源管理器中打开对应目录。路径保持右对齐，空间不足时从左侧省略。
- Requiem 菜单和子菜单的英文选项统一采用句首大写，与 REAPER 菜单风格一致。

## 0.0.5

- 新增 **Requiem → Show Artwork in Preview**（在预览区显示封面），默认关闭，独立于文件列表的 Artwork 列。开启后，内嵌封面在底部试听波形左侧的 130 px 宽区域内等比缩放。无封面时，波形仍占满可用宽度。

## 0.0.4

- 新增 **Artwork** 封面列，默认隐藏，初始宽度为 48 px。可在表头右键菜单 **Show/hide column** 中勾选，或选择 **Requiem → Show Artwork Column**。内嵌封面等比缩放，相邻行的图片至少间隔 1 px，无图时留空。
- 滚动时按需加载封面，回滚时复用最近的缩略图。点击 **Artwork** 表头或选择 **Sort column → Artwork**，即可按 REAPER 的 **Image** 元数据排序。
- **Waveform** 默认排在第一列，**Artwork** 启用后默认排在第二列。两列均可独立调整位置和宽度，Requiem 会记住设置。

## 0.0.3

- 在媒体资源管理器中打开 **Requiem → Row height and text size...**（行高与文字大小），可分别设置文件列表行高、文件列表文字大小和左侧栏文字大小。
- 点击 **−**、**+** 或直接输入数值即可预览。点击 **Use Default** 可单独恢复该项的 REAPER 默认值。点击 **OK** 保存设置，重启后仍然生效。点击 **Cancel** 放弃本次更改。

## 0.0.2

- 修复了打开数据库副本时 **Waveform** 列可能为空的问题。即使副本没有快捷方式，Requiem 也能根据媒体资源管理器中的显示名，在 `MediaDB` 中找到对应的 `.ReaperFileList` 文件，无需重建数据库。
