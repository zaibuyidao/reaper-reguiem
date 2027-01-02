# Requiem release notes

## 0.0.43

- Removed the standalone Media Explorer startup test script from the source tree. The plugin's startup behavior is unchanged.

## 0.0.42

- Media Explorer now applies your text sizes, row height, sidebars and enabled tabs as it opens, so the default layout no longer flashes into view first.
- On macOS, opening an audio file directly now shows the available folder name on the first tab without briefly displaying `PeekTree`.

## 0.0.41

- The floating Media Explorer on Windows now has native minimize, maximize/restore and close buttons. Docked windows keep REAPER's controls. macOS and Linux continue to use their existing window controls.
- Windows restores the previous window size and position after docking, closing or quitting REAPER while minimized or maximized. On macOS, minimizing Media Explorer keeps the current sidebar page open, even with tabs off.

## 0.0.40

- Added **Save Searches** to the left sidebar. Click **+ SAVE CURRENT SEARCH** to save a database or folder with its search terms and filters. Click an entry to recall it, rename it from the context menu or drag to reorder.
- **Requiem → Save Searches** is on by default and works independently of **Enable Tabs**. Turning it off keeps your saved searches.

## 0.0.39

- Fixed unwanted playback and waveform changes when enabling, restoring or switching tabs. Playing audio continues and paused or stopped previews stay in place. Clicking a file still follows your Media Explorer preview settings.
- Similarity reference audio keeps playing or stays paused across tab switches. Return to the original tab to control the same clip.

## 0.0.38

- Turn on **Requiem → Enable Tabs** to show tabs above the Media Explorer file list. Tabs are off by default. Turning them off saves the session and keeps the current view open.
- Use the arrows to switch tabs, **+** to add one and drag to reorder. Hover over a shortened title to see its full text. The context menu can duplicate, rename or close tabs in groups.
- Each tab remembers its database or folder, filters, list position and sidebar view. Reopening Media Explorer restores the session, including UCS categories and completed Similarity results.
- Double-click the right sidebar divider to collapse the sidebar. Double-click it again to restore the previous width.

## 0.0.37

- Added two hold-to-solo actions for auditioning from the pointer or the earliest selected item.
- Added actions to set the default MIDI note velocity and open additional native MIDI editor windows for a take. Find all four actions by searching for `Requiem:` in the Action List.
- Requiem now manages module startup, timer callbacks and shutdown in one place. Existing Media Explorer features and AI actions keep their settings and command IDs.
- If startup fails, Requiem releases partially initialized resources and shuts down started modules in reverse order. Optional modules can fail without preventing the rest of the extension from loading.

## 0.0.36

- Both ElevenLabs windows now show prompt summaries and support favorites, reversible history removal, automatic preview and parameter reuse. Generate up to five sound candidates at once.
- Compare voice versions within each cue, redo a single line, restore drafts and choices, and insert the selected performances together.
- **AI voice generation** now supports Eleven v3 and v4, manual and AI-assisted audio tags, voice assignments and multi-speaker dialogue. Generate one to five versions of a whole script, each line or each paragraph.
- Import TXT, CSV, SRT or selected REAPER regions. Insert a batch in sequence on the selected track, group versions as takes or place them at subtitle and region start times.

## 0.0.35

- Both ElevenLabs windows now show a scrolling history of local waveforms, newest first. Three rows are visible by default. Resize each window to compare more versions. The window remembers its size.
- Choose a shared save folder in **AI settings** and optionally add it to Media Explorer’s native shortcuts. Sound effects and voiceovers use separate subfolders. Existing files stay in place and remain available in history.

## 0.0.34

- Added independent **AI sound generation** and **AI voice generation** windows under **Requiem → AI** and matching actions in both Main and Media Explorer. Both use the ElevenLabs API key in **AI settings**.
- Generate a sound effect with an optional loop and duration, or choose a voice, model, speed and stability for a script. Press **Ctrl+Enter** to generate. ElevenLabs may charge for requests.
- Preview the waveform, compare recent versions, save a copy or drag audio into the arrangement. The insert menu supports the current track, a new track and new takes on selected items.

