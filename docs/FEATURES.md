# Requiem feature guide

English · [简体中文](FEATURES.zh-CN.md) · [Back to README](../README.md)

## Arrange and MIDI actions

Choose the section in REAPER's Action List and search for `Requiem:`. All four actions work with Media Explorer closed.

| Section | Action | Usage |
| --- | --- | --- |
| Main | Requiem: Hold solo item under mouse cursor | Preview selected items from the mouse position. With no selection, preview the item under the pointer or the track beneath an empty area. |
| Main | Requiem: Hold solo item from first selected item | Preview all selected items from the earliest selected item's start. |
| MIDI Editor | Requiem: Set default MIDI note velocity... | Enter a whole number from 1 to 127 for new notes. |
| Main | Requiem: Open additional MIDI editor window | Select one MIDI item in the arrange view or focus the target take's editor. Run the action once per additional floating window. |

Bind each solo action to a shortcut. Hold to listen and release to stop. Requiem restores the previous track solos, item mutes and edit cursor position.

Requiem saves the velocity in `Requiem/requiem.ini` under the REAPER resource directory. The editor keeps its own value until you set a default. The active editor receives the new value immediately. Other MIDI items receive it once on first activation per project load. On macOS and Linux, the host must support writing this setting.

Additional windows share the same take's MIDI events. Move, resize and close each independently and switch between piano roll, event list and notation views. Requiem skips window creation on incompatible host builds.

## Finding the Requiem menu

Open Media Explorer in REAPER and switch to the details view. Look for **Requiem** next to **Options**. On Windows, press **Alt + R** to open the menu.

On macOS, undock Media Explorer and give it focus to see the menu at the top of the screen. You can dock it again after changing settings. Requiem leaves REAPER’s main menu and the path bar unchanged when docked.

## Floating Media Explorer window

Use the native title bar buttons to minimize, maximize or restore, and close the floating Media Explorer. On Windows, restore a minimized window from its small title bar at the bottom left of the desktop. macOS uses the standard Zoom button. On Linux, the window manager controls the button layout and which windows minimize together. When docked, use REAPER's docker controls.

## Media Explorer tabs

Turn on **Requiem → Enable Tabs** to show the tab strip. This setting is off by default and persists across restarts. Turning it off saves the session once and keeps the current view open. While tabs are off, browsing and restarting Media Explorer leave the saved session untouched. Turn tabs back on to resume it.

Click **+** above the file list to open the current database or folder in a fresh PeekTree tab with no filters. To experiment with the same results, right-click a tab and choose **Duplicate Tab**. Click a tab, use **‹ ›** on the left, or scroll the mouse wheel over the strip to switch. Click **×** or middle-click to close a tab. The last tab stays open.

Hover over a shortened title to see its full text. Drag a tab left or right to reorder it. Requiem saves the new order and keeps the current tab active.

Right-click to move a tab or close other tabs, tabs to the right, or other tabs using the same database. Choose **Rename Tab...** to give a tab a project name. Leave it blank to restore the automatic title.

Each tab keeps its location, search tags and lock, file selection, scroll position and PeekTree, UCS or Similarity view. UCS remembers the filter, expanded categories and selection. Similarity remembers the reference paths, description, search options and completed matches. Switching tabs cancels unfinished similarity queries.

Enabling, restoring or switching tabs restores the list selection without replacing the current waveform. Playing audio continues, and paused or stopped previews stay in place. Similarity reference audio also keeps its playback state. Clicking a file still follows your Media Explorer preview settings.

With tabs enabled, reopening Media Explorer restores the tabs in order and selects the last active one. The session file `Requiem/Data/MediaExplorerTabs.json` in the REAPER resource directory contains paths, searches and result lists. Auditioning network media still requires access to the original files.

## Sidebar

### Save Searches

**Requiem → Save Searches** is on by default. Open **Save Searches** at the bottom of the left sidebar and click **+ SAVE CURRENT SEARCH** to save the current database or folder, keywords and filters. Searches are added only when you click this button.

For example, save a search for `attack` in database A and switch to database B. Click the saved entry to return to A and search for `attack` again. If **Enable Tabs** is on, all tabs share the list and only the active tab changes when you recall a search.

