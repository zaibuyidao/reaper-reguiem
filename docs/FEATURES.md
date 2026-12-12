# Requiem feature guide

English · [简体中文](FEATURES.zh-CN.md) · [Back to README](../README.md)

## Finding the Requiem menu

Open Media Explorer in REAPER and switch to the details view. Look for **Requiem** next to **Options**. On Windows, press **Alt + R** to open the menu.

On macOS, undock Media Explorer and give it focus to see the menu at the top of the screen. You can dock it again after changing settings. Requiem leaves REAPER’s main menu and the path bar unchanged when docked.

## File list

### Column layout

Right-click a column header and open **Show/hide column** to toggle each extension column independently. The **Requiem** menu offers the same controls.

| Column | Requiem menu item | Initially visible | Default position | Default width |
| --- | --- | --- | --- | --- |
| Waveform | Show Waveform Column | Yes | First | 144 px |
| Artwork | Show Artwork Column | No | Second | 48 px |

With both columns visible in the default layout, REAPER’s built-in columns follow them. Drag a header to move a column or drag its edge to resize it. Requiem remembers each extension column’s visibility, position, and width across sessions.

### Waveform

**Waveform** shows the entire audio file. Click a point on the waveform to preview from that position. Click and double-click behavior follows Media Explorer’s playback settings.

### Artwork

**Artwork** shows the cover embedded in the audio file. Files without a cover have an empty cell. Images fit within the row height and column width, preserve their aspect ratio, and leave at least 1 px between adjacent covers.

Requiem loads covers for visible rows as you scroll and reuses recently cached thumbnails when you scroll back. On Linux, image decoding requires the GdkPixbuf runtime.

Click the **Artwork** header or choose **Sort column → Artwork** to sort using REAPER’s **Image** metadata. Click the header again to reverse the order. The first sort in a folder may take longer while REAPER reads missing metadata.

## Preview pane

### Artwork

Enable **Requiem → Show Artwork in Preview** to show the current file’s embedded cover to the left of the preview waveform. This setting is off by default, works independently of the Artwork column, and persists across sessions.

The cover fits within a 130 px wide area and the height of the preview pane, preserving its aspect ratio. If the file has no cover or you turn this option off, the waveform uses the full width.

### Silence skipping

**Skip Silence During Preview** is on by default. It skips silence at the beginning of a file and between sounds, even when the Waveform column is hidden.

**Minimum Silence to Skip** defaults to **Any Detected Silence**. Choose a longer minimum to keep short pauses. Requiem detects silence when all channels stay at or below −90 dBFS for at least 5 ms.

## Audio segments

Turn on **Drag Audio Segments** to highlight individual sounds in the preview pane at the bottom of Media Explorer. Drag a highlighted segment into the arrange view to insert just that part of the file. This feature is off by default.

- **Skip Segments Shorter Than** defaults to **1 s**. Segments exactly as long as the minimum remain available.
- **Play from Segment Start on Click** is on by default. Click a segment to preview from its start. Turn this off to preview from the position you click.

The silence and segment duration settings are independent. Both offer 100, 200, 300, 400, and 500 ms, plus 1, 2, 3, 4, and 5 s. Turning either feature off disables its related controls and preserves their values.

## Row height and text size

Open **Requiem → Row height and text size...** to adjust each setting independently. All three start with REAPER’s defaults and remain active when the Waveform column is hidden.

| Setting | Range |
| --- | --- |
| File list row height | 16–64 px |
| File list text size | 10–24 px |
| Sidebar text size | 10–24 px |

Use **−** and **+** or type a whole number to preview the change. Rows expand as needed to fit the text. **Use Default** restores REAPER’s default for that setting only. **OK** saves your changes across sessions. **Cancel** discards them.