## 0.0.33

- **AI settings** now offers optional auto-polishing for AI sound search, AI sound design and manual Similarity text searches. It displays the revised description in the original language and leaves translation shortcuts unchanged.
- In **Requiem → AI → AI sound search...**, describe a scene and press **Enter** to generate grouped suggestions. Click phrases to highlight them, then press **Ctrl+Enter** or click **Search**. The panel stays open while you audition sounds.
- Open **Requiem → AI → AI sound design...** or use the new REAPER action for layers, alternative sources, Foley and FX suggestions. Refine a plan, copy it or click a material to search.
- Use **Ctrl+Alt+Enter** in either search field to generate suggestions from existing text. **Requiem: AI sound search...** is available in both the Main and Media Explorer Actions lists.
- The panel opens at its minimum size and remembers manual adjustments. Drag any edge or corner to resize it. Drag the bottom of the description field to adjust its height, or double-click it to restore the minimum window size.
- Use REAPER’s title bar pin to keep the panel on top while you audition sounds.
- Click the gear to change the number of groups or terms per group. Both default to Auto. A scroll bar appears on the right when the suggestions no longer fit.

## 0.0.32

- Choose OpenAI, Google, DeepSeek or Zhipu in **Requiem → Search translation...**. The target language defaults to English.
- With REAPER’s Enter-only search enabled, press **Ctrl+Enter** to translate and search, or **Ctrl+Shift+Enter** to append the translation and search. Both shortcuts also work in the **Similarity** description field. Plain **Enter** keeps its existing behavior.

## 0.0.31

- Silence blocks now follow preview zoom and scrolling even with the waveform scrollbars hidden. **Minimum silence to skip** defaults to 100 ms. Saved choices are preserved.
- In **Similarity**, select **Combine audio and text** to search with both reference audio and an English description. The balance starts at 70% audio and 30% text. Adjust the slider to update the ranking without rebuilding the index.
- **Similarity** players follow Media Explorer’s volume. Click a waveform to play from that point. A vertical cursor tracks playback. The filename, time and close button have translucent backgrounds. The playback icons adjust their contrast to the waveform.
- The **Text search** field uses the native text cursor and focus styling.

## 0.0.30

- In **Text search**, pressing Space now inserts a space without starting playback. The lower-left button is now **Audio search**.
- Improved the contrast of reference waveforms and labels in **Similarity** on macOS.
- Fixed CLAP setup failures when older versions of pip tried to build a PyTorch dependency from source. If setup failed earlier, run **Setup → Install or repair CLAP...** again.

## 0.0.29

- Added **Text search** to **Similarity**. Describe a sound in English and press Enter or click the button to search without a reference clip.
- Text search reuses existing audio indexes. If CLAP is already installed, follow the first-use prompt to add the text components. Searches run offline.

## 0.0.28

- Drop reference audio onto **Similarity** to find similar sounds in the current database, a specific database, or all indexed databases. Browse and preview ranked matches in the native file list.
- Added guided local CLAP setup, background incremental indexing, and commands to update or rebuild all database indexes.

## 0.0.27

- **Skip silence during preview** shades the pauses it skips. The shading adapts to the waveform background.
- **Drag audio segments** uses those same boundaries. Drag an unshaded segment into the arrange view, including any short pauses within it. This replaces **Skip segments shorter than**.
- The new **Silence threshold** menu offers six levels, with −90 dBFS as the default.
- **Minimum silence to skip** adds 600 ms and removes the 1–5 second options. Saved choices in seconds now use 600 ms.

## 0.0.26

- The Artwork tab asks before indexing a new database. Choose **Build index** to index only that database, or **Later** to defer it for this session.
- Artwork indexing progress appears at the bottom of the tab and disappears when the task finishes.