Drag entries up or down to reorder them. Right-click an entry or click **…** and choose **Rename...** to set a display name. Clear the name to show the original title again. Choose **Delete** and confirm to remove the entry. Searches, display names and order persist in `Requiem/Data/SavedSearches.json` under the REAPER resource directory. Turning the option off hides the page and keeps your list.

### Right sidebar

Choose **Requiem → Show right sidebar** to open the sidebar. It is off by default and opens on **Metadata** the first time. Requiem remembers the selected tab and the width you set by dragging the left edge.

The sidebar can take up to half the width of Media Explorer. If the left sidebar is wide, the divider stops sooner to keep the file list visible.

Double-click the divider on the left edge of the right sidebar to collapse it. Double-click the divider at the right edge of the file list to restore the previous width. You can also drag the divider all the way right to collapse the sidebar or drag left to reopen it. The menu option stays checked, and Requiem remembers the collapsed state across sessions.

#### Metadata

Select a file to see its cover and the values of its visible columns. The cover fits inside 130 × 130 px and leaves no gap when missing. Title, format, channels, bitrate or bit depth, length, artist, album and the full folder path appear first. Other columns follow the list order, including Category, SubCategory and CatID if present. Empty values are skipped. Long paths wrap onto additional lines.

Click **Pathname** to filter by the file’s folder. With search tags enabled, the new folder replaces the existing **Pathname** tag. The 300 px limit applies only to the tag. The sidebar shows the full folder path under **Pathname** and the file name separately.

Click another field’s value to filter the list. With search tags enabled, the value appears as a removable tag alongside the current folder, UCS and keyword filters. Clicking another value replaces the metadata tag. For technical fields that REAPER cannot search directly, Requiem checks the current rows in batches. If the resulting file filter is too long for REAPER, the previous results stay in place.

#### Artwork

When a database has no artwork index, the Artwork tab asks before scanning. **Build index** indexes only that database, including files outside the current filter. **Later** skips the scan and stops prompts for that database until you restart REAPER. You can still select **Build index** in the tab at any time.

New covers appear as indexing proceeds. A progress line at the bottom disappears when the task finishes. You can hide the progress window without stopping the task. Previously indexed databases continue to update automatically.

Browse covers in the current file list, even when the Artwork column is hidden. The sidebar refreshes the visible list in batches and pauses that refresh while you drag the divider. The grid adapts to the sidebar width. Each cover fits inside a 160 × 160 px cell with its original proportions. Cells and outer edges have 5 px of spacing.

Each distinct cover appears once, in file list order. Click a cover to open the folder of its first matching file. In a database, this filters the current database by folder and keeps other filters. With search tags enabled, the folder appears as a **Pathname** tag. In a regular folder, the browser enters the directory directly. The current preview stays loaded.

Requiem stores the sidebar index and thumbnails in `Requiem/Data/Artwork/artwork-v1.sqlite3` under the REAPER resource directory. The first scan reads media in the background and saves progress in batches. After a database rescan, Requiem compares file records with the index, reuses matches (including files without covers) and removes deleted tracks from the gallery. Filtering does not remove tracks from the index.

When you return to an unfiltered database, Requiem restores its saved list of distinct covers. A new sort or filter uses the file list order. An index built before you open a database can initially show covers in database order while the sidebar checks the current sort.

**Requiem → Artwork** also works with the sidebar closed.

- **Update artwork index for all databases...** scans registered Media Explorer databases, skips unchanged databases and reuses indexed files.
- **Rebuild artwork index for all databases...** reads every file again after confirmation. Use it if you replaced embedded artwork without updating the database records.
- **Show indexing progress...** lets you pause, resume or cancel a task. Closing the window keeps the task running. After cancelling, run Update to reuse saved batches. A rebuild always starts over.

The cache shares thumbnails by image fingerprint. It keeps about 512 MiB of thumbnail data and regenerates evicted images as they come into view. Building a database index requires SQLite and a writable cache directory. Ordinary folders can still use the in-memory cache.

When Requiem first detects that a database has been removed from Media Explorer’s shortcuts, it keeps the index for seven days. Adding the database back or opening it again cancels cleanup. A registered database stays protected even if its drive is offline. With the sidebar open, idle time is used to remove expired entries in batches. Cleanup keeps any thumbnail still referenced by another database or a regular folder. It never changes the audio files or REAPER databases.

