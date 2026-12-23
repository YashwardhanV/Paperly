# Paperly handoff

## UI rebuild / U0–U7 / 23 December 2026

U7 steps 1–6 are built and wait for their desktop checks: Undo toasts on `ui/u7-undo` (cut from `ui/u6-auto-backups`), the save banner on `ui/u7-save-banner`, empty states on `ui/u7-empty-states`, the welcome on `ui/u7-welcome`, the keyboard sheet on `ui/u7-keyboard`, and Quick Note on `ui/u7-quick-note`, each cut from the one before. **Next:** do the open desktop checks in [TODO](TODO.md#ui-rebuild--plan), then delete the old UI. Version 1.0.0 was released on 23 December 2026 with both interfaces, before those checks.

U4 (sheets and Settings) and U5 (study and spaced review) are built and wait for their desktop checks. All nine U6 features (new features) are built too, and wait for theirs: smart paste is built on `ui/u6-smart-paste`, cut from `ui/u5-study-review`, Copy for AI on `ui/u6-copy-for-ai`, checklists on `ui/u6-checklists`, note links on `ui/u6-note-links`, Pin and Today on `ui/u6-pin-today`, Sort Inbox on `ui/u6-sort-inbox`, Ctrl+Tab with back and forward on `ui/u6-ctrl-tab`, Version history on `ui/u6-version-history`, and automatic backups on `ui/u6-auto-backups`, each cut from the one before.

**U5 changes the library.** The first start of a U5 build, in either chrome, upgrades the library to schema v6 and keeps a verified `notes.sqlite3.v5-backup` beside it. Paperly 0.8.0 then refuses that library. To go back, use the backup. Try U5 builds on a test profile first (`PAPERLY_TEST_PROFILE`).

 The new interface is being built in phases U0–U7 from the [plan](docs/UI-REBUILD.md). U0 is on `ui/u0-foundations`; U1, U2 and U3 are committed together on `ui/u1-titlebar-palette`; U4 is on `ui/u4-sheets-settings`; U5 is on `ui/u5-study-review`. Status and open desktop checks are in [TODO](TODO.md#ui-rebuild--plan), and evidence in [progress](PROGRESS.md#ui-u5).

**Turning it on.** Classic stays the default. Add `[Editor] chrome=new` to `writing.ini` in the profile directory (for a test profile, `%LOCALAPPDATA%\Paperly\test-profiles\<name>\writing.ini`). `chrome=classic` brings back the Phase 8 interface; the next step of U7 removes the flag. The packaged [guide](packaging/README.md) still describes classic only.

**What `chrome=new` has**

- U1: a custom title bar with no menu bar, the Ctrl+K palette for notes, commands and notebooks, and an in-note find bar. Alt or F10 alone opens the palette in command mode; ⋯ holds the classic menus.
- U2: a sidebar and a rich note list that scroll through the whole library, with row actions, Trash and an Undo toast. Below 1,180 DIP the sidebar becomes a rail; below 860 the list becomes a drawer (Ctrl+O).
- U3: a format toolbar, paper styles (Notebook, Clean, Study, Night), format as you type, a slash menu, a selection bubble, code block and margin chips, quiet saving, and a toolbar that hides after 2 s of typing.
- U4: sheets and popovers instead of dialogs and message boxes, F2 to rename inline, a new-notebook row, dragging a note to a notebook, the Export sheet with a live preview, Note info, and a Settings page.
- U5: the Study panel (Outline, Ribbons, Questions, and a card for marks that need placement), revision on the page with covered answers, and Review across notebooks from the sidebar.

- U6: Ctrl+V turns Markdown into headings, lists, quotes, code and marks, with an Undo toast; Ctrl+Shift+Alt+V pastes plain text. Copy for AI adds the title, notebook and source to the Markdown of a note or selection; the note row menu has it too. `[ ] ` makes a checklist item, and its box or Ctrl+Shift+Enter ticks it. `[[` finds a note by title and links to it; Ctrl+click or Enter opens a link, and “Linked from” under the page lists the notes that link here. Ctrl+Alt+P pins a note to the top of its notebook. Ctrl+D or Today in the sidebar opens the day's note in Journal, or in the notebook chosen in Settings. Ribbons in the sidebar lists the notes that hold one. Sort, beside the Inbox heading, shows Inbox one note at a time to file. Ctrl+Tab lists the last 8 notes while Ctrl is held, and Alt+← and Alt+→ go back and forward through the notes of the session. Version history lists the note's versions by day and shows the chosen one with what was added and removed since; Restore keeps the text it replaces as a version. Once a day, a minute after launch, Paperly puts a checked copy of the library in `Backups` in the data folder, or in a folder chosen in Settings, and keeps 7 days and 4 earlier weeks.

- U7: moving a note, removing a notebook and moving to Trash can be undone from a toast. A failed save shows a banner above the paper with the reason, Retry and Save a copy until it is solved. Every empty place says what goes there and has one action. A new, empty library starts with a welcome of three cards, once. Ctrl+/ lists every shortcut with a search field. Quick Note has its notebook and Keep on top in the title bar, and Open in Paperly and Done below; Settings chooses the notebook it opens in.

**Keys added in `chrome=new`:** Ctrl+/ keyboard shortcuts, Ctrl+K search, Ctrl+Shift+P commands, Ctrl+Alt+P pin, Ctrl+D today's note, Ctrl+Tab switch note, Alt+← and Alt+→ back and forward, Ctrl+. selection actions, Ctrl+, Settings, Ctrl+Shift+N new note (Ctrl+N stays Quick Note), F6 to move between the sidebar, the list, the toolbar and the page. Typing `# `, `## `, `### `, `- `, `* ` or `> ` at the start of a paragraph, `**bold**`, `_italic_` or `==highlight==`, or ```` ``` ```` then Enter formats as you type; Ctrl+Z right after restores the characters. `/` at the start of a paragraph or after a space opens the slash menu.

**Keys in Version history:** ↑ and ↓ choose a version, F3 and Shift+F3 go to the next and previous change, Esc closes.

**Keys in Sort Inbox:** 1–9 move the note to that notebook, 0 to a suggested one past the ninth, N makes a notebook, M lists them all, P pins, Del trashes, → skips, Ctrl+Z undoes the last step, Esc ends.

**Keys in revision and Review:** Space reveals, ← and → move between questions in revision, 1–4 grade in Review, E edits the question, Esc ends.

**Settings.** Ctrl+, or the row at the bottom of the sidebar. Each choice is written to `writing.ini` at once, through `src/win/preferences`. U4 added `newPaper` (paper for new notebooks) and `shortcut` (the Quick Note key) to `[Editor]`. Theme, motion, backup and the shortcut left the ⋯ menus; the palette still lists them.

**Where the code is**

- `src/win/theme`, `canvas`, `icons.h`, `commands`, `uia`: U0's shared pieces. Every command, including U3's ids 300–314, is in the `Commands` table.
- `src/win/palette`, `reader`, `findbar`, `toast`: U1. `library_view` and the `Panels` model: U2.
- `src/win/toolstrip` (a native Toolbar painted through Canvas), `formatbar`, `bubble`, `slash`: U3. `src/store/shortcuts` holds the typed shortcuts and the code language label; `EditorDocument::convert` makes each shortcut one undo step.
- `src/win/sheet` (the panel, its message loop, confirm and prompt), `popovers`, `export_sheet`, `settings_view` and `preferences`: U4. `export.cpp` keeps the classic dialogs and the job functions both interfaces share.
- `src/win/study_view` (the panel), `slips` (the covers and the revision bar) and `review_view` (the Review page): U5. `src/store/schedule` holds the scheduling and the due list; `Worker::review` is the queue for grades.
- `src/store/markdown` holds both directions, Copy as Markdown and smart paste; `EditorDocument::reformat` makes the formatting its own undo step after the plain paste. `writeClipboard` marks Paperly's own copies (`ClipboardSource`). `markdownForAi` adds the lead, and `readNote` in the library reads a row's note without opening it: U6.
- Checklists are `Role::task` with `BlockStyle::done`. `EditorDocument::toggleDone` is the undo step, `Surface` paints and hit-tests the box (`taskBox`, `taskAt`), and `roleCode` in `note.h` is the number that revisions and export jobs store: U6.
- Note links are `SpanKind::link` spans whose value is the note id. `EditorDocument::link` is the undo step. `LibraryQuery::linksOf` reads the backlinks and the state of each target, and `Surface::lost` holds the targets to strike through. `src/win/links_view` has the `[[` list and the strip; the rest is in the note links section of `main.cpp`: U6.
- A pin is `notes.pinned_utc`, set by `Mutation::pin` without a new revision. A notebook listing reads the pinned group first (`Cursor::source` -1), then the rest. `LibraryQuery::ribbons` is the Ribbons place (`Panels::place`). `findToday` picks the notebook and note, `Action::today` runs after the open note is saved, and `journal` in `writing.ini` holds the notebook id: U6.
- Sort Inbox is `src/win/sort_view`, hosted like Review. It keeps the queue and the undo list; `sortWrite` in `main.cpp` runs one write through the row actions' path, and `sorted` answers it. `inboxQueue` and `inboxCard` read the library. `LibraryQuery::suggestFor` finds the suggested notebook on the reader thread. `LibraryChange::position` puts an undone move back in its place: U6.
- `src/win/trail.h` holds the notes of the session in memory. A load or the first save of a new note adds to it (`Trail::visit`), and `Trail::step` marks a step under way. `liveNotes` reads the titles and leaves out Trash. The Ctrl+Tab list is a second `LinkMenu`, of the kind `switcher`: U6.
- `src/store/compare` compares two versions of a note: paragraphs by block id, then by text, then words. `LibraryQuery::versionOf` runs it on the reader thread. The page is `src/win/versions_view`, hosted like Review, and draws the version with `Surface`. Restoring is the same `Operation::restoreNote` as before. Classic keeps its menu and dialog until U7: U6.
- `src/store/autobackup` names the daily copies, picks the ones that can go and makes the copy. `copyLibrary` reads through its own connection in one read transaction, so saves neither wait nor get in, and calls a `Pace` between small steps of the copy and its checks. `src/win/backup_runner` is the background-priority thread: its pace waits for a second without keys and stops for Quick Note and closing. The timer, the toast and the settings are in the daily backup section of `main.cpp`; `autoBackup`, `backupFolder` (non-ASCII as `%xxxx`) and `lastBackup` are in `writing.ini`: U6.
- `Completion::inverse` is the `LibraryChange` that undoes an organize, and `undoOrganize` runs it; `Mutation::restoreBook` brings back a notebook from `RemovedBook`. `src/win/banner` is the save banner, `empty_state` the empty places, `welcome` the first-run sheet, and `keyboard_sheet` the shortcut list, filled by `matchShortcuts` in `commands`. `filter_list.h` is the searchable list it shares with the popovers: U7.
- Quick Note's controls are made in `ensureQuickChrome`, after the editor takes input, so they never delay the first key. `Operation::initialize` brings the notebooks. `chooseQuickBook` sets `note_.notebook` before the first save, or moves the saved note; typing waits in `navigationInput_` while `storingLook_` is set. `welcomed` and `quickBook` are in `writing.ini`: U7.
- `src/win/main.cpp` wires it all in its `chrome=new` sections (`modernMessage`, `layoutModern`, `modernKeys`, `modernCommand` and the U3 functions).

**Testing it.** `verify_x64.py` runs the UI journeys, including `ui_sheets.py` for U4, `ui_study.py` for U5, and `ui_paste.py`, `ui_copy.py`, `ui_tasks.py`, `ui_links.py`, `ui_pin.py`, `ui_sort.py`, `ui_trail.py`, `ui_versions.py` and `ui_backup.py` for U6, and `ui_undo.py`, `ui_banner.py`, `ui_empty.py`, `ui_welcome.py`, `ui_keys.py` and `ui_quick.py` for U7, listed under [Build and verify](#build-and-verify). On the harness's private window station `IsWindowVisible` is false for every window and `WM_PAINT` never arrives: check the `WS_VISIBLE` style, and time paints on a desktop of the interactive station.

## Paperly 0.8.0 / Phase 8 / 18 December 2026

Use the [unsigned setup](out/phase-eight-x64/Paperly-0.8.0-x64-Setup.exe) or [portable ZIP](out/phase-eight-x64/Paperly-0.8.0-x64.zip) for local evaluation. The [release checklist](packaging/CHECKLIST.md) contains exact build and test commands, signing configuration, compatibility matrix and tester protocol. See [results](PROGRESS.md#phase-eight) and [recovery instructions](packaging/README.md#recover-after-reinstall-or-transfer).

Keep the Phase 7 lab and binaries intact while timing runs continue. The new editor has different version resources and a corrected v4 backup picker. Phase 7 numbers cannot qualify this binary. Use fresh evidence directories and retain the setup hash. The historical Phase 7 instructions below reproduce the earlier comparison.

## Phase 7 archive

Phase Seven has an unsigned Windows x64 candidate. See [results](PROGRESS.md#phase-seven), [timed checks](out/phase-seven-lab/endurance.md) and [remaining gates](TODO.md). Phase Six remains the comparison build. Preserve both executables, their complete export directories and the traces.

## Current build · 17 December 2026

Open [Paperly](out/phase-seven-x64/Paperly.exe) or extract the [portable ZIP](out/Paperly-Phase-7-x64.zip). Close earlier versions before normal use. Paperly shares the per-logon activation protocol with Pagewren and Marginleaf to prevent concurrent writers. The test harness uses separate synthetic profiles.

Paperly checks for a database or an active restore marker under `%LOCALAPPDATA%` in the order Paperly, Pagewren, Marginleaf. It opens the first match in place. If no library exists, it checks for `writing.ini` in the same order before creating a new profile. Test folders alone have no effect.

## Phase Seven · Reproduction

The [efficiency gate](Paperly-Architecture.md#section-29) requires physical qualification. Local results use GCC 16.2 x64. The native suites are in `out/phase-seven-gcc-{debug,release}/Testing/Temporary/LastTest.log`. The package check uses a temporary installation and private shortcuts. Avoid rebuilding or replacing binaries during timed checks. The lab needs Python with psutil. The installed app has no Python dependency.

Run these independent checks from the project root with a fresh output root. The four short and two long scenarios can also be run separately. Each process records its own host profile. The comparison alternates builds on copies of one frozen snapshot. The 60-second typing run without per-key trace writes helps isolate measurement overhead.

```powershell
$env:PYTHONPATH = 'out/export-tools/python'
$old = 'out/phase-six-x64/Paperly.exe'
$exe = 'out/phase-seven-install-check/app/Paperly.exe'
$lab = 'out/phase-seven-repeat'
python tests/qualify.py $old "$lab/baseline"
python tests/qualify.py $exe "$lab/candidate" --baseline "$lab/baseline"
python tests/compare_builds.py $old $exe "$lab/baseline/library/benchmark/benchmark.sqlite3" "$lab/paired"
foreach ($mode in 'full','off','pressure','idle','background','soak') {
    python tests/efficiency.py $exe "$lab/$mode" $mode
    if ($LASTEXITCODE) { throw "Incomplete run $mode" }
}
python tests/endurance_report.py $lab idle=0 background=0 soak=0
```

The timed report accepts live Python PIDs instead of 0 to refresh every minute. The recorded run uses `idle-final`, `background-final` and `soak`. The earlier idle and background trials used an incorrect shutdown assertion. Closing a Quick Note launched from the primary returns to the original note. The corrected runs verify both notes after closing the primary. A summary without `complete.json` cannot certify a timed run.

The prepared [cold series](out/phase-seven-lab/cold/series.json) retains a synthetic library. After the timed checks, use `python tests/cold_capture.py $exe out/phase-seven-lab/cold` once per fresh reboot before opening Paperly. It waits 60 seconds, measures a Quick Note launch and paste, checks reopening, then verifies the executable hash. Setup is excluded. A new series needs a new output path and `--prepare` once before its first reboot. No script schedules restarts. This process-launch probe needs a separate shortcut and physical presentation cross-check for reference sign-off.

For the complete compiler and Windows test sweep, run `python tests/verify_x64.py --qualify-editor`. Use a fresh stage and archive when repackaging. Keep earlier evidence for comparison.

## Phase Six · Export · Verified locally

The app and the three export helpers must travel together. Keep the complete `export` directory beside Paperly.exe. The installer also copies the runtime, licenses, fonts and guides. The editor still uses schema v5 and retains the Phase Five motion settings. See the [guide](packaging/README.md) for scope, question placement, keyboard use, saving and retry.

- `src/win/export.cpp` owns the native dialogs, selection, private job folder, child job object, progress timer, preview and Save As flow. File > Export and Ctrl+Shift+E run through the session save barrier. The active notebook follows the open note. Optional defaults live in `export.ini`. Shutdown offers to cancel or return to the running job.
- `src/export/snapshot.cpp` starts the first read before editing resumes, copies the selected revisions in order on a background thread, then drops the reader. UTF-16 ranges become paragraph-local UTF-8 byte ranges. Staged jobs are local readable files under the profile's `exports` directory. Abandoned marked job folders are removed on the next successful store open.
- `src/export/book.cpp` validates options and streams ordered blocks. TXT writes explicit line endings. EPUB writes disk-backed ZIP entries and escaped semantic XHTML. PDF uses two passes for notebooks and PDFium for a single visible page. Rendering runs in the selected child. A failed destination replacement retains the generated bytes for another attempt.
- `tests/export_test.cpp` covers edits, reorder and deletion between the first read and the copy, a partial write limit, cancellation and a destination appearing before publication. `tests/export_ui.py` checks the native dialogs, exact text, the real Save As picker and sharing violations. The [Phase Six report](PROGRESS.md#phase-six) lists measurements and limits.

### Additional export verification

Run from the project root after the standard x64 suite. The optional checks used the local Python modules in `out/export-tools/python`, a Java runtime and EPUBCheck 5.3.0. The installed package needs none of them. Use a new archive and install-check directory for another packaging run.

```powershell
$build = 'out/phase-six-gcc-release'
$env:PYTHONPATH = 'out/export-tools/python'
$checker = 'out/export-tools/epubcheck-5.3.0/epubcheck.jar'
python tests/export_edges.py "$build/src/win/Paperly.exe" "$build/evidence/export" $checker
python tests/export_formats.py "$build/evidence/export" $checker
python tests/export_pages.py "$build/src/win/export/pdf.exe" "$build/evidence/pdf-pages"
python tests/export_budget.py "$build/src/win/Paperly.exe" "$build/evidence/export-budget"
cmake --install $build --prefix out/recheck-x64
./tests/verify_package.ps1 -Stage out/recheck-x64 -Archive out/recheck.zip -Destination out/recheck-install
python tests/export_ui.py out/recheck-install/app/Paperly.exe out/recheck-install/journey
```

For Kindle compatibility use [Amazon Kindle Previewer](https://kdp.amazon.com/en_US/help/topic/G202131170). Pass its CLI as the second argument to `python tests/export_kindle.py out/phase-six-gcc-release/evidence/kindle path/to/KindlePreviewerCLI.exe`. This runs local conversion and quality checks on only the three synthetic EPUBs from the UI and edge tests. The [final conversion summary](out/phase-six-gcc-release/evidence/kindle-final/Summary_Log.csv) records all three books. Use an empty destination on a repeat run. Without the CLI argument the script checks the existing reports, embedded source and sample phrases in the converted content.

## Phase Five · Interruptible motion

- `src/win/motion.cpp` manages one nonactivating GDI overlay. The editor and sidebar keep ownership of input. A turn captures the outgoing viewport only after the prior save succeeds. The new note is editable before its first frame. A search or ribbon jump uses a destination cue. The Full setting also animates highlights, creation, focus mode, sidebar changes and notebook headers. Quick Note has no entrance effect.
- **View > Motion** persists in the Editor section of `writing.ini` on close. Values 0 through 3 select Follow Windows, Full, Reduced and Off respectively. Windows client-area animation changes take effect immediately. High contrast, remote sessions, a failed draw, memory pressure and oversized snapshots suppress animation. Reduced and Off use a static outline on location jumps.
- `src/win/main.cpp` replaces obsolete selections while a save or load is pending. Typing queued for a selected note pins that destination until the input has been delivered. The active page remains selectable between loads. Input cancels a visible overlay before dispatch. A one-shot timer shares the UI thread's blocking wait and is closed on every exit.
- Run `python tests/motion_ui.py out/phase-six-x64/Paperly.exe out/phase-six-evidence/motion` for the input, fallback, preferences and 200-switch checks. For 200 uninterrupted turns and a Phase Four upgrade, append `--endurance out/phase-four-x64/Paperly.exe` using a separate evidence directory. Use `--no-trace` instead to time 200 immediate edits with a resize and minimize/restore after each edit. Tests create temporary libraries on a private desktop.
- The trace uses `FX.generation.target.effect.event.value`. Begin and reverse events report planned milliseconds. Capture, paint and completion or cancellation report microseconds. Estimate, allocated and retained report bytes. Timer reports whether a handle remains. Miss counts delayed frame intervals. The CSV of switches records dispatch time, process private commit and GDI and USER object counts. Test-only messages simulate pressure, device failure and a DPI notification. Real monitor and touchpad checks remain separate.

## Phase Four · Organize and retrieve

- `src/store/migration.cpp` upgrades versions 1–4 to v5 after publishing a verified pre-upgrade snapshot. Notes initially follow recent activity within their notebook. Moves append. Reordering swaps adjacent keys. Trash retains the notebook and key. Removing a notebook transfers all of its rows to the end of Inbox in order, retaining deleted state and optionally trashing the live notes.
- `src/store/library.cpp` serializes notebook changes with the writer. Each page read uses a separate read-only transaction against the active database. Title pages use order and ID. Indexed results use rank, source and ID. FTS5 indexes visible titles and paragraph text independently. Triggers keep both in sync. Backfill and staging verify indexed counts and external content integrity. Snippets resolve to block IDs and UTF-16 ranges. Literal scans run in row ID order with cancellation and progress.
- `src/win/panels.cpp` owns the native controls, one on-demand reader thread, one pending request and a generation check. Library mutations invalidate pending results. Completion updates the controls without moving focus. Quick Note starts without a reader or study panel.
- The editor rebases UTF-16 annotation positions together with text. SQLite stores the committed block ID and local offset. A deletion that consumes the paragraph keeps up to 96 UTF-16 units of context. Undo and revision snapshots include the annotations. Older revisions have no annotations. See [the guide](packaging/README.md) for keyboard commands.
- Run `python tests/library_ui.py out/phase-six-x64/Paperly.exe out/phase-six-evidence/library` for the Windows journey and 10,000-note benchmark. The benchmark leaves its synthetic snapshot, trace and timings in the benchmark folder. `tests/library_test.cpp` covers keyset pagination, split/merge, version restore, backup and notebook removal.

## Phase Three · Writing surface

- `src/win/surface.cpp` applies runs of paragraph and inline styles to Windows Rich Edit. It measures visible wrapped lines with native geometry, draws rules below the text, skips code and respects Windows high contrast. No offscreen buffer scales with the note. The font picker enumerates installed faces only when opened. Body handwriting and cursive titles use installed Segoe Print and Segoe Script. Code uses Consolas. Phase Six adds private export fonts only.
- `src/store/editor_document.cpp` maintains one style per logical paragraph alongside block IDs. Format, list depth, indentation and code paste participate in semantic undo. Rich Edit owns selection, caret and composition. Clipboard text remains Unicode with CRLF on copy and logical LF in the model.
- A transaction upgrades the v3 library to v4 after publishing a .v3-backup. The v4 schema uses the existing block kind, alignment, depth and spans. Revisions retain styles, source and appearance. Previous revisions load with plain paragraphs. Appearance tokens store face, ink, ruling and cursive choices followed by an optional family. An empty note token follows the notebook. Inbox is the reserved first notebook.
- `writing.ini` in the profile directory holds motion, app theme, editor zoom and separate normal and Quick Note placement. These local window preferences stay outside the SQLite backup. The [packaged guide](packaging/README.md) lists commands and shortcuts.

## Implementation

- `src/win/main.cpp` owns the window, Rich Edit, one active document, autosave, and the save barrier for switching or closing. Quick Note accepts input while SQLite opens. When switching into Quick Note, incoming text can queue behind the previous note's save.
- `src/win/activation.cpp` owns the per-logon instance guard and bounded activation pipe. The pipe accepts normal and Quick Note commands. The global hotkey is registered while the app is running. The default is Ctrl+Alt+N, with Ctrl+Alt+Shift+N and Off available in File.
- `src/win/worker.cpp` serializes SQLite work. `src/store/store.cpp` opens the Inbox in WAL mode with FULL synchronous writes. The store keeps one ordered block per logical paragraph, with block-local UTF-16 positions for spans, the caret, and the viewport. Save receipts retain the last 32 batch mappings per note.
- A position-only save checks the draft, revision and deletion state before updating the view and resume order. It leaves content revisions and batch receipts untouched. A newer edit supersedes a failed position update.
- Existing libraries stay in their original directories. A fresh installation opens at `%LOCALAPPDATA%\Paperly\notes.sqlite3`. Restore stages a new library in the same folder and atomically publishes the `active-library` marker. Previous database files remain available for recovery. The installer uses `%LOCALAPPDATA%\Programs\Paperly`. The isolated test profile and trace settings are `PAPERLY_TEST_PROFILE` and `PAPERLY_TRACE_FILE`.

## Build and verify

Run `python tests/verify_x64.py` from an x64 MSVC developer shell or with WinLibs x64, CMake and Ninja on PATH. The optional `--tools` argument accepts a DevTools directory containing `winlibs/mingw64/bin`, `cmake-*/bin` and `ninja`. The default local directory is `out/DevTools`. This builds isolated Debug and Release trees, checks the AMD64 executable header, runs the CTest suites, the export and library journeys, the Release search benchmark, the motion tests and all seven earlier Windows harness modes and records results under each build's evidence folder. Manual input, accessibility and visual checks are still required.

It also runs the UI rebuild journeys, which switch their own test profile to `chrome=new`:

- `tests/ui_foundations.py`: the U0 flag journey.
- `tests/ui_palette.py exe evidence [journey|benchmark|quick]`: U1. It covers the title bar, the Ctrl+K palette, the command walk and the find bar, the 10,000-note palette search benchmark, and Quick Note first paint in classic and new chrome.
- `tests/ui_library.py exe evidence [journey|benchmark]`: U2. It covers the sidebar and note list by keyboard, the Narrator row name and responsive widths. Its benchmark measures note switching and scrolling 10,000 rows.
- `tests/ui_editor.py exe evidence [journey|benchmark|screens]`: U3. The journey covers the format toolbar, typed shortcuts with one-step undo, the slash menu, the selection bubble, code and margin chips, simulated composition, quiet saving, hiding the toolbar while typing, paper styles, the overflow and Quick Note. It runs on a private window station so it can own the clipboard. The benchmark times typing with the toolbar shown and hidden; `screens` writes PNG captures for review. Both use a desktop on the interactive station, where `WM_PAINT` arrives.

Benchmarks assert their budgets only when the executable path contains `release`. `tests/ui_chrome.py` holds the shared helpers.

The optional performance mode runs with `python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/performance --performance-only`. Append `--no-typing-trace` and use a separate evidence folder to compare typing without per-character log writes. The timing ends at message dispatch.

The local toolchain in `out/DevTools` is a copy of WinLibs, CMake and Ninja. The commands below stage Phase Six separately to preserve the earlier builds.

The primary build instructions assume an x64 MSVC developer shell. This workstation has WinLibs GCC 16.2.0, CMake, and Ninja. Both configurations were built with GCC. Start a fresh build directory when changing compilers.

```powershell
cmake --preset win-x64-debug
cmake --build --preset debug
ctest --preset debug
cmake --preset win-x64-release
cmake --build --preset release
ctest --preset release
cmake --install out/release --prefix out/phase-seven-x64
python tests/motion_ui.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/motion
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/surface --surface-only
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence --cycles 100 --idle-seconds 30
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/hotkey --hotkey-only
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/recovery --recovery-only
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/durability --durability-only
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/session --session-only
python tests/capture.py out/phase-seven-x64/Paperly.exe out/phase-seven-evidence/large --large-note-only
```

After the automated GCC run, stage it with `cmake --install out/phase-seven-gcc-release --prefix out/phase-seven-x64`. For a manual GCC build, put the WinLibs `mingw64/bin` directory on PATH after the standalone CMake and Ninja directories and add `-D CMAKE_C_COMPILER=gcc -D CMAKE_CXX_COMPILER=g++` to the configure commands. The recovery harness expects the English Windows Save As dialog.

Run `out/phase-seven-x64/Paperly.exe` for normal capture or pass `--quick` for Quick Note. Run the staged `Install-Paperly.ps1` to install both Start menu shortcuts for the current user.

## Durable editing and recovery in the current build

- `tests/fixtures/phase_one.sql` recreates the shipped v1 schema with a small Inbox that exercises Unicode, terminal newlines, and legacy view state.
- On upgrade, `src/store/library_file.cpp` publishes a verified snapshot with a `.v1-backup`, `.v2-backup`, `.v3-backup` or `.v4-backup` suffix matching the original schema. `src/store/migration.cpp` then commits the v5 upgrade in one SQLite transaction.
- Staged v5 backups and upgraded libraries are decoded one note at a time, including Trash. The decoder checks paragraph text, view anchors, spans and block ownership before publication. Normal startup checks the schema and Inbox without scanning every note.
- Bulk loads temporarily suppress automatic font assignment and restore the previous Rich Edit input options before moving the caret. Opening, pasting and history replay use the same loader. A paste changes only the selected range in the document model.
- Notes of at least 262,144 UTF-16 units and 2,000 paragraphs default to horizontal scrolling on bulk load unless a paragraph is longer than 32,768 units. **View > Word wrap** overrides this for the current note until switching. Switching layout keeps the first visible text anchor and leaves the document unchanged.
- The capture harness saves raw latency pairs in `capture-times.csv`. The large-note run checks a 1 MiB UTF-8 document with 10,000 paragraphs, mixed scripts and tabs. It reports private memory after reopen, text load, caret placement, scrolling, save, SQLite commit and history timings. The trace records worker events at their original timestamps upon acknowledgement. Sort by elapsed time within each process for a timeline. The harness samples private memory during paste and editing at a target interval of 20 ms. Reference-device qualification remains open.
- `src/store/editor_document.cpp` maps edits to paragraph identities and stores bounded undo and redo. Revision preview, Trash, and backup recovery are available from the File and Library menus.
- The large-note test also checks a paste between unchanged paragraphs, a 4 MiB history overflow, a failed pre-edit checkpoint followed by new typing and an exact safety revision after retry. The native test verifies a maximum of 100 history groups and 4 MiB retained by undo and redo.
- Run `ctest --preset debug -R phase_one_migration` for migration, random edits, replay, version restore, Trash, and process crash tests. Run `python tests/capture.py out/debug/src/win/Paperly.exe out/phase-seven-evidence/durability --durability-only` on Windows for the Rich Edit upgrade, viewport, undo, redo, and reopen checks. See [TODO.md](TODO.md) for the remaining checks.