## 0.0.25

- Fixed artwork index updates and rebuilds failing when Media Explorer shortcuts include empty, missing or stale entries.

## 0.0.24

- The Artwork tab restores the saved cover list when you revisit a database. Changes are processed in the background.
- Use **Requiem → Artwork** to update or rebuild the artwork index for all databases and view progress.
- Fixed dragging the Windows scrollbar on the Metadata and Artwork tabs.

## 0.0.23

- Fixed missing Waveform previews when multiple databases share a name. Switching between copies now uses the selected database.
- The radar now appears as soon as it is enabled, even before playback. The current preview takes priority over background waveform loading.

## 0.0.22

- The Waveform column and radar overview now use REAPER’s native waveform renderer. The file list caches recently viewed waveforms for faster scrolling back through large lists.
- The right sidebar now stops at half the width of Media Explorer, matching the left sidebar. It stops sooner if the file list needs more room.

## 0.0.21

- Smoothed the radar overview’s playback hand to reduce jagged edges and jitter as it rotates around a small, solid dot.
- The radar’s blue-gray baseline now uses the same anti-aliasing as the playback hand. Smoother waveform edges keep brief peaks visible even in a small preview.

## 0.0.20

- Added an optional radar overview beside the preview waveform. Click the ring to seek and see the current time, selection boundaries, and duration above it. Choose either the radar or preview artwork.

## 0.0.19

- Both sidebars now use the native tabs found in REAPER’s Project Settings, with light and dark styling handled by the host.

## 0.0.18

- Drag the right sidebar divider to the right edge to collapse the sidebar. Drag it left to reopen the same tab. Requiem remembers the collapsed state across sessions.

## 0.0.17

- **Show preview file path** now hides the duplicate file name below the waveform. Turn it off to restore the file name.
- The folder button stays beside the search lock. It shows a closed folder during regular browsing and an open folder in databases.

## 0.0.16

- The right sidebar now has **Metadata** and **Artwork** tabs. It opens on Metadata the first time and remembers your last tab.
- **Metadata** shows the selected file’s cover and non-empty values from visible columns, including UCS fields. Click a value to filter the list.
- Click **Pathname** to filter by the file’s folder. The new path replaces the previous tag. Only the tag is limited to 300 px, keeping the end of long paths visible. Metadata shows the full folder path separately from the file name.
- On Windows, file list grid lines stay thin when reopening Media Explorer or switching databases. The UCS search box uses the native focus border.
- Clicking **My Computer** on Windows lists drives in the file list again. Use the arrow to expand or collapse the sidebar tree.

## 0.0.15

- Added **Requiem → Show right sidebar**. Drag the divider to resize the cover grid. Each cover appears once, in file list order.
- Click a cover to filter the current database by folder or open the folder directly while browsing files. The current preview stays loaded.
- The sidebar now caches thumbnails and file fingerprints in SQLite. Reopening a database reuses saved results and checks for added, changed and removed tracks.
- Removed databases have a seven-day grace period. Background cleanup preserves thumbnails shared with other databases or folders.
- Fixed missing FLAC covers when REAPER reports image offsets relative to the picture block.

## 0.0.14

- Fixed missing **Waveform** and **Artwork** cells for same-name files in different database folders. When the path is hidden, Requiem uses the track length and album to distinguish them.
- Added **PeekTree** and **UCS** tabs at the bottom of the sidebar. PeekTree keeps your original shortcuts.
- **Requiem → UCS → Download latest Universal Category List...** downloads the multilingual list and saves it as `Requiem/Data/_categorylist.csv` for offline use. Updates require confirmation before replacing the file. **Clear** resets the search and **Fold** collapses the tree.
- Both tabs share the **Tree arrow size** setting.
- Click a UCS subcategory or category to filter the current database. The tag bar shows the CatID or category and keeps the search box free for keywords.
- **Requiem → UCS → Language** offers 21 languages and defaults to English. Choose either **Show English and translations side by side** or **Show CatID on the right**. The latter keeps names in the selected language and displays each subcategory’s CatID.
- **Requiem → UCS → Check UCS metadata columns...** offers to add missing columns. Select the target files and run **Re-read metadata from media** to refresh the database.
- Fixed Backspace in the UCS search box, added space above and below the tabs and framed the UCS panel.

