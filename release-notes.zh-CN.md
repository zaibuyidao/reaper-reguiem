# Requiem 更新日志

## 0.0.2

- 修复了打开数据库副本时 **Waveform** 列可能为空的问题。即使副本没有快捷方式，Requiem 也能根据媒体资源管理器中的显示名，在 `MediaDB` 中找到对应的 `.ReaperFileList` 文件，无需重建数据库。