### PeekTree and UCS

Use the tabs at the bottom of the left sidebar to switch views. **PeekTree** opens by default and shows the original Media Explorer shortcuts. **UCS** lets you browse the Universal Category System and filter audio in the current database.

1. Choose **Requiem → UCS → Download latest Universal Category List...**. Requiem uses the system `curl` client to download the [official multilingual workbook](https://www.dropbox.com/scl/fo/lw1i20cgsm4edsvj3awn1/AP_ZhzG3LlpfFLbX309FbOU?dl=1&e=1&preview=UCS+v8.2.1+Full+Translations.xlsx&rlkey=wa2onzo0difpew1nze6odztlp) in the background. On Linux, make sure `/usr/bin/curl` is available.
2. If the list already exists, confirm replacement to update it. Requiem converts the workbook to UTF-8 CSV, verifies it before replacing the list, and removes the temporary download. Cancelling or failing to update leaves the existing list intact.
3. Open **UCS**. The sidebar reads only `Requiem/Data/_categorylist.csv` under the REAPER resource directory and works offline. The tree starts collapsed. Expand a **Category** to see its **SubCategory** entries.

The two levels share a text column. The arrow points right when collapsed and down when expanded. Both tabs use **Row height and text size → Tree arrow size**. On Windows, the UCS tree also uses the native dotted lines.

Choose one of 21 languages under **Requiem → UCS → Language**. English is the default. The **UCS** menu always has one display mode selected.

- **Show English and translations side by side** keeps English on the left and shows the selected translation on the right. When English is selected, each name appears once.
- **Show CatID on the right** shows names in the selected language on the left and each subcategory’s CatID on the right. Categories have no CatID, so their right side stays blank.

Requiem remembers the language and display mode separately. The default mode shows CatIDs. Changing either setting preserves the current database filter.

Search the UCS tree in English or the selected language to filter both levels. A matching category shows all its children. A matching subcategory keeps its parent visible. **Clear** removes the search and restores the full list. **Fold** collapses all categories and keeps the search text.

### UCS metadata and database filters

1. Choose **Requiem → UCS → Check UCS metadata columns...**. Requiem checks the custom keys `IXML:USER:CATEGORY`, `IXML:USER:SUBCATEGORY` and `IXML:USER:CATID`. A check mark means all three keys are configured. Confirm to add only the missing columns. Existing columns keep their names and positions.
2. In the database, select the audio files you want to filter and run **Re-read metadata from media**. This refreshes the database from existing tags in the files. Adding columns does not tag audio.
3. Keep **Enable search tags and lock** and REAPER’s search in user-added metadata columns enabled. Click a subcategory name to filter by its CatID. Click a category name to include all its subcategories, even when the UCS search box hides some of them. The arrow only expands or collapses the category.

The tag bar shows one **CatID** or **Category** tag. Selecting another entry replaces it. The main search box stays available for keywords. Click **×** on the tag to remove the UCS filter while retaining the path and keywords. **Clear** and **Fold** affect only the sidebar.

### Similarity search

1. Open an audio database in Media Explorer and select **Similarity** at the bottom of the left sidebar. Use an English description or choose reference audio.
2. Similarity requires 64-bit Python 3.10, 3.11, or 3.12. **Setup** shows the detected version and offers a Python 3.12 download. Confirm CLAP installation and indexing of the current database. Setup downloads dependencies and a model of about 1.86 GB. Allow several GB of free space. Audio stays on your computer. The environment and index live in `Requiem/Data/Similarity` under the REAPER resource directory.
3. To search by sound, type a short English description such as **Metal bells ringing** and press Enter or click **Text search**. The query compares the description with the indexed audio and leaves the main keyword box free. Existing CLAP installations prompt once to add text support, including about 500 MB of local model data. CLAP reuses your audio index and runs offline by default. Enabling auto-polish sends manually submitted descriptions to your AI provider first.
4. For audio search, drop files onto the tab or click **Add audio...**. Click anywhere in the filename row except **×** to select a reference. In separate search mode, this clears the description and switches to audio search. Ctrl-click or Shift-click to select multiple references. On macOS, use the corresponding system modifier keys. Choose **Match any** for the highest score across references or **Match all** for the lowest.
   - Click the waveform below the filename row to play from that point, even when stopped or paused. The vertical cursor and timer follow playback. Adjust the volume in Media Explorer. The play button toggles pause and resume. Stop resets the position.
   - Use **×** to remove a reference or **Clear** to remove all references.
5. To combine both inputs, check **Combine audio and text**, select one or more reference clips and enter a description. Press Enter or click **Search both**. The slider starts at 70% audio and 30% text. Moving it updates the current ranking after a short pause. With multiple clips, **Match any** or **Match all** determines the audio score before weighting. The **Audio + text** tag shows both inputs. Uncheck the option to return to separate searches.
6. Search the current database by default, a specific database, or all indexed databases. The native list shows the top 100 matches by descending cosine similarity, expressed as a percentage. You can also choose 50, 200, or 500 results. Selected reference files are excluded. Search tags further filter these results.
7. Close the **Similarity**, **Text search**, or **Audio + text** tag to return to the original list. If reference audio is still selected in audio-only mode, click **Audio search** to repeat the search. **Clear** also removes the description and all references. Results are a temporary view. Return to the original list before editing source database metadata.

**Setup** lets you select Python manually, install or repair CLAP, view logs, and choose a compute device. CPU is the default. GPU acceleration requires compatible hardware and drivers. **Requiem → Similarity** offers current or all-database updates, a full rebuild, and cancellation. The first scan of a large library can take time. After cancelling, run an update to reuse saved work. Searches check for database changes. Run an update manually if only the files on disk changed.

### My Computer (Windows)

Click **My Computer** to list drives in REAPER’s file list. **Requiem → Show drives under My Computer** is on by default and adds an arrow beside the shortcut. Click the arrow to expand or collapse the drive tree without changing the current folder.

Each drive shows its letter and volume label, for example `E:\ [SFX]`. If the label is unavailable, only the root path appears. Click a drive or folder name to open it in the file list. Turning the option off hides the tree. Requiem remembers the setting across restarts.

## File list

### AI sound search

Choose **Requiem → AI → AI sound search...** in Media Explorer. To assign a shortcut, find **Requiem: AI sound search...** in the **Main** or **Media Explorer** section of REAPER’s Actions list.

The panel opens at its minimum size the first time. Drag any edge or corner to resize the panel, or drag the bottom edge of the description field to adjust its height. REAPER remembers manual adjustments. Double-click the bottom edge of the field to restore the minimum window size and keep your suggestions and selections.

If REAPER shows a pin in the title bar, click it to keep the panel on top while you audition sounds. Click it again to release the panel.

1. Describe the sound in the top field and press **Enter** to analyze it. Use **Shift+Enter** for a new line. Click the refresh icon to analyze again, or the stop icon to cancel.
2. Click phrases in any group to highlight them. Click again to deselect. You can also navigate with the arrow keys and toggle a phrase with **Space**. Typing and selecting phrases leave the file list unchanged.
3. Review the search text at the bottom left. Click the arrow beside **Search** to choose **Media Explorer** or **Similarity**. A check mark identifies the current destination. Switching keeps your selection and updates the preview. With at least one phrase selected, press **Ctrl+Enter** or click **Search**. The panel stays open while you audition sounds. Press **Esc** to close it.

The main search joins phrases with `OR` by default. **Similarity** combines them into one description for text or combined audio and text search. English works best with CLAP. Right-click the phrases to copy your selection, switch to append mode or choose **Match all (AND)** for the main search. Hover to see the full phrase and any suggested UCS category. Categories do not apply filters.

In the original main search box or **Similarity** description field, **Ctrl+Alt+Enter** opens the panel and analyzes existing text. An empty field just opens the panel. **Ctrl+Enter** in those fields still translates and searches.

Click the gear to open **AI settings**. The provider, API key, model and target language are shared with search translation. Each analysis sends the description to the selected provider and may incur charges. Audio stays local.

Under **AI sound search**, set **Groups** to Auto (2–5) or a number from 1 to 6. Set **Terms per group** to Auto (2–3) or a number from 1 to 4. Both default to Auto and can be changed independently. Click **OK** to apply the settings to the next analysis. You may see fewer terms if the model returns fewer usable phrases or repeats them. Phrases wrap to fit the panel. The panel expands automatically to show up to six rows. If more rows are available, use the scroll bar on the right, the mouse wheel, or **Page Up** and **Page Down**.

### AI sound design

Open **Requiem → AI → AI sound design...** or run **Requiem: AI sound design...** from the Main or Media Explorer Actions list. Describe a sound, then click **Design** or press **Enter**. Use **Shift+Enter** for a new line.

- Switch between **Layers**, **Sources**, **Foley** and **FX chain** without a new request. The plan uses the language of the brief. FX suggestions are starting points for manual adjustments.
- Choose **Media Explorer** or **Similarity** under **Search in**. Click a phrase below the instructions to search immediately. Phrases use the target language in **AI settings**. Switching pages or receiving a plan does not change the current search.
- Enter a follow-up and press **Enter** or click **Update** to revise the plan. **Stop** or **Esc** cancels a pending request. If a request fails, the previous plan remains available.
- **Copy plan** copies all four sections and their keywords. **New** clears the plan. Closing the panel clears the conversation.

The provider receives your description. A follow-up also sends the original brief and the most recent plan. Start a new plan before switching providers. Requests can incur API charges. No audio or project files are sent.

### ElevenLabs sound effects and voiceovers

In **Requiem → AI → AI settings...**, enter your ElevenLabs API key once and click **OK**. Both tools use this key. The text provider key is separate. On Linux, set `ELEVENLABS_API_KEY` before launching REAPER to keep the key across sessions. Allow voice listing and text-to-speech for voiceovers, and sound generation for effects.

Open either window from **Requiem → AI** or the **Main** or **Media Explorer** Actions list.

- **AI sound generation** takes a description. Set **Duration** to **Auto**, a number of seconds or **Time selection** (0.5–30 seconds). **Loop** requests a seamless loop. **More** exposes prompt influence and optional polishing. Choose one to five candidates next to **Loop**. Each gets a separate waveform. When polishing is enabled, all candidates share one revision from the text provider.
- **AI voice generation** loads your available voices. Select a voice and model under the editor. **More** shows stability and speed when applicable. The arrow next to **Generate** offers **Refresh voices**. The script skips polishing and translation.

Press **Enter** for a new line or **Ctrl+Enter** (**Cmd+Enter** on macOS) to generate. Generation sends the text to ElevenLabs and can use credits. **Stop** or **Esc** cancels the local request. A submitted job can still incur charges.

Each window has its own history with the newest batch on top and three rows visible by default. Resize to see more. Use the arrow next to **Generate** to enable automatic preview after generation. This is off by default. Right-click a row to regenerate with its saved settings or load its original text and settings for editing. Regenerating a sound reuses the final prompt, including any previous polishing.

- Click the star to favorite the current version. Toggle **Favorites only** in the counter menu. **Remove version from history** keeps the audio file on disk. **Restore removed versions** restores hidden entries for this tool.
- Each window remembers its size, draft and selections. Scripts, prompts, casting and generation parameters are stored locally in plain text under `Requiem/Data/ElevenLabs` in the REAPER resource folder and in REAPER extension settings. The history excludes API keys. Older files without prompts and settings still support preview, reveal and insertion.

Click a row’s play button to preview it or click its waveform to seek. After selecting a row, use **Up** and **Down** to change rows, **Left** and **Right** to audition alternate versions of the same cue and **Space** to play or pause. Drag a waveform into the arrangement or use the insert menu for the current track, a new track or a new take on each selected item. The save button exports a copy.

- Set **AI settings → ElevenLabs → Save folder** by typing a path or browsing. **Default** restores `Requiem/ElevenLabs` under the REAPER resource folder. Effects go into `Sound Effects` and voiceovers into `Voice`.
- To add the shared folder to Media Explorer’s native shortcuts, check **Add folder to Media Explorer shortcuts** and click **OK**. This preference is saved. While enabled, changing the output folder adds a shortcut for the new folder. Clearing the checkbox leaves existing shortcuts in Media Explorer.
- Click the folder icon to show the selected file in Media Explorer. Right-click a row or click the version counter to browse the current output folder or refresh history.

Changing the folder applies to future generations. History also reads previous locations and the legacy `Requiem/Data/Generated` folders. Existing files stay in place. Projects can reference these files, so copy the media into the project before moving or deleting the originals.

#### Voice scripts and batch generation

Open **AI voice generation**. The default is one version of the whole script in the selected voice. Type your lines or use **Import** to replace the editor contents.

- **Import** accepts UTF-8 TXT, CSV and SRT up to 1 MB. Use a CSV header such as `role,text,start`. The role and start columns are optional. Enter seconds or `HH:MM:SS.mmm` for start times. **Selected REAPER regions** reads the names and starts of selected regions in chronological order on REAPER versions with region selection APIs. Use **By line** for timed scripts and give each line a start time.
- **Roles** recognizes prefixes such as `Mira: Who's there?` or `阿远：别怕。`. Choose a role, then a voice. Unassigned roles use the main voice. Timing and speaker prefixes are excluded from speech. The window remembers role assignments, mode and version count. Speaker changes within a single scene use the Eleven v3 or v4 dialogue endpoint.
- **Tags** inserts emotions, delivery cues and reactions such as `[whispers]`, `[nervous]` or `[sighs]` at the caret. On Windows, you can also right-click the editor. **AI auto-tag script** sends untagged lines to the text provider in AI settings and may incur charges. The plugin adds validated tags locally and skips lines that already contain tags. Edit the result before generating. Adding tags via these commands switches older models to Eleven v3.
- **Mode** groups the entire script, individual lines or paragraphs separated by blank lines. Set **Versions** from 1 to 5 per cue. Check the request count before starting. Three cues with three versions make nine sequential requests and nine local files. Stopping or encountering an error leaves completed files in history.
- **Compare versions** directly in each row. Click **V1**, **V2** and so on to audition and remember a choice. Beyond five versions, the last button opens the full list. Right-click **Regenerate this cue** to add a version with the saved performance settings. **Regenerate cue … from edited script** reads that cue number from the current editor and grouping mode, keeping the original start time.
- **Insert picks** sequences one chosen version per cue from this batch. **Timed picks** places the choices at subtitle or region starts. With favorites filtering enabled, batch commands use only the filtered results. When inserting multiple takes, each chosen version becomes the active take.
- **Insert a batch** by selecting a destination track and a file from that batch. Choose **Sequence** for all versions in cue order from the edit cursor, **Takes** for one item per cue with alternate takes, or **Timed** to align those items to imported starts. Click the main button to insert. One undo removes the whole insertion. Timed items keep their audio lengths and may overlap. Batch grouping depends on the local files and their original names.

### Polish sound descriptions

In **Requiem → AI → AI settings...**, select **Auto-polish descriptions in AI tools and Similarity** and click **OK** to save. The option is off by default. The model rewrites your input in its original language while preserving sources, timing and constraints. **Target language** still controls search terms and translations.

- **AI sound search** and **AI sound design** request the rewrite together with the suggestions, plan or revision. The input field shows the polished text. In sound design, type over the selected text to enter a follow-up.
- A manual **Similarity** text or combined search makes one request to polish the description before searching with the displayed text. Only text goes to the provider. Audio stays local. API charges may apply.
- Typing, clicking a suggested phrase and using either translation shortcut skip polishing. A failed request leaves your input intact. A late response cannot overwrite new edits.

### Translate search text on demand

Open **Requiem → AI → AI settings...** and choose OpenAI (GPT), Google (Gemini), DeepSeek or Zhipu (GLM). Enter your API key and edit the model name if needed. **Target language** offers 21 choices and defaults to English, independently of the UCS display language. Use the **Test connection** menu at the bottom left to choose the current text provider or ElevenLabs. The text test sends the word `rain`. The ElevenLabs test checks read access to the voice list. Select **OK** to save.

For the main search box, enable REAPER’s option to update search only on Enter. Live search keeps its existing behavior. The shortcuts also work independently in the **Similarity** description field. English is recommended for the local CLAP model.

| Key | Example search for the input `雨打车窗` |
| --- | --- |
| Enter | Search the original text `雨打车窗` |
| Ctrl+Enter | Translate and search for `rain on car window` |
| Ctrl+Shift+Enter | Append the translation and search for `雨打车窗 rain on car window` |

Use Control on macOS. Pausing while typing never triggers translation. Editing the text or pressing plain Enter discards a pending translation. Errors leave your input intact. The main box translates the current keywords and preserves existing folder, UCS, metadata and locked filters.

Translation uses system curl and requires internet access. Translation shortcuts send your query to the selected provider and may incur API charges. Audio stays on your computer. Windows saves keys in Credential Manager and macOS uses Keychain. Linux keeps entered keys for the current session. You can also set `OPENAI_API_KEY`, `GEMINI_API_KEY`, `DEEPSEEK_API_KEY` or `ZHIPU_API_KEY` before starting REAPER. Saved keys take precedence.

### Search tags

**Requiem → Enable search tags and lock** controls the tag row, path filter and search lock. It’s on by default, and Requiem remembers your choice. Turn it off to restore the native layout and clear the path and locked searches. An ordinary keyword search stays in place if the lock is open.

The row below the search box shows the active filters. By default, the lock beside Refresh is open and each new search replaces the previous **Search** tag. If Media Explorer waits for Enter, press Enter to apply the new text.

Click the lock to turn on **Search within current results**. Enter a keyword, then replace the search box contents with the next one. Each search adds a tag. For example, searching for `magic` and then `attack` finds files matching either term (`magic OR attack`). Unlocking clears all filters, including the path.

The **Pathname** tag limits all keywords to one folder and its subfolders. The tag is at most 300 px wide. Long paths show `...` on the left so the last folders stay visible. The filter uses the full path. When you select a folder from the preview path or the database folder menu, its path appears only in the tag. The search box stays available for keywords. Changing keywords keeps the path active. Hover over a tag and click **×** to remove just that condition. Use the mouse wheel over the row to reach tags that don't fit.

### Filter by database folder

With **Enable search tags and lock** on, the folder button stays to the right of the lock. It shows a closed folder during regular browsing and an open folder in a database. The filter menu is available when the database contains indexed folder paths.

Click **Filter by database folder** and hover over a folder to expand it. Click any folder, including a parent, to show indexed files in that folder and its subfolders. The selection replaces the **Pathname** tag and keeps your keywords. Click **×** on the tag to remove the filter. Leaving the database clears the folder selected from this menu.

### Grid lines

Enable **Requiem → Show grid lines in file list** to show horizontal and vertical lines in details view. Requiem fills in missing lines using the list’s grid color and keeps native dividers in place. Turn the option off to restore REAPER’s original appearance. It’s off by default, and Requiem remembers your choice across restarts.

### Column layout

Right-click a column header and open **Show/hide column** to toggle each extension column independently. The **Requiem** menu offers the same controls.

| Column | Requiem menu item | Initially visible | Default position | Default width |
| --- | --- | --- | --- | --- |
| Waveform | Show waveform column | Yes | First | 144 px |
| Artwork | Show artwork column | No | Second | 48 px |

With both columns visible in the default layout, REAPER’s built-in columns follow them. Drag a header to move a column or drag its edge to resize it. Requiem remembers each extension column’s visibility, position, and width across sessions.

### Waveform

**Waveform** shows the entire audio file. Click a point on the waveform to preview from that position. Click and double-click behavior follows Media Explorer’s playback settings.

REAPER draws the waveform, and Requiem adapts its color to the row’s selection state. Requiem caches recently viewed waveforms so they can reappear as soon as you scroll back. When several databases have the same name, Requiem uses the selected database to resolve the files in the list.

### Artwork

**Artwork** shows the cover embedded in the audio file. Files without a cover have an empty cell. Images fit within the row height and column width, preserve their aspect ratio, and leave at least 1 px between adjacent covers.

Requiem loads covers for visible rows as you scroll and reuses recently cached thumbnails when you scroll back. On Linux, image decoding requires the GdkPixbuf runtime.

Click the **Artwork** header or choose **Sort column → Artwork** to sort using REAPER’s **Image** metadata. Click the header again to reverse the order. The first sort in a folder may take longer while REAPER reads missing metadata.

## Preview pane

### File path

**Requiem → Show preview file path** is on by default. It shows the current preview file’s full path to the right of **Channels**, aligned with the right edge of Media Explorer, and hides the duplicate file name below the waveform. Turn it off to restore the file name. Requiem remembers this setting across sessions.

The path uses a single text color with no underlines. Only the folder under the pointer changes color. Click any folder in the path to browse it. You can move between folders without interrupting playback or changing a paused position. The waveform and path stay with the current preview until you preview another file.

- With **Enable search tags and lock** on, clicking a folder for a file in a Media Explorer database sets the **Pathname** tag to that folder and includes its subfolders. Existing keywords stay active. If several databases contain the file, Requiem prefers the one you previewed it from.
- If no database contains the file or **Enable search tags and lock** is off, Media Explorer opens the folder directly.

If **Leading path** was off, Requiem enables it while the path filter is active and restores it when you remove the **Pathname** tag.

When space is limited, the path shortens from the left to keep the filename and nearest folders in view. The playback controls keep their space. Even a partially visible folder name opens the full folder path.

### Artwork

Enable **Requiem → Show artwork in preview** to show the current file’s embedded cover to the left of the preview waveform. This setting is off by default, works independently of the Artwork column, and persists across sessions.

The cover fits within a 130 px wide area and the height of the preview pane, preserving its aspect ratio. With the radar off, the waveform uses the full width when the file has no cover or you turn preview artwork off.

### Radar overview

Enable **Requiem → Show radar overview in preview** to see the whole file as a circular waveform on the left. Requiem wraps the waveform drawn by REAPER into a ring. The hand moves clockwise from the top. Click the ring to seek, even when the main waveform is zoomed in. The radar works with the Waveform column hidden.

The radar appears immediately when enabled. Until you load a file, it shows an empty ring and time placeholders. The current preview takes priority over background waveform loading.

Above the ring, **Current** shows the playback position, **In** and **Out** mark the selection boundaries, and **Duration** shows the selection length. With no selection, the range covers the entire file. Timecode follows the project frame rate.

The radar is off by default. It shares the preview area with **Show artwork in preview**. Turning either option on turns the other off. You can turn both off. Requiem remembers the setting across sessions.

### Silence skipping

**Skip silence during preview** is on by default. Once analysis finishes, the preview waveform shades pauses that playback will skip. The shading adapts to the waveform background. This works even when the Waveform column is hidden.

- **Minimum silence to skip** defaults to **100 ms**. Choose **Any detected silence** or a minimum of 100, 200, 300, 400, 500, or 600 ms. Shorter pauses stay within the same audio segment.
- **Silence threshold** defaults to −90 dBFS. Other choices are −80, −70, −60, −50, and −40 dBFS. Requiem detects silence when all channels stay at or below this level for at least 5 ms. Raising the threshold treats more quiet sounds as silence.

Changing the threshold reanalyzes the current preview in the background. Turning off **Skip silence during preview** hides the shading and disables the related settings and dragging options. Turning it back on restores your choices.

### Dragging audio segments

Turn on **Drag audio segments** to drag an unshaded part of the preview waveform into the arrange view. Shaded pauses and the ends of the file define the segment boundaries. If there are no shaded pauses, you can drag the whole file. Zooming in preserves the full segment. Dragging is off by default.

**Play from segment start on click** is on by default. With segment dragging enabled, click a segment to preview it from the start. Turn this option off to preview from the position you click.

## Row height and text size

Open **Requiem → Row height and text size...** to adjust each setting independently. All four start with REAPER’s defaults and remain active when the Waveform column is hidden.

| Setting | Range |
| --- | --- |
| File list row height | 16–64 px |
| File list text size | 10–24 px |
| Sidebar text size | 10–24 px |
| Tree arrow size | 10–24 px on Windows and Linux, 12–24 px on macOS |

Adjust the tree arrows independently of the sidebar text. On Windows, larger arrows get more room beside the folder names and at both ends of the native dotted lines. **Use Default** restores REAPER’s original arrows and spacing.

Use **−** and **+** or type a whole number to preview the change. Rows expand as needed to fit the text. **Use Default** restores REAPER’s default for that setting only. **OK** saves your changes across sessions. **Cancel** discards them.