## 0.0.13

- Added **Filter by database folder** beside the search lock. Hover to browse subfolders or click any folder, including a parent, to filter the database. The **Pathname** tag works alongside existing keywords.
- Folders selected from the preview path or the database folder menu appear only as a **Pathname** tag. The search box shows just your keywords.
- Fixed a Windows text handling issue that could corrupt Japanese database names and folder paths, leaving the **Artwork** and **Waveform** columns blank or returning no matching files.
- Fixed stray vertical grid lines when scrolling the file list horizontally on Windows.

## 0.0.12

- **Requiem → Enable search tags and lock** turns the tag row, path filter and search lock on or off together. It’s on by default.
- Added a single row of **Search** and **Pathname** tags below the search box. Hover over a tag and click **×** to remove it.
- Added **Search within current results** beside Refresh. Lock to combine successive searches with `OR` within the active path. Unlock to clear all filters.

## 0.0.11

- Added **Show grid lines in file list** to fill in missing horizontal and vertical lines using the list’s grid color. The option is off by default.
- Clicking folders in the preview path keeps the waveform, playback position and play or pause state intact. For indexed files, Media Explorer searches the database for the selected folder and its subfolders. For other files, it opens the folder directly.

## 0.0.10

- Fixed duplicate **Requiem** entries in the Media Explorer context menu on Windows.

## 0.0.9

- **Row height and text size... → Tree arrow size** lets you resize the sidebar arrows independently of the text. On Windows, spacing adjusts as arrows grow to keep them clear of folder names and native dotted lines.

## 0.0.8

- On Windows, expand **My Computer** in the sidebar to browse drives and folders. Each drive shows its letter and volume label. **Requiem → Show drives under My Computer** is on by default.

## 0.0.7

- Fixed transparent cover art in the preview pane. Transparent areas now show the current theme’s background, even after switching files or turning on **Show artwork in preview**.

## 0.0.6

- **Requiem → Show preview file path** is on by default. The current file’s path appears to the right of **Channels**. Click a folder name to open it in Media Explorer. The path stays right-aligned and shortens from the left when space is limited.
- Requiem menu items now use sentence case to match REAPER’s menus.

## 0.0.5

- Enable **Requiem → Show Artwork in Preview** to display embedded cover art beside the preview waveform. The option is off by default and works independently of the Artwork column. Covers scale proportionally within a 130 px wide area. Files without covers keep the full waveform width.

## 0.0.4

- Enable **Artwork** in **Show/hide column** or choose **Requiem → Show Artwork Column**. The column starts hidden and is 48 px wide by default. Embedded covers keep their aspect ratio, with at least 1 px between rows. Files without covers leave the cell blank.
- Artwork loads as you scroll and reuses recent thumbnails when you scroll back. Click the **Artwork** header or choose **Sort column → Artwork** to sort using REAPER’s **Image** metadata.
- **Waveform** starts first and **Artwork** starts second when enabled. You can move and resize both columns independently. Requiem remembers your layout.

## 0.0.3

- Open **Requiem → Row height and text size...** in Media Explorer to adjust the file list row height, file list text size, and sidebar text size independently.
- Use **−** and **+** or type a value to preview changes. **Use Default** restores the REAPER default for that setting. **OK** saves changes across sessions and **Cancel** discards them.

## 0.0.2

- The **Waveform** column now shows waveforms when you open a copied database in Media Explorer, even if the copy has no shortcut. Requiem uses the display name to find the matching `.ReaperFileList` file in `MediaDB`. You don’t need to rebuild the database.
