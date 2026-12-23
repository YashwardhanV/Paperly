# Paperly progress

<a id="ui-u7"></a>
## UI rebuild U7 / Feedback, first run and Quick Note / 23 December 2026

**Steps 1–6 are built in `chrome=new`, each on its own branch: `ui/u7-undo`, `ui/u7-save-banner`, `ui/u7-empty-states`, `ui/u7-welcome`, `ui/u7-keyboard` and `ui/u7-quick-note`. `chrome=classic` stays the default and passed every existing suite. Deleting the old UI and releasing 0.9.0 wait for the open desktop checks of the earlier phases.**

- **Undo toasts:** a moved note, a removed notebook and a note moved to Trash come back from the toast, or with Ctrl+Z in the library. A notebook returns with its notes, order and paper. No schema change.
- **Save banner:** above the paper, with the reason, Retry and Save a copy, until the save works.
- **Empty states:** each empty place says what goes there and has one action.
- **Welcome:** three cards on one sheet, once, over an empty library only.
- **Keyboard sheet:** Ctrl+/ lists every shortcut with a search field. Settings has a Keyboard section that opens it.
- **Quick Note:** its notebook and Keep on top in the title bar; Open in Paperly and Done below. Settings chooses the notebook it opens in.
- **Fixed on the way:** the Sort button beside the Inbox heading did nothing on a click since U6. Text typed while a new paper default was being stored was lost; it now waits and is kept.

### Checks

- **Debug ([log](out/ui-u7-gcc-debug/evidence/results.log)).** `verify_x64.py --prefix ui-u7` passed, with 16 CTest suites and 100 capture cycles.
- **Release ([log](out/ui-u7-gcc-release/evidence/results.log), [rest](out/ui-u7-gcc-release/evidence/results-rest.log)).** Every check passed, but not in one run. The verifier stopped at `ui_keys.py`, which pressed Enter before the sheet had the focus. Sending Enter to the button behind the sheet on purpose gave the same result, so the test was corrected and the program was not changed. That check and all after it then ran in order and passed.
- **Budgets in Release:** palette search p95 32.2 ms, note switch p95 45.5 ms, typing to paint p95 7.6 ms (one paint of 32.7 ms), 100 capture cycles at p95 paste 57.3 ms.
- **Quick Note against U6** ([first](out/ui-u7-evidence/quick-paired/comparison-1.json) and [second](out/ui-u7-evidence/quick-paired/comparison-2.json) run, 30 starts of each in turn): ready for typing after a median of 63.8 ms against 63.8, and 68.2 against 66.8. The slowest starts were slower in both runs: p95 86.1 against 69.6, and 90.8 against 81.2, with one start at 151 ms. The p95 budget is 150 ms. The cause was not looked for.
- **Not checked:** everything under U7 in [TODO](TODO.md#ui-rebuild--plan) that needs a person at the desktop, such as Narrator, high contrast, scaling and Keep on top over other programs.

<a id="ui-u6"></a>
## UI rebuild U6 / New features / 23 December 2026

**All nine features are built in `chrome=new`: smart paste on `ui/u6-smart-paste`, Copy for AI on `ui/u6-copy-for-ai`, checklists on `ui/u6-checklists`, note links on `ui/u6-note-links`, Pin and Today on `ui/u6-pin-today`, Sort Inbox on `ui/u6-sort-inbox`, Ctrl+Tab with back and forward on `ui/u6-ctrl-tab`, Version history on `ui/u6-version-history`, and automatic backups on `ui/u6-auto-backups`. `chrome=classic` stays the default, pastes as before and passed every existing suite. The desktop checks are open.**

- **Smart paste:** headings, lists, quotes, code blocks, bold, italic and highlight. A toast offers Undo. One Ctrl+Z gives the plain text back, a second removes it. Ctrl+Shift+Alt+V pastes plain text.
- **When it formats:** a closed code fence, or two or more lines that start with a marker. Text copied from Paperly as plain text or code stays plain. Format as you type switches it off.
- **Store:** `markdown` holds both directions, and `EditorDocument::reformat` is the formatting's own undo step. The schema is unchanged.
- **Copy as Markdown** now escapes characters that would read as formatting, so a copied note pastes back the same.
- **Copy for AI:** the note as Markdown under its title as `#`, with a line that names the notebook and source. A selection gets one line naming its note instead. It is in the palette, the selection bubble and the note row menu, which also gained Copy as Markdown.
- **From a row,** both copy the last saved version. The note is not opened and nothing is written. Revision mode refuses both, so covered answers stay covered.
- **Checklists:** `[ ] ` or the slash menu makes an item, and `[x] ` a done one. A click on the box or Ctrl+Shift+Enter toggles it in one undo step; a selection toggles together. Done items are struck through in the secondary ink. Items nest like lists. Enter starts an open item.
- **Checklists in storage:** block kind `task` with `attr_json` `{"done":true}`, as planned, with no schema change. Revisions and export jobs use role 7 for an open item and 8 for a done one. A U5 build cannot open a note that has tasks.
- **Checklists elsewhere:** Markdown `- [ ]` and `- [x]` both ways, `[ ]` and `[x]` in TXT, ☐ and ☑ in EPUB, a drawn box in PDF. Classic shows tasks and ticks them by the box, but cannot make them.
- **Note links:** `[[` lists notes by title; Enter, Tab or a closing `]]` links one in a single undo step. Link to note in the slash menu, the bubble and the palette does the same, and links selected text. Ctrl+click, or Enter inside a link, opens the note. A link to a note in Trash is struck through and says where the note is.
- **Linked from:** a strip under the page names the notes that link here. F6 reaches it. It is read again after each save, and only shows when there is something to show.
- **Links in storage:** a span of kind 3 whose value is the note id, with no schema change, so renaming and moving do not touch it. The page keeps the words the link was made with.
- **Links elsewhere:** `[[Title]]` in Markdown and TXT, with the words kept when they differ. EPUB and PDF lead to the chapter when the note is in the same export. Links pasted from Paperly's own copy are links again in the same library. Classic draws links but cannot make or open them.
- **Pin:** Ctrl+Alt+P or the row menu keeps a note at the top of its notebook, with a pin and “Pinned” on its row. Pins are reordered among themselves, and stay through a save, a rename, a restart, and Trash and back. The column came with schema v6.
- **Today:** Ctrl+D, or Today in the sidebar, saves the open note and opens the day's note with the caret at the end. The first use makes the Journal notebook; Settings can choose another.
- **Ribbons:** a sidebar row that lists the notes with a ribbon, newest first.
- **Sort Inbox:** one Inbox note at a time, with “2 of 4” and what is next. 1–9 file it, P pins, Del trashes, → skips, N makes a notebook, and Ctrl+Z takes back the last step. The open note is saved first.
- **Suggested notebook:** the one with the most matches for the note's five rarest words, found on the reader thread. No schema change.
- **Ctrl+Tab:** the last 8 notes while Ctrl is held, the open one first. One press swaps between two notes. What you typed is saved first.
- **Back and forward:** Alt+← and Alt+→ through the notes opened in this session, with the caret where it was. Notes in Trash are passed over.
- **Version history:** a page with the note's versions by day, each with its time and how much longer or shorter it is than now. The chosen version shows read-only on its own paper, with added text underlined in green and removed text struck in red. F3 goes through the changes. Restore makes a new revision, and what it replaced becomes a version.
- **How it compares:** paragraphs by block id, then by text, then words. It runs on the reader thread. No schema change.
- **Automatic backups:** one checked copy of the library a day, a minute after launch, on a background-priority thread. The last 7 days and 4 earlier weeks are kept. Settings has the switch, the folder, and when the last copy was made or why it was not. The copy waits for typing, stops for Quick Note and for closing, and never leaves a half-made file under a backup's name.

### U6 exit gate

- **Round trip.** Passed for everything Markdown can hold. `ui_markdown` exports and reads back 40,000 random notes with no difference, and pastes and undoes 40,000 more. In the app, 15 blocks and 3 marks came back identical in the library. Alignment and marks inside code have no Markdown form. Tasks and links are part of the random notes, and [`ui_links.py`](tests/ui_links.py) copies and pastes links in the app.
- **Checklist state and link targets.** Passed. For checklists, `migration_test` covers save, reopen, identity and version restore, `library_test` a backup and restore, `shortcuts_test` undo and redo, and [`export_edges.py`](tests/export_edges.py) TXT and EPUB. [`export_pages.py`](tests/export_pages.py) finds the PDF boxes in all four presets; it is run by hand, not by `verify_x64.py`. For links, `library_test` covers version restore, Trash, permanent deletion, backup and restore; `shortcuts_test` undo and redo; `ui_links.py` save and reopen; and the same two export scripts all three formats.
- **Renames and moves.** Passed. `library_test` and `ui_links.py` rename and move a linked note, and backlinks are right after one save.
- **Automatic backup on 10,000 notes.** Passed, in Release. 40 keys typed during 15 copies: dispatch p95 2.1 ms and input to paint p95 8.1 ms, against 2.1 and 8.4 ms with no backup and a limit of 32 ms. The slowest paint was 13.2 ms, against 10.2. The copy of 43.7 MiB takes 2.0 s when nobody types, and it passed the checks of a restore.

### Other checks

- **Debug and Release ([Debug log](out/ui-u6-gcc-debug/evidence/results.log), [Release log](out/ui-u6-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6` passed in both, with 14 CTest suites. [`tests/ui_paste.py`](tests/ui_paste.py) covers the answer, undo, the plain cases, a long answer, Quick Note with a locked save, and classic.
- **Paste in Release:** one answer p95 7.9 ms over 20 pastes (dispatch only, not paint); 69,959 characters took 1.02 s.
- **Budgets in Release:** palette search p95 30.2 ms, note switch p95 46.0 ms, typing to paint p95 7.1 ms. Quick Note first paint had a median of 67.2 ms against 58.2 ms in classic.
- **Against U5, run in turn:** palette search, note switch and capture paste were level. Capture paste had a p95 of 86.9 ms in the verification run, but 62.6 and 60.3 ms when repeated, against 61.2 and 61.8 for U5.
- **Checklists ([Debug log](out/ui-u6-tasks-gcc-debug/evidence/results.log), [Release log](out/ui-u6-tasks-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-tasks` passed in both. [`tests/ui_tasks.py`](tests/ui_tasks.py) covers typing, the keyboard, the box, a selection, the slash menu, a restart, revision, classic, and the painted box in light and dark. In Release: palette search p95 32.4 ms, typing to paint p95 6.5 ms, 100 capture cycles at p95 paste 57.5 ms.
- **Note switch in that run** had a p95 of 90.7 ms, within the 180 ms budget but above the 50.1 ms of Copy for AI, so it was [repeated](out/ui-u6-evidence/tasks-repeat) in turn with that build. From the build folders, the typical p95 of eight runs was 51.0 ms against 45.2, higher in all eight pairs. From fresh copies of the same two programs it was 45.1 against 47.5, and lower in seven of eight pairs, though one checklist run was slow throughout (median 51.8 ms) and pulls its pooled p95 to 54.8 against 48.3. No slowdown was tied to the code, but the difference between folders was not explained. Typing was level; one paint of 343 ms came up in the checklist build and one of 82 ms in the other.
- **Spikes in the Copy for AI run.** Palette search had a p95 of 81.4 ms with one search at 1,655 ms, typing had one paint at 281 ms, and Quick Note's slowest start took 175 ms. The palette and Quick Note benchmarks were [repeated](out/ui-u6-evidence/copy-repeat) twice, in turn with the smart paste build: palette p95 was 32.5 and 33.8 ms against 32.6 and 35.0, and Quick Note medians were level. Single slow starts of 110 to 159 ms came up in both builds. The typing spike was not repeated.
- **Against Phase 8 ([paired run](out/ui-u6-evidence/paired/comparison.json), classic chrome, 30 samples each):** medians within 2.4 ms. The p95 was hotkey 9.5 against 11.3, note switch 26.5 against 20.4 and broad search 28.8 against 20.5; all are within budget. The normal-start p95 of 1,701 ms is the one-time v6 upgrade, as in U5.

- **Copy for AI ([Debug log](out/ui-u6-copy-gcc-debug/evidence/results.log), [Release log](out/ui-u6-copy-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-copy` passed in both. [`tests/ui_copy.py`](tests/ui_copy.py) covers a row, unsaved text, a selection, the bubble, an empty note and revision. In Release: note switch p95 50.1 ms, typing to paint p95 7.6 ms, 100 capture cycles at p95 paste 59.8 ms.

- **Note links ([Debug log](out/ui-u6-links-gcc-debug/evidence/results.log), [Release log](out/ui-u6-links-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-links` passed in both. `ui_links.py` covers making, opening, renaming, moving, Trash, a selection, a restart, revision, Quick Note, classic and screenshots in light and dark. In Release: palette search p95 32.3 ms, note switch p95 47.2 ms, typing to paint p95 7.1 ms, 100 capture cycles at p95 paste 56.2 ms.
- **Note switch is slightly slower.** In four [paired runs](out/ui-u6-evidence/links-repeat) against checklists the median was 43.2 to 45.9 ms against 40.9 to 42.0, higher in every pair, about 3.6 ms on average. The budget is 180 ms. The backlinks query is indexed and takes about 0.1 ms on 10,000 notes, so the rest is probably the extra read opening the library; that was not measured on its own.

- **Pin and Today ([Debug log](out/ui-u6-pin-gcc-debug/evidence/results.log), [Release log](out/ui-u6-pin-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-pin` passed in both; in Debug, `export_ui.py` was also run again after its test fix below. [`tests/ui_pin.py`](tests/ui_pin.py) covers pinning by keyboard from the list and the page, order, restart, Trash, Today, its notebook, a busy library, Quick Note, classic and screenshots in light and dark. `library_test` reads pinned lists at six page sizes. In Release: palette search p95 32.3 ms, note switch p95 48.3 ms, typing to paint p95 6.3 ms, 100 capture cycles at p95 paste 71.7 ms.
- **The paste figure is the PC, not this change.** It was 56.2 ms for note links. Three [paired runs](out/ui-u6-evidence/pin/paste) gave 71.3 to 90.3 ms for note links and 69.4 to 85.1 for this build.

- **Sort Inbox ([Debug log](out/ui-u6-sort-gcc-debug/evidence/results.log), [Release log](out/ui-u6-sort-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-sort` passed in both. In Debug, one part of `ui_sort.py` was run again after its test fix below. [`tests/ui_sort.py`](tests/ui_sort.py) covers every key, suggestions, undo, the open note with unsaved text, a new notebook, eleven notebooks, a busy library, Quick Note, classic and screenshots in light and dark. `library_test` covers the queue, the card, the suggestion and an undone move. In Release: palette search p95 32.3 ms, note switch p95 46.1 ms, typing to paint p95 6.6 ms, 100 capture cycles at p95 paste 56.0 ms.
- **On 10,000 notes** (Release, one run, 29 steps, made-up words): the suggestion arrives in 42 ms, 51 at most, off the UI thread. After a note is filed, the next one shows in 19 ms, 22 at most.
- **A fault found by its test and fixed:** trashing the note that was open behind Sort Inbox gave the keyboard to the hidden page.

- **Ctrl+Tab, back and forward ([Debug log](out/ui-u6-trail-gcc-debug/evidence/results.log), [Release log](out/ui-u6-trail-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u6-trail` passed in both, first time. [`tests/ui_trail.py`](tests/ui_trail.py) covers swapping, going further, Shift, Esc, a click, the command list, the caret, quick steps, a new note, a restart, Trash, open pages, a busy library, Quick Note, classic and screenshots in light and dark. `commands_test` covers the trail itself, and `library_test` the titles it reads. In Release: palette search p95 32.8 ms, note switch p95 47.8 ms, typing to paint p95 6.0 ms, 100 capture cycles at p95 paste 55.3 ms.
- **The list on 10,000 notes** (Release, 30 openings) takes 2.8 ms, p95 6.0 ms. One opening took 99 ms, and one in Debug 119 ms. Neither came back in 60 more, all under 5 ms; the cause was not found.
- **A fault found by its test and fixed:** Alt+← from a new, unsaved note saved the note but lost the way forward to it.

- **Version history ([Debug log](out/ui-u6-versions-gcc-debug/evidence/results.log), [Release log](out/ui-u6-versions-gcc-release/evidence/results.log)).** Every step of `verify_x64.py` passed in both, with 15 CTest suites; `ui_versions.py` passed in Debug after its test fix below. The steps were started by a separate runner that ran the untimed ones four at a time and the Release timings alone, not by the script itself. [`tests/ui_versions.py`](tests/ui_versions.py) covers days and sizes, changes, F3, keys that must not reach the note, restore and back, a pruned version, a busy library with Retry, a small window, Quick Note, classic, and screenshots in light and dark. In Release: palette search p95 33.6 ms, note switch p95 48.7 ms, typing to paint p95 6.3 ms, 100 capture cycles at p95 paste 55.3 ms.
- **The comparison itself:** `ui_compare` rebuilds both texts from 20,000 random pairs of notes with no difference. Two comparisons of 20,000 paragraphs and one long paragraph took 0.9 s together in Debug. How long the page takes to show a very large note was not measured.

- **Automatic backups ([Debug log](out/ui-u6-backups-gcc-debug/evidence/results.log), [Release log](out/ui-u6-backups-gcc-release/evidence/results.log)).** Every step of `verify_x64.py` passed in both, with 16 CTest suites, started by the same separate runner; `ui_pin.py` passed in Debug after its test fix below. [`tests/ui_backup.py`](tests/ui_backup.py) covers the day's copy, the switch, a restart, a new day, a missing folder and its toast, a folder name in Hindi, typing and Quick Note during a copy, closing half-way, classic, and screenshots in light, dark and a small window. `ui_autobackup` keeps copies through a simulated year, stops a copy at every step, saves during a copy, and restores it. In Release: palette search p95 27.6 ms, note switch p95 55.6 ms, typing to paint p95 7.2 ms, 100 capture cycles at p95 paste 57.9 ms.

### Runs that did not count

- The full Debug run for automatic backups failed in `ui_pin.py`, with typed text missing. It is the same test race as in `ui_versions.py`: a sent command overtook keys still in the queue. The build from before this feature failed the same way, 5 of 10 times under load. The test now waits for its typing and passed 15 of 15 in Debug and 5 of 5 in Release.
- The first latency run for automatic backups caught only 6 keys during its one copy, too few for a p95. The test now goes through as many copies as 40 keys take.
- The first Debug run for Version history failed in `ui_versions.py`, with a typed space missing. The test sent its command past keys still in the queue. With the command queued like real input, 247 tries lost nothing. The test now waits for its typing, and passed 3 of 3 on each build.
- The first Release run for Sort Inbox stopped in `ui_sort.py`. The test typed before the notebook list's filter had the focus, so Enter took the first notebook. The test now waits for the filter; it passed 3 of 3 on each build, and the full Release run was repeated.
- The first Release run for Pin and Today stopped in `export_ui.py`. A sheet is shown an instant before it blocks the one below, and the test looked in between. The app takes no input in that instant. The test now waits, and the full Release run was repeated.

- The first Release run for note links stopped in `ui_copy.py`. A list refresh came 72 ms after a save, not the usual 10, and moved the selection off the row the test was about to open. The app keeps the row while the list has focus, which the private station cannot give it, so the test now waits for the refresh. That run also had one note switch of 600 ms. Neither delay came back in 16 repeats and 120 switches, and their cause was not found.

- The first full Debug run stopped in `motion_ui.py`: the overlay's first frame took longer than 200 ms. The cause was not found. It passed 3 of 3 repeats on this build and on U5's, and in both later runs. The limit is unchanged.
- The first Release run passed without optimisation. Its folder was left from an earlier build with another spelling of the compiler path, so CMake reset its cache and dropped `CMAKE_BUILD_TYPE`. Slower palette and note-switch times gave it away. The folder was deleted and Release was run again; the figures above are from that run. `verify_x64.py` does not yet check for this.

### Not yet checked

- An answer copied from Claude or ChatGPT. The tests use text written in that form.
- Copy for AI pasted into Claude or ChatGPT, the row menu opened by hand, and the bubble in dark.
- Narrator on a checklist. The box is painted, so its state is spoken only when it changes.
- Checklist boxes in high contrast on a real desktop (`surface_test` checks the pixels), and in EPUB readers.
- Narrator on a pinned row, Today and Ribbons, and those rows in high contrast on a real desktop.
- The notebook menu in Settings by mouse, and AltGr+P on a keyboard where it types a letter. The code for it has no test, because that needs another keyboard layout.
- A daily backup in normal use: tests shorten the minute, and the hourly look, midnight and a real OneDrive folder were not tried. Picking a folder in the Windows dialog was tested only up to Cancel.
- Narrator on the backup settings and the toast, and both in high contrast on a real desktop.
- Narrator going through Version history, that page in high contrast on a real desktop, and its list and buttons by mouse.
- Ctrl+Tab on a real keyboard, Narrator reading its rows, and the list in high contrast on a real desktop.
- Narrator going through Sort Inbox, that page in high contrast on a real desktop, and its cards and the Sort button by mouse.
- Narrator on the `[[` list, a link and “Linked from”; links in high contrast on a real desktop and in EPUB readers.
- How the toast looks in light, dark and high contrast, and Narrator reading it.
- 150 % and 200 % scaling.

<a id="ui-u5"></a>
## UI rebuild U5 / Study and spaced review / 22 December 2026

**Built on `ui/u5-study-review`. `chrome=new` gains a Study panel, revision on the page with covered answers, and Review across all notebooks. The library moves to schema v6 in both chromes. `chrome=classic` stays the default, keeps its Revision mode dialog and passed every existing suite. The desktop checks are open.**

- **Schema v6:** review state on `anchors` with a stable `review_key`, `revisions.review`, `notes.pinned_utc` and the link index for U6. The upgrade publishes a verified `.v5-backup` first. Paperly 0.8.0 refuses the upgraded library.
- **New modules:**
  - `schedule` in the store: the intervals, the due list and reading one answer.
  - `study_view`: Outline, Ribbons and Questions, the card for marks that need placement, and the question card in revision.
  - `slips`: opaque windows over the answers, placed before each editor paint, and the revision bar.
  - `review_view`: the Review page, in rounds of 30.
- **Grades** go through their own queue in `Worker`. Grades given just before closing are written; a grade that fails brings its question back.
- **Sidebar:** a Review row with the number of questions due.

### U5 exit gate

- **Migration.** `migration_test` upgrades v1–v5 libraries to v6, checks `.v5-backup` and an interrupted upgrade, and refuses a newer schema. [`release_upgrade.py`](tests/release_upgrade.py) did the same with the 0.8.0 executable: v1 with 10,004 notes to v6, and both builds refused v7.
- **Review state.** `migration_test` covers question edits, detach, reattach, undo, version restore, Trash and restore. Deleting a question removes its review state, and exports are unchanged.
- **Answers stay covered.** [`tests/ui_study.py`](tests/ui_study.py) `covers` paints 40 answers in one colour and looks for that colour in 432 frames, at rest and while scrolling, in four window sizes, zoomed, light and dark. It found none before Reveal. With the covering switched off, the same test failed on its first scroll.
- **200 questions.** `session` finds no answer in any Review window before Reveal. In Release: Reveal p95 12.5 ms, next question p95 6.8 ms, then typing to paint p95 9.2 ms. Private working set was 8.7 MiB at the start, 12.6 at its peak and 9.6 at the end.

### Other checks

- **Debug and Release ([Debug log](out/ui-u5-gcc-debug/evidence/results.log), [Release log](out/ui-u5-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u5` passed in both, with 13 CTest suites. [Screens](out/ui-u5-gcc-release/evidence/ui-study/screens/screens).
- **Budgets in Release:** palette search p95 33.6 ms, note switch p95 44.4 ms, typing to paint p95 6.9 ms, 100 capture cycles at p95 paste 57.2 ms. Quick Note first paint had a median of 59.4 ms against 51.7 ms in classic. The slowest of its 12 starts took about 250 ms in both.
- **Against Phase 8 ([paired run](out/ui-u5-evidence/paired/comparison.json), classic chrome, 30 samples each):** medians within 1 ms; p95 was hotkey 8.3 against 9.1, note switch 20.9 against 19.6 and broad search 20.8 against 38.1.
- **The upgrade takes time once.** The first start on a v5 library with 10,000 notes took about 1.6 s. Those two starts are why the paired run's normal-start p95 reads 1,629 ms. The other 28 had a p95 of 76.0 ms.

### Bugs found by the new journeys

- Notifications from the page counted as commands and ended revision at once.
- Moving off the Review row with the arrow keys used a row that had been freed and could jump back to the old place.
- When the save before Review failed, Review hid the page that shows the error and Retry. Found by reading the code; `failures` now covers it.

### Not yet checked

- **Narrator during revision.** Focus stays out of the page, but scan mode may still read covered text from Rich Edit. This is the main open risk.
- Narrator in the Study panel and Review.
- High contrast, and 150 % and 200 % scaling.
- The change of day at midnight while Paperly is open.

<a id="ui-u4"></a>
## UI rebuild U4 / Sheets instead of dialogs, and Settings / 22 December 2026

**Built on `ui/u4-sheets-settings`. In `chrome=new`, sheets and popovers replace the dialogs and message boxes, except Revision mode (U5) and Version preview (U6). `chrome=classic` stays the default, keeps its dialogs and passed every existing suite. The desktop checks are open.**

- **New modules:**
  - `Sheet`: the panel, scrim, focus trap and message loop, with confirm and prompt sheets. A sheet opened from another sheet blocks that one.
  - `popovers`: Move to…, Custom font… and Note info.
  - `export_sheet`: scope, chapter order, format cards, options and a live preview. `export.cpp` keeps the classic dialogs; both use the same job functions and helpers.
  - `settings_view` and `preferences`: the Settings page, and one place for the `[Editor]` keys.
- **Library:** F2 renames in the row. The sidebar has a new-notebook row, inline notebook names and a Settings row. A note can be dragged onto a notebook.
- **Store:** `LibraryChange::defaults` gives a new notebook its paper, and `noteFacts` reads the dates and version count for Note info. The schema is unchanged.
- **Quick Note:** its hotkey cancels an open sheet and closes Settings.

### U4 exit gate

- **Export.** `tests/export_ui.py` has a `sheet` journey beside the classic one. It checks exact TXT bytes, LF, the real Save As picker, a sharing violation followed by Try again, Cancel, reordering by keyboard, and that the saved EPUB and PDF equal the previewed render.
- **Keyboard and focus.** [`tests/ui_sheets.py`](tests/ui_sheets.py) finishes the question, info, font, move, confirm, rename, new-notebook and Export sheets and changes Settings with posted keys. It checks that Tab stays inside Note info and that focus returns to the page. Settings are read back after a restart.
- **Dark mode.** The `screens` run reads the panel and field pixels of seven sheets in both themes and finds no open dialog box ([screens](out/ui-u4-evidence/screens)). The Study panel's classic controls stay light until U5.
- **`Paperly.rc`.** Not met; moved to U7, because classic still uses the dialogs.

### Other checks

- **Debug and Release ([Debug log](out/ui-u4-gcc-debug/evidence/results.log), [Release log](out/ui-u4-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u4` passed in both, with 12 CTest suites. The Quick Note check was added afterwards; the sheets journey was run again in both builds.
- **Budgets in Release:** palette search p95 32.7 ms, note switch p95 43.1 ms, typing to paint p95 6.0 ms, 100 capture cycles at p95 paste 54.7 ms. Quick Note first paint had a median of 56.4 ms against 48.5 ms in classic, a gap like U3's.
- **Against Phase 8 ([paired run](out/ui-u4-evidence/paired/comparison.json), classic chrome, 30 samples each):** no regression beyond noise. Start p95 was 75.3 ms against 83.6, hotkey 7.6 against 8.1, note switch 20.4 against 29.7 and broad search 20.7 against 20.4.
- **Handles ([cycles](out/ui-u4-evidence/sheet-cycles/sheet-cycles.json)).** Six sheets and Settings were opened 20 times. GDI objects stayed at 149 and USER objects at 188 from round 5 to round 20; private commit went from 11.4 to 10.8 MiB. Switching a one-note preview to PDF took a median of 554 ms, including the 300 ms wait.

### Bugs found by the new journeys

- Enter on a choice pressed the choice instead of the default button.
- Cancelling a copy part way left an export job that could not render.
- A sheet over Export enabled the window underneath when it closed.
- Settings kept its light brushes after a change to dark.

### Not yet checked

- Narrator speaking the sheets, Settings, inline names and the chapter list.
- High contrast, and 150 % and 200 % scaling.
- Dragging a note to a notebook and a chapter in Export with a real pointer. The journeys use the keyboard and command paths.
- The fade under Full motion, and a large notebook's live preview.
- Backup and Restore from Settings. They run the existing commands; only the Restore question is new.

<a id="ui-u3"></a>
## UI rebuild U3 / Editor chrome and easier writing / 20 December 2026

**Built in the same tree as U1 and U2 and committed with them on `ui/u1-titlebar-palette`. `chrome=new` gains a format toolbar, paper styles, format as you type, a slash menu, a selection bubble, code block and margin chips, quiet saving and a toolbar that hides while you type. `chrome=classic` stays the default and passed every existing suite.**

- **New modules:**
  - `ToolStrip`: a native Toolbar painted through Canvas. Windows keeps hit testing, tooltips, focus and the button names and checked states Narrator reads.
  - `FormatBar`: the toolbar row. It follows the selection, moves low-use buttons into ⋯ when narrow, and fades.
  - `Bubble` and `SlashMenu`: non-activating popups. Rich Edit keeps keyboard focus; the window routes their keys.
  - `shortcuts.cpp` in the store: typed shortcuts, the code language label and Copy as Markdown, all pure functions.
- **Model:** `EditorDocument::convert` applies a shortcut as one undo step. Undo restores the typed characters with the paragraph's style, spans and annotations; redo applies it again. `settle` gives the paragraph after a heading a plain style inside the same step.
- **Toolbar:** paragraph style, Bold, Italic, Highlight, List, Quote, Code, list depth, alignment, Ribbon, Question and the paper menu. It is made on a 1 ms timer after the editor takes input, so the first paint never waits for it.
- **Format as you type:** `# `, `## `, `### `, `- `, `* ` and `> ` at the start of a plain paragraph; `**bold**`, `_italic_` and `==highlight==`; ```` ``` ```` and Enter for code. Never in code, while composing, or with the setting off.
- **Slash menu:** Heading 1–3, List, Quote, Code, Ribbon, Question and Today's date, filtered as you type.
- **Selection bubble:** Bold, Italic, Highlight, Ribbon, Ask a question and Copy as Markdown, after a mouse selection or with Ctrl+.
- **Chips:** code blocks get a language label and Copy (CF_UNICODETEXT with CRLF). Ribbons and questions are 28 DIP owner-drawn chips named for Narrator.
- **Quiet saving:** the footer says “Saved”; “Saving…” appears only after 400 ms, and neither is announced.

### U3 exit gate

- **One-step undo.** `ui_shortcuts` converts all six block prefixes, the three inline marks, the code fence and the slash cuts. One undo restores the typed characters and redo reapplies, with neighbouring spans and annotations moving and returning. The [journey](out/ui-u3-gcc-release/evidence/ui-editor/ui-editor-journey-benchmark.json) repeats this in the window and checks the saved blocks and spans.
- **Composition.** The journey sends the composition messages with `# ` and `/`: nothing converts, no slash menu opens, and a save during composition writes nothing new. Typing with the real Hindi Phonetic keyboard was then checked by hand.
- **Code, focus and Esc.** Nothing converts in a code block, and neither the slash menu nor the bubble opens there. Focus stays in the editor with the slash menu and the bubble open, including a click on a bubble button. Esc closes both, and Esc on the slash menu leaves a literal `/`. Moving the caret away closes the slash menu; typing closes the bubble.
- **Typing budget.** In Release on a 64 KiB note, typing dispatch p95 was 2.05 ms with the toolbar shown and 1.35 ms with it hidden. From input to the editor's paint, p95 was 5.99 ms and 4.33 ms. The budget is 32 ms ([samples](out/ui-u3-gcc-release/evidence/ui-editor/benchmark/typing.csv)). The private desktop cannot time presentation, as with `tests/capture.py`.
- **History limits.** After 201 shortcuts with typing between them, undo holds exactly 100 groups and stays under 4 MiB. A shortcut after a 3 MiB paste still undoes in one step. `surface_test` and `migration_test` pass unchanged.

### Other checks

- **Debug and Release ([Debug log](out/ui-u3-gcc-debug/evidence/results.log), [Release log](out/ui-u3-gcc-release/evidence/results.log)).** `verify_x64.py --prefix ui-u3` passed in both: the 11 CTest suites, the export journeys, the classic library journey, motion, the U0–U3 journeys and all seven capture modes. Release kept the earlier budgets: palette search p95 33.2 ms, note switch p95 48.0 ms, classic indexed search p95 13.7 ms and 100 capture cycles at p95 paste 57.2 ms. Quick Note first paint had a median of 58.8 ms in `chrome=new` against 51.0 ms in classic, the same gap as U2: the toolbar arrives after the first paint.
- **Commands.** Fifteen new commands (300–314), each findable in the palette. Ctrl+. is the only new key. The classic menus and accelerators still match Phase 8.
- **Screens.** [Captures](out/ui-u3-evidence/dev/screens/screens) of the page, the bubble and the slash menu in light and dark, Study paper, a narrow window with ⋯, and Quick Note. They found three bugs, all fixed: labelled toolbar buttons had no width, the code chip sat under the editor, and list bullets kept the previous theme's background.

### Decisions and deviations

- **Paper presets** use the existing appearance token. Notebook is Segoe Print, ruled, with a cursive title; Clean is Segoe UI with no rules; Study is Segoe Print, ruled, with print titles, a 96 DIP margin and a margin rule; Night is ruled Segoe UI on the dark theme. Leaving Night returns the theme to Follow system. Anything else, including the default, reads “Aa Paper”. In ⋯ › View the paper menu replaces the typeface, title and ruling toggles; the palette keeps them.
- **Code language.** The language typed after ```` ``` ```` is not stored, because `attr_json` is not read or written yet. The chip detects 12 languages from strong signs, or reads “Code”.
- **Enter after a heading** starts a plain paragraph. Classic keeps the heading.
- **Chips on demand.** A code chip shows on the block with the caret and the block under the pointer, so it never covers other code. “Copy code block” in the palette is the keyboard path.
- **Quick Note** keeps its toolbar in the page header, without Ribbon and Question.
- **Hide while typing** waits for 2 s of typing; a pause over 1.5 s starts again. The row keeps its space so the page never moves. Alt brings it back without opening the palette, and so does a pointer move.
- **Settings** until U4: ⋯ › View has Show format toolbar, Hide toolbar while typing and Format as you type (`toolbar`, `hideToolbar` and `autoformat` in `writing.ini`).
- **Deferred to U6:** Checklist (`[ ] ` and the slash menu), Link in the bubble and Link to note.
- **Shared fix:** `Surface::project` now formats each style run's last paragraph mark. Classic suites passed again with it.
- **Tests:** chrome=new journeys wait for “Saved” instead of “Saved to Inbox”. `ui_commands` ranks “Paper: Night” before the Dark theme's keyword for “night”.

### Desktop checks

Done by hand on the interactive desktop on 20 December 2026, which closes U3. No automated evidence files were recorded for them:

- Typing with the Hindi Phonetic keyboard.
- Narrator speaking the toolbar, the slash menu and the bubble.
- High contrast on the toolbar, chips and popups.
- 150 % and 200 % scaling, and a real drag selection and pointer move.


<a id="ui-u1"></a><a id="ui-u2"></a>
## UI rebuild U1 and U2 / Title bar, palette, sidebar and note list / 20 December 2026

**Branch `ui/u1-titlebar-palette`, committed together with U3. `chrome=new` has no menu bar, a custom title bar, the Ctrl+K palette, an in-note find bar, a sidebar and a rich note list. `chrome=classic` stays the default and passed every existing suite.**

U2 is in the same tree as U1 because both rewrite the same parts of `main.cpp`. The plan asks for one branch per phase; splitting is still possible at commit time.

- **New modules:**
  - `Reader`: a reader thread and generation check for the palette.
  - `Palette`: a popup with a native EDIT and an owner-data ListView. It shows Notes, Commands and Notebooks.
  - `FindBar`: replaces `FindTextW` in `chrome=new`.
  - `Toast`: Undo after moving a note to Trash.
  - `LibraryView`: the sidebar and the note list, both owner-data ListViews with custom draw.
  - `ui.cpp`: chrome fonts, friendly dates and the canvas buttons.
- **Store:**
  - `browse()` can return row details: a 140-unit snippet after the title, the newest checkpoint time, and ribbon and question counts. It can also return per-notebook counts.
  - `Store::purge` deletes a trashed note forever.
  - Notes in a notebook keep their manual order. Inbox, Recent and Trash list by activity.
- **Model:** `Panels` stays the library model in `chrome=new`. The reader thread, the keyset cursors and the generation check are unchanged; `LibraryView` only draws them.

### U1 exit gate

- **Commands.** Two checks cover this:
  - [ui_commands](out/ui-u1-evidence/release-verify.log) walks the `Commands` table. Every command that is not contextual is found first by its own title, and contextual row commands stay hidden.
  - [The journey](out/ui-u1-evidence/release/ui-palette-journey-benchmark-quick.json) walks every command the palette offers. That is 83, each found by its title. It then runs “Theme: dark” and “Theme: light” from the palette and reads the paper pixels.
- **Search.** Search was benchmarked on the 10,000-note library in [Release](out/ui-u1-evidence/release/benchmark/palette-times.csv):
  - Palette search to the first results: p95 32.5 ms by the wall clock, against 200 ms. From request to applied, by the app's own trace, p95 was 21.1 ms.
  - Stale results applied: zero, checked from the request and result serials during rapid query replacement.
- **Window.** The journey checks hit testing: `HTCAPTION`, `HTCLOSE`, `HTMAXBUTTON`, `HTMINBUTTON` and `HTTOP`, also when maximised. A press and release on the maximise button maximises and then restores the window. Alt alone opens the palette in command mode.
- **Narrator.** The palette's query reads as editable text named “Search notes, notebooks and commands”, and its results read as a list named “Results”, through MSAA. The result count is announced through `Uia::announce`.

### U2 exit gate

All figures are from the [10,000-note Release benchmark](out/ui-u2-evidence/release/ui-library-journey-benchmark.json).

- **Note switch.** Enter on a row to an editable 64 KiB note took p95 54.1 ms, against 180 ms ([samples](out/ui-u2-evidence/release/benchmark/library-switch.csv)).
- **Scrolling 10,000 rows:**
  - Dispatch p95 was 6.9 ms, and `WM_CHAR` dispatch into the open note with every row loaded was p95 4.9 ms, both against 32 ms.
  - Private commit grew 2.15 MiB, against < 5 MiB. Private working set at the end was 12.1 MiB.
  - Back at the top, the trimmed snippets were read in again.
- **Keyboard only.** By keyboard alone, the journey reaches, opens, renames (both the open note and another one), moves, reorders, trashes, undoes, restores and deletes forever. Pin is deferred, as described below.
- **Narrator row.** The accessible name of a row is “Collections Framework, Java Notes, today 13:22, 1 ribbon, 2 questions, open”. Narrator reads this name. The time follows the user's locale. Sidebar rows read, for example, “Java Notes, notebook, 3 notes”.

### Fixes found by the Release benchmark

- **Snippet capacity.** The first U2 Release run grew private commit by 47.9 MiB while scrolling, and ended at 56.6 MiB private working set.
  - Cause: each snippet appended a whole 2 KiB block and then called `resize()`. Rows are moved into the list, so every one of 10,000 rows kept a ~4 KiB buffer.
  - Fix: `details()` now copies only the units it keeps. `library_test` checks the capacity.
- **Hidden listbox.** `chrome=new` no longer fills the hidden classic results listbox. The selection lives in `Panels`. The scroll dispatch median fell from 3 ms to 0.08 ms.
- **Row growth.** The loaded rows grow no further than the place's known note count.
- **Snippet window.** Only rows within 300 of the view keep a snippet. When the user scrolls back, `Panels::refill` reads a page of snippets again through the same reader as paging. Titles, dates and counts, which Narrator reads, stay on every row.
- **Quick Note.** The library view, the palette and the reader thread are now created only when first needed. Quick Note first paint in Release was 49 ms in classic and 80 ms in `chrome=new` ([before](out/ui-u1-evidence/quick-eager-release/ui-palette-quick.json)). It is now 59.0 ms against 50.0 ms in the full Release run ([after](out/ui-u1-evidence/release/ui-palette-journey-benchmark-quick.json)). A quieter run gave 55.8 ms against 49.5 ms ([isolated](out/ui-u1-evidence/quick-lazy-release/ui-palette-quick.json)). The remaining 6–9 ms has not been broken down yet.

### Other checks

- **Classic, Release ([log](out/ui-u1-evidence/release-verify.log)).** With `chrome=classic` everything passed:
  - all 10 CTest suites;
  - export UI and export edge cases;
  - the library journey and 10,000-note benchmark: indexed search p95 13.9 ms, switch p95 20.4 ms;
  - motion;
  - capture: surface, session, durability, hotkey, recovery and large note;
  - 100 cycles, at p95 paste 56.7 ms and first commit 64.4 ms.
- **Classic, Debug ([log](out/ui-u1-evidence/classic-debug.log)).** The same suites passed in Debug before the memory fixes. CTest and both new journeys were rerun in Debug after them.
- **Flag journey.** `ui_foundations.py` now expects no menu bar in `chrome=new` and still reads the U0 pixels for both chromes.
- **Screens ([folder](out/ui-u1-evidence/screens)).** Captures of the full, rail and drawer layouts, the palette (empty, notes and commands) and the find bar, in light and dark.
- **Colours.** There are no `RGB()` literals outside `theme.cpp`. Scrollbars follow dark mode.
- **verify_x64.py** now runs `ui_foundations`, `ui_palette` and `ui_library`, with the benchmarks in Release.

### Deviations from the plan

- **Title bar.**
  - The title bar is painted opaque `mica`. `DwmExtendFrameIntoClientArea` and the Mica backdrop are not used.
  - Ctrl+N stays Quick Note, so New note is Ctrl+Shift+N.
  - The search pill is hidden in Quick Note, and there the palette opens in command mode only.
- **Palette.** It shows one row per note, plus “+N more matches”, rather than one row per matching block.
- **Classic code kept.** For `chrome=classic`, the classic `FindTextW`, the menu bar code and the `Panels` controls stay. The plan's “Remove” lists wait until classic retires.
- **Deferred:**
  - Sidebar rows: Today, Ribbons, Review and Settings move to U4–U6.
  - Pin and the Pinned group move to U6. Copy as Markdown arrived in U3 for a selection or a whole note; the row menu entry waits for U6.
  - Drag to reorder and drag onto a notebook. The keyboard equivalents work.
- **Smaller changes:**
  - The edited date is the newest revision checkpoint.
  - Restore from the Trash row skips the classic confirmation.

### Not yet checked

These need the interactive desktop:

- Narrator speech: the palette count announcement and the row and sidebar names as spoken.
- High contrast in `chrome=new`: system colours and the focus rectangle on every row.
- The Snap Layouts flyout, Aero Snap, Alt+Space and dragging between monitors at different DPI.
- 150 % and 200 % scaling.
- Pin, from the U2 keyboard gate, until Pin lands.


<a id="ui-u0"></a>
## UI rebuild U0 / Foundations / 20 December 2026

**Branch `ui/u0-foundations`. Nothing visible changes with the default `chrome=classic`.**

- **New modules:**
  - `Theme`: light, dark and high-contrast tokens, plus the Phase 8 colours for classic. Every colour now comes from `theme.cpp`.
  - `Commands`: one table. The classic menus and accelerators are generated from it with unchanged ids.
  - `Canvas`: GDI+ with a GDI fallback.
  - 40 stroke icons.
  - `Uia`: name, role, state and `announce()`.
- **Flag:** `[Editor] chrome=new|classic` in `writing.ini`.
- **Deferred:** `Popup` moves to U1 and `Sheet` to U4, as agreed in the plan.
- **Toolchain:** the evidence is GCC 16.2 x64. MSVC was not available on this host.

### Exit gate

- **Contrast ([ui_theme](out/ui-u0-evidence/ui_theme.txt)).** Every text and background pair passes in light and dark.
  - Light text pairs measure at least 4.66:1. The lowest are ribbon on surface at 4.66 and success on surface at 4.69. Dark text pairs measure at least 6.07:1.
  - Focus rings measure at least 5.50:1. Ribbon and success marks on mica measure 4.22 and 4.25, against 3:1. Ribbon and success text is used only on surface and paper.
  - High contrast takes system colours, and classic equals the Phase 8 literals.
- **Renderer ([ADR 0001](docs/adr/0001-chrome-renderer.md)).** GDI+ is chosen, with GDI as the fallback.
  - The record lists private working set, private commit, startup, first paint, Quick Note and frame time for GDI, GDI+, Direct2D and Direct2D software. Phase 8 and classic are the baselines, from [two interleaved runs](out/ui-u0-evidence/renderer/renderer-spike.json).
  - Against Phase 8, GDI+ adds 0.41 MiB private working set and 0.54 MiB private commit. Its first chrome paint takes 6.1 ms and a frame takes 1.10 ms.
  - Hardware Direct2D adds 4.85 MiB and 6.36 MiB, and delays the first character by 52 ms.
- **Menus ([ui_commands](out/ui-u0-evidence/ui_commands.txt)).** The test walks the built menu handles recursively. All 84 menu commands in 11 menus are in `Commands`, and each sits in the menu it names. Labels, order, separators and initial states match a Phase 8 snapshot copied from the original `createControls()`, and so do all 32 accelerators.
- **Classic suites ([Debug results](out/ui-u0-evidence/verify-debug-results.log)).** `verify_x64.py --prefix ui-u0` passed the whole Debug half with `chrome=classic`:
  - all 10 CTest suites;
  - export UI and export edge cases;
  - the library journey;
  - motion;
  - capture: surface, session, durability, hotkey, recovery, large note, and 100 cycles at 49.6 ms p95 paste and 57.1 ms p95 first commit.
- **Release half not run.** Claude Code stopped the run while it was compiling the Release build, because the system was critically low on memory. Rerun `python tests/verify_x64.py --prefix ui-u0` before calling U0 done.

### Other checks

- **Flag journey ([ui_foundations.py](out/ui-u0-evidence/foundations/ui-foundations.json)).** It ran on a separate desktop of the interactive window station, using `PrintWindow`, and read real pixels.
  - Classic chrome and paper: light #F0EEE7 / #FAF8F1, dark #191A18 / #20211F.
  - `chrome=new`: light #ECEAE2 / #FFFDF7, dark #1B1C1A / #232422.
  - Both follow View → Light, Dark and Follow system, and a `WM_SETTINGCHANGE` broadcast.
  - The shipped Phase 8 app [gives the same classic pixels](out/ui-u0-evidence/foundations-phase8/ui-foundations.json).
- **Imports.** The U0 Release executable [imports the same DLLs](out/ui-u0-evidence/imports-u0.txt) as the [shipped Phase 8 build](out/ui-u0-evidence/imports-phase8.txt). UIAutomationCore and oleaut32 load only when a screen reader may be listening, and GDI+ only on the first chrome frame.
- **Canvas ([ui_canvas](out/ui-u0-evidence/ui_canvas.txt)).** GDI and GDI+ each drew 1,000 frames with flat GDI and USER object counts. A failed GDI+ frame was redrawn at once with GDI. GDI+ unloads and starts again, and all 40 icons parse inside the 24-unit grid.
- **Accessibility ([ui_accessibility](out/ui-u0-evidence/ui_accessibility.txt)).** Name, role and state set through Dynamic Annotation read back through `AccessibleObjectFromWindow`, and can be cleared. With no UIA client listening, `announce()` falls back to the Phase 8 name-change event.

### Not yet checked

- `chrome=new` at 150 % and 200 % scaling and in live high contrast. These need the interactive desktop.
- Narrator reading of the probe and of UIA announcements.
- The Release verification half.


## Phase 8 / Paperly 0.8.0 / 18 December 2026

**Unsigned internal candidate.** [Windows x64 Setup](out/phase-eight-x64/Paperly-0.8.0-x64-Setup.exe) is 22,029,810 bytes. The [portable archive](out/phase-eight-x64/Paperly-0.8.0-x64.zip) is 23,358,382 bytes. The [SHA-256 manifest](out/phase-eight-x64/SHA256SUMS.txt) covers both packages and all 143 staged files. Editor SHA-256 is 28D2F40E3E0201C1312C9795FC9C6941275797DF8F0F210A75CD2568E658D29A.

### Installed build evidence

- All [six native suites](out/p8-native.log) passed in Release. GCC still reports the vendored SQLite strlen warning. Schema stays at v5. The restore picker includes .v4-backup.
- [Package run](out/phase-eight-verified.log) verified the ZIP, hashes, installed files, both shortcut targets and arguments, Phase 6 upgrade, uninstall, preferences preservation, reinstall and restore into an empty test profile. The installed editor created the backup and reopened the restored library. All rows matched across 2 notebooks, 10,000 notes, 32,042 blocks and 100 annotations, including ordering. The test redirected shortcuts and suppressed registration. See the [setup logs](out/phase-eight-verified/).
- [Legacy run](out/phase-eight-verified/legacy.log) blocked snapshot publication, verified preservation of v1, then migrated 10,004 notes and checked the backup. Phase 6 and 0.8.0 rejected a synthetic v6 without changing its notes or version.
- Capture, reopen, undo, redo, library navigation and TXT, PDF and EPUB passed. An [earlier run](out/phase-eight-check.log) observed the export directory immediately after window destruction. Export::close removes files afterward. The rerun waited up to five seconds for an empty workspace.

### Local benchmark / unsigned installed 0.8.0

[30 warm capture, close and reopen cycles](out/phase-eight-verified/warm.log) measured p95 paste at 60.3 ms and first acknowledged commit at 66.7 ms. Over 30 seconds idle on a 64 KiB note the harness reported 0.000% of one core, 3.33 MiB private working set and 4.04 MiB private commit. [Trace](out/phase-eight-verified/warm/capture-trace.csv). Windows 11 build 26300, i7-8750H, 8 GB, UHD 630, private desktop, executable on E and synthetic profile on C. Phase 7 endurance jobs were running. These local samples do not qualify physical input latency or the signed release.

**Remaining decision.** No publisher certificate was available in the local personal stores. Keep release on hold for [Phase 7 qualification](TODO.md), [signed install, clean offline account and independent user checks](packaging/CHECKLIST.md). Publication is separate.

<a id="phase-seven"></a>
## Paperly · Phase Seven · 17 December 2026

**Decision.** The [x64 candidate](out/phase-seven-x64/Paperly.exe) passed the bounded Windows suite. Keep Phase 7 open until the [timed checks](out/phase-seven-lab/endurance.md) and physical reference runs are reviewed. Phase 8 installer development and upgrade preparation can overlap. Final release qualification depends on this gate.

The [portable ZIP](out/Paperly-Phase-7-x64.zip) is 23,357,042 bytes. SHA-256 is `9158ECC1B58E13374F0662351422DF47B60F7B9EEF7649CECFDB73C0B7FEC385`. The unsigned editor SHA-256 is `2B5D461C0233DB83E7A70BFC1962814BD5F2FF3AE278BBBBD32A5DAAD2E7C215`. [Verification](out/phase-seven-install-check/verification.txt) covered 142 staged and extracted files, the runtime after two temporary installations and both shortcuts. The app remains on schema v5.

### Host and method

The [profile](out/phase-seven-lab/candidate/profile.json) records Windows 11 Home build 26300, Intel i7-8750H with 12 logical processors, 8 GB installed, 7.88 GiB usable, Intel UHD 630 driver 24.20.100.6223, 1920 × 1080 reported at 59 Hz, 96 DPI, HP Recommended power and Defender running. The test profiles were on the C drive SSD. The executable and original traces were on the E drive HDD. These tests used a private desktop. The specified Claude, ChatGPT and Chrome combination was absent. Profile files include dependency hashes, available memory and background load. The original Phase 6 rerun has only a starting host snapshot. Some short runs overlapped other tests.

GCC 16.2 x64 [Debug](out/phase-seven-gcc-debug/Testing/Temporary/LastTest.log) and [Release](out/phase-seven-gcc-release/Testing/Temporary/LastTest.log) passed all six native suites, including crash recovery, search, Unicode and the native accessible name. The [installed test logs](out/phase-seven-lab/candidate/) cover library changes, conflict recovery, denied writes, Retry, quick capture, reopen, composition messages, animation interruptions, all formats and edge cases. Release retained the known vendored SQLite compiler warning.

### Responsiveness

[Raw comparison and slowest samples](out/phase-seven-lab/candidate/summary.json) use nearest-rank p95, 30 observations per row. First indexed query is excluded and took 13.24 ms. It is a first query in a running process. [Fresh profile setup](out/phase-seven-lab/cold/series.json) took 60.07 ms to paste and is excluded from reboot-cold samples.

| Action | Phase 6 p95 | Phase 7 median | Phase 7 p95 | Phase 7 max | Local comparison |
|---|---:|---:|---:|---:|---|
| Quick launch through verified paste | 90.04 ms | 56.18 ms | 71.37 ms | 80.31 ms | 350 ms |
| First acknowledged save from launch | 96.53 ms | 64.67 ms | 93.21 ms | 321.94 ms | Diagnostic |
| Warm normal launch and character | 79.15 ms | 88.39 ms | 100.21 ms | 278.18 ms | Diagnostic |
| Running instance WM_HOTKEY and character | 9.70 ms | 7.16 ms | 16.76 ms | 17.13 ms | 150 ms |
| Secondary launch, minimized primary and verified character | Separate replay below | 23.97 ms | 31.94 ms | 34.39 ms | 250 ms |
| First 25 indexed results | 68.87 ms | 7.06 ms | 19.97 ms | 26.94 ms | 200 ms |
| Editable 64 KiB note | 21.39 ms | 25.90 ms | 33.80 ms | 75.08 ms | 180 ms |

**Search.** The old 110.73 ms tail came from “Common”, present in 9,998 of 10,000 notes. The old query joined blocks, notes and notebooks before limiting results. The all-notes body path now ranks by the same quantized score and row ID first. It fetches 25 candidates plus one lookahead. Any deleted candidate triggers a filtered retry in the same read transaction. Notebook, Trash and literal searches keep their original filters. Paging tests compare against the original filtered path and the UI observed zero stale results.

**Regression review.** The first comparison flagged activation, normal launch and switching at the 15% threshold. The [alternating Phase 6, 7, 7, 6 replay](out/phase-seven-lab/paired/comparison.json) reused the same snapshot, disabled per-input tracing and took 30 measurements per build. Switching p95 was 40.02 → 34.84 ms, normal launch on the seeded library 102.49 → 109.19 ms, activation 10.76 → 9.98 ms and resume 28.40 → 27.68 ms. The flagged increases did not repeat. Broad search p95 was 123.81 → 32.14 ms and selective search 14.09 → 13.83 ms. Across broad queries, average process read volume fell from 40.50 to 0.76 MiB and CPU from 79.69 to 16.15 ms. These are logical process reads. The system can serve them from RAM. The [module snapshot](out/phase-seven-lab/paired/1-candidate/modules.json) showed no export rendering libraries in the editor.

**Typing.** The [traced run](out/phase-seven-lab/candidate/performance/typing.csv) preserved all 480 characters in 60 seconds, with 1.29 ms p95 synchronous dispatch. The 619.73 ms outlier at sample 25 spans the interval after SaveDispatch and before TypedInput. The editor processed that character in 0.46 ms once dispatched. Synchronous diagnostic writes are a likely contributor. With [traces on SSD](out/phase-seven-lab/ssd-trace/performance.log) the maximum was 28.78 ms and p95 0.92 ms. With [per-character tracing disabled](out/phase-seven-lab/candidate-dispatch/typing.csv) the maximum was 3.39 ms and p95 1.23 ms. The Phase 6 untraced p95 was 0.84 ms. Investigate the small absolute difference with presentation tracing. Dispatch cannot certify 32 ms key-to-present.

### Memory, motion and export

- [64 KiB note](out/phase-seven-lab/idle-final/idle.json). Private resident and commit measured 2.23 and 2.95 MiB for an empty shell, 3.96 and 4.75 MiB after editing with history, 3.15 and 3.88 MiB after reopen and 3.11 and 3.80 MiB after 30 seconds. These are scenario totals. The [five-minute check](out/phase-seven-lab/idle-final/summary.json) averaged 0.0104% of one logical core, with 3.09 MiB private resident, 3.75 MiB committed and no additional process reads or writes. Quick Note accepted a character in 7.93 ms. Both notes survived closing the primary.
- [Large note](out/phase-seven-lab/candidate/large.log). The 1 MiB mixed-script, 10,000-block fixture peaked at 33.23 MiB private resident and 43.32 MiB committed at 20 ms target sampling. After reopen it used 10.12 and 11.13 MiB. The 2.17 s paste included 1.74 s native caret layout. Redo took 2.07 s. The [SSD trace repeat](out/phase-seven-lab/ssd-trace/large.log) also showed slow layout. Large edits remain a responsiveness concern despite meeting the memory target.
- [Full](out/phase-seven-lab/full/summary.json), [Off](out/phase-seven-lab/off/summary.json) and [simulated pressure](out/phase-seven-lab/pressure/summary.json) each completed 200 fixed-size edits, searches, switches and saves. Private commit grew 0.66, 1.33 and 1.54 MiB from cycles 20 to 200, below 5 MiB. Handles and USER counts were stable and GDI counts flat or down. Initial available RAM was 3,780, 3,241 and 3,192 MiB, CPU 13.3%, 24.4% and 26.5%. Off and pressure ran concurrently and had higher input p95, 3.93 and 3.76 ms versus 1.98 ms. Each fixture passed SQLite quick_check and exact post-close text comparison.
- [Animation](out/phase-seven-lab/candidate/motion.log). Peak 1,963,896 bytes against 12 MiB, zero retained buffers and timers. A notebook cover took 626 ms with HDD tracing. The [SSD rerun](out/phase-seven-lab/ssd-trace/motion.log) peaked at 181.36 ms with no missed intervals. A further [200 immediate edits](out/phase-seven-lab/candidate/interrupt.log) included resize, minimize and restore.
- [Export tree](out/phase-seven-lab/candidate/export/). At 50 ms target sampling with largest gap 57.30 ms, the 100-note, 5 MiB notebook peaked at 8.82 MiB for TXT, 9.26 for EPUB and 25.21 for PDF in combined private commit against 220 MiB. Combined private resident peaks were 7.86, 7.87 and 21.65 MiB. A short peak can fall between samples. [Three completed EPUBs and three canceled PDFs](out/phase-seven-lab/export-edit/jobs.json) each ran while editing a separate excluded note. Six edits survived reopen and all helpers and job directories cleared.

**Defaults.** Keep 25 search hits, 50 titles, a 2 MiB target per SQLite page cache and a new short-lived reader per query. Keep the single 1,050-pixel-wide PDF preview, released on replacement or close. Search and export have headroom without reducing result count or resolution. No new persistent cache was needed.

**Release hold.** The performance owner must review the [timed checks](out/phase-seven-lab/endurance.md), 20 reboot-cold observations, per-file startup and DLL load costs, subsystem allocations, compositor, physical input and real mixed-load evidence. The accessibility owner must verify 150% scaling, spoken output, high contrast and live IME. These are open roles with no named assignee or waiver. Desktop graphics allocation counters in a private session cannot establish compositor costs. See [reproduction](HANDOFF.md) and [tasks](TODO.md).

<a id="phase-six"></a>
## Paperly · Phase Six · 17 December 2026

[Open the Release app](out/phase-six-x64/Paperly.exe) or [extract the complete x64 ZIP](out/Paperly-Phase-6-x64.zip). Keep the export directory beside Paperly.exe. The ZIP is 23,354,636 bytes. Its SHA-256 is `2A3C66C37D15D942718B628E42E6E130BE426BC8FF8003F637AA734E031EBF3C`. The editor SHA-256 is `EF530753B736BFFF3EF88E6E48BAD823D9F888315DC2F45D093CCB3F76920148`. The [package verification](out/phase-six-install-check/verification.txt) compared 142 extracted files, checked the installed runtime after a second installation and verified both shortcut targets. A temporary installation reopened a Phase Five library and exported its text. The [installed app journey](out/phase-six-install-check/journey.log) passed for all three formats. All libraries used for testing were synthetic.

**File > Export** and **Ctrl+Shift+E** support the current note, a selection, and the whole notebook. The app keeps the selected order, committed text and study questions in an isolated job. See the [user guide](packaging/README.md), [implementation notes](Paperly-Architecture.md#section-28), [dependency lock](deps/README.md) and [reproduction commands](HANDOFF.md).

### Local verification

WinLibs GCC 16.2.0 x64 [Debug](out/phase-six-gcc-debug/evidence/results.log) and [Release](out/phase-six-gcc-release/evidence/results.log) passed six CTest suites each, native export, library, motion, writing surface, session, durability, occupied hotkey, recovery, large note and 100 capture cycles. Both ran the extra [Debug](out/phase-six-gcc-debug/evidence/edges.log) and [Release](out/phase-six-gcc-release/evidence/edges.log) export cases. The existing SQLite amalgamation warning appears in Release. First-party code compiled with warnings treated as errors.

During review the opening paragraph appeared twice when it was also the chapter title. PDF, EPUB and the approximate preview now use one heading and retain its emphasis. The full regression logs above precede that correction. The final [Release rerun](out/phase-six-gcc-release/evidence/final-export.log) and [Debug rerun](out/phase-six-gcc-debug/evidence/final-export.log) cover the six native suites and edge cases. The [Debug UI check](out/phase-six-gcc-debug/evidence/heading-check.log) passed after limiting the EPUB heading assertion to the visible body. The document title in the XHTML head is metadata.

- **Snapshot and publication.** The native test reordered, edited and trashed live notes after pinning the reader and before copying. The snapshot retained the original order, revisions, text and span offsets. A simulated limit after 64 KiB, cancellation and a destination appearing during publication preserved existing bytes. The Windows journey exercised a real write lock, save Retry, a locked target and Save As. Separate checks covered stale staging cleanup, selection, editing during export, cancellation and quitting during pagination.
- **TXT.** The reopened mixed-script fixture preserved tabs, path punctuation, combining characters, repeated spaces, blank lines and the final newline under LF and CRLF. The notebook check compared titles, separators, order and bodies.
- **PDF.** [Two-engine validation](out/phase-six-gcc-release/evidence/formats.log) compared the PDFium preview buffer to the corresponding saved page pixel for pixel, with A4 light and Letter dark fixtures. MuPDF and PDFium found and extracted the test phrases and followed chapter outline targets. The [four layout cases](out/phase-six-gcc-release/evidence/matrix.log) each produced 29 pages, two pages of contents, 26 chapter destinations and a wrapped 2,400-character token. The harness checked Hindi, emoji, nested lists, code, both themes on A4 and Letter, and a missing glyph warning. See the [rendered sample](out/phase-six-gcc-release/evidence/pdf-pages/a4-dark.png). PDFium reordered the Arabic sample and collapsed some spaces during extraction. MuPDF returned the original Arabic word. Use TXT for exact copying. Manual copy and visual checks in desktop viewers remain separate.
- **EPUB.** EPUBCheck 5.3.0 reported zero errors and warnings for [single and notebook exports](out/phase-six-gcc-release/evidence/formats.log) and a [split chapter](out/phase-six-gcc-release/evidence/epub-split.log). Tests inspected mimetype, ZIP order and CRCs, XML, spine, internal links, escaping, styles, nested lists, long code and the optional font. MuPDF opened both the single note and the two-chapter book at widths of 320 and 850 with different font sizes and line heights. The revised notebook kept two chapters and both sets of text in each layout.
- **Kindle.** Kindle Previewer 4.0.6 converted all three revised EPUBs locally with Enhanced Typesetting supported, zero errors and zero quality issues in the [conversion summary](out/phase-six-gcc-release/evidence/kindle-final/Summary_Log.csv). It reported an informational notice about the absence of a cover. The [converted text checks](out/phase-six-gcc-release/evidence/kindle-final.log) verified each embedded EPUB and sample phrases inside the converted book data, including Hindi and the last paragraph of the split fixture. These are CLI import and content checks. A physical Kindle and manual reading experience were outside this local run.

### Export memory

The [Release benchmark](out/phase-six-gcc-release/evidence/budget.log) used 100 ordered notes totaling 5,242,880 UTF-8 bytes. It sampled the editor and descendants together at a target interval of 50 ms. Each format stayed below 220 MiB combined private commit. The largest PDF had 1,905 pages including contents. The process tree returned to the editor alone. The first Release trial peaked at 22.83 MiB for PDF. The final run is below. These are local measurements. A sampled maximum may miss a short allocation and the sum of per-process high-water counters can include peaks at different times.

| Format | Samples | Peak private commit | Peak total working set | Sum of private high-water counters |
|---|---:|---:|---:|---:|
| [TXT](out/phase-six-gcc-release/evidence/export-budget/txt.csv) | 11 | 8.70 MiB | 36.55 MiB | 12.91 MiB |
| [EPUB](out/phase-six-gcc-release/evidence/export-budget/epub.csv) | 16 | 9.47 MiB | 38.92 MiB | 14.37 MiB |
| [PDF](out/phase-six-gcc-release/evidence/export-budget/pdf.csv) | 175 | 23.25 MiB | 71.33 MiB | 30.01 MiB |

Release idle after 30 seconds on the 64 KiB fixture measured 3.35 MiB private working set, 4.05 MiB private commit and 0.000% of one core at the harness resolution. Warm p95 paste was 55.6 ms and first acknowledged commit was 62.3 ms. The concurrent local run included a 110.73 ms p95 indexed search and 31.60 ms p95 switch to editable 64 KiB. Phase Seven should repeat these under controlled conditions. The physical reference-device and live accessibility gates remain open.

<a id="phase-five"></a>
## Paperly · Phase Five · 17 December 2026

[Open the x64 Release build](out/phase-five-x64/Paperly.exe) or [extract the portable ZIP](out/Paperly-Phase-5-x64.zip). The executable SHA-256 is `A230EFED7FFB08E58329943B7A5C932BE6AFD179609CF5263AEC4D079D117ED7`. The [installation check](out/phase-five-install-check/verification.txt) matched the built, staged, extracted and temporarily installed copies and verified both shortcuts. The installed build reopened a Phase Four profile with its saved text intact. Both use schema v5.

The [Phase Five](Paperly-Architecture.md#section-27) implementation passed its local automated checks. **View > Motion** offers Follow Windows, Full, Reduced and Off. The app uses a single GDI snapshot, a nonactivating overlay and a one-shot timer. The [guide](packaging/README.md) describes the effects and the [handoff](HANDOFF.md) gives reproduction commands. Phase Five closed on 17 December 2026. Live qualification is tracked separately.

WinLibs GCC 16.2.0 x64 [Debug](out/phase-five-gcc-debug/evidence/results.log) and [Release](out/phase-five-gcc-release/evidence/results.log) each passed five native suites, the library journey, the motion journey and all seven earlier Windows modes, including 100 capture and reopen cycles each. The Release compiler emitted a string overread warning in the unchanged vendored SQLite amalgamation. First-party code built with warnings treated as errors.

### Motion and interruption results

The [Release trace](out/phase-five-gcc-release/evidence/motion/capture-trace.csv) covers both directions, a note larger than 1 MiB, a new sheet, highlighting, ribbon jumps, focus, sidebar and notebook header changes. Quick Note started without a transition. The harness checked system setting notifications, wheel and pointer input, resizing, minimizing, simulated DPI changes, a failed renderer and low memory. Six selections during a held write kept the old note's edits and routed queued typing to the final selection. All 200 measured switches in each build received input on the first frame. The saved text, focus and final reopen matched.

| Local measurement | Debug | Release | Installed Release, uninterrupted turns |
|---|---:|---:|---:|
| Measured switches | 200 | 200 | 200 |
| Paint p95 | 0.20 ms | 0.40 ms | 0.56 ms |
| First-frame character dispatch p95 | 1.32 ms | 1.12 ms | No typing |
| Largest explicit bitmap | 1,963,896 B | 1,963,896 B | 1,963,896 B |
| Retained effect bytes / timers after each effect | 0 / 0 | 0 / 0 | 0 / 0 |
| Process private commit growth, cycles 20–200 | 8 KiB | 104 KiB | 92 KiB |

The [Debug](out/phase-five-gcc-debug/evidence/motion/switches.csv) and [Release](out/phase-five-gcc-release/evidence/motion/switches.csv) journeys each checked 224 allocations against the estimated stride and the 12 MiB limit. Native tests covered the exact cap, 1080p, 4K and extreme dimensions. The [installed run](out/phase-five-evidence/installation/endurance.csv) alternated Enter and list double-click notifications. Across 2,192 paints the maximum was 1.74 ms. GDI and USER counts stayed at 24 and 62 from cycle 20 to 200. The [timing log](out/phase-five-install-check/endurance.log) recorded 181.29 ms median and 182.10 ms p95 for a 180 ms turn. The slowest took 369.94 ms and the [trace](out/phase-five-evidence/installation/capture-trace.csv) recorded 19 missed intervals.

Two synchronous Release character dispatches took about 240 ms. The gap occurred between the cancellation and retained-byte trace records. A [repeat without application tracing](out/phase-five-evidence/stress/switches.csv) resized, minimized and restored the temporary installation after each of 200 edits. Dispatch was 1.23 ms p95 and 1.90 ms maximum, with no lost input. The cause of the outliers remains unconfirmed. These private-desktop tests measure UI-thread work. Physical touchpad input, monitor transfers, visible presentation timing and reference hardware remain on the [qualification list](TODO.md).

### Regression checks

The [10,000-note benchmark](out/phase-five-gcc-release/evidence/library/benchmark/library-times.csv) applied zero stale results. Warm search p95 changed from 95.10 to 70.46 ms and editable 64 KiB switches from 23.00 to 33.37 ms versus Phase Four. Both remain within the §06 p95 limits. The longest switch took 252.10 ms. Release recorded 3.33 MiB private working set and 4.05 MiB private commit after 30 seconds idle, with 0.000% sampled CPU on one core. Warm capture p95 was 56.1 ms to paste and 75.0 ms to acknowledgement. The mixed-script 1 MiB paste took 1.23 seconds and reopened with a 10.11 MiB private working set.

## Paperly · Phase Four · 17 December 2026

[Open the x64 Release build](out/phase-four-x64/Paperly.exe) or [extract the portable ZIP](out/Paperly-Phase-4-x64.zip). The executable SHA-256 is `D4342CB8D96AA02257E682726CD39A6C1A1D776C883F8133F41EB9D175ECD1A6`. The staged and temporarily installed copies matched. Both generated shortcuts pointed at the installed copy with the expected launch arguments.

The [Phase Four gate](Paperly-Architecture.md#section-26) passed locally. WinLibs x64 [Debug](out/verify-gcc-debug/evidence/results.log) and [Release](out/verify-gcc-release/evidence/results.log) each passed four native tests, the new Windows library journey and the seven earlier harness modes, including 100 capture and reopen cycles. Tests used isolated profiles. The temporary installation [opened a Phase Three test library](out/phase-four-evidence/installation/upgrade/capture-trace.csv), retained the v4 backup and found an original paragraph through the new index. The installed build also passed the [library journey](out/phase-four-evidence/installation/journey/capture-trace.csv).

### Release benchmark

The [10,000-note snapshot](out/verify-gcc-release/evidence/library/benchmark/benchmark.sqlite3) holds 9,998 notes of 2 KiB and two notes of 64 KiB. The corpus includes Hindi, emoji, Hebrew, code, tabs, empty paragraphs and 100 questions. The search alternates broad and selective terms. The [timings](out/verify-gcc-release/evidence/library/benchmark/library-times.csv) measure a query change to the populated native list, and opening a result to editable text with editor focus. See the [application trace](out/verify-gcc-release/evidence/library/benchmark/capture-trace.csv). These are local Windows timings. The first search took 70.15 ms on a freshly launched process with no OS cache reset.

| Scenario | Samples | Median | p95 | Maximum | §06 p95 budget |
|---|---:|---:|---:|---:|---:|
| First 25 warm indexed hits | 30 | 12.65 ms | 95.10 ms | 100.71 ms | 200 ms |
| Switch to editable 64 KiB note | 30 | 15.49 ms | 23.00 ms | 24.34 ms | 180 ms |

The harness replaced 30 literal and 30 indexed queries, then checked the final result and focus. It changed queries another 40 times while briefly holding the writer during a move and deletion. It observed zero obsolete results. The move updated the displayed notebook and the deletion removed the match. The journey also exercised Trash search and restore without restarting.

Native tests traversed 107 title rows and 214 mixed title and body hits using cursors without omissions or duplicates. The tests cover split, merge, 100 inserted paragraphs, detached context, undo, revision restore, backup, style retention and both notebook removal paths. The Windows journey checked matching UTF-16 selections, ribbon placement after restart, heading navigation and answer reveal.

Release recorded 3.32 MiB private working set and 4.04 MiB private commit after 30 seconds idle on the 64 KiB scenario. The 1 MiB mixed-script scenario passed paste, save, reopen and undo. Separate physical display, input service, screen reader and reference-device qualification remains tracked in [TODO.md](TODO.md).

## Paperly · Phase Three · 17 December 2026

The [x64 Release build](out/phase-three-x64/Paperly.exe) and [portable ZIP](out/Paperly-Phase-3-x64.zip) contain the same executable. Its SHA-256 is `105A1F9DAD2F71F4095DA14D80752650F93F6E57BAD98D63C7C95B456B866A64`. The installer from the ZIP passed a temporary installation check for both Start menu shortcuts. The installed copy displayed “Paperly” and “Quick Note - Paperly” and reopened a 64 KiB note.

All three native tests passed in both WinLibs x64 Debug and Release. Library discovery tests cover Paperly, Pagewren and Marginleaf, including restore markers and settings-only folders. See the [packaged guide](packaging/README.md) for the search order.

All seven standard Windows checks passed on Release with isolated profiles. The [test results](out/paperly-evidence) include 100 capture, close and reopen cycles, the 1 MiB editing scenario and five seconds of idle sampling. The extended performance measurements below belong to the earlier build. [Live checks and reference hardware qualification](TODO.md) remain open.

## Archived Pagewren · Phase Three checks · 17 December 2026

The archived [Release build](out/pagewren-x64/Pagewren.exe) and [portable ZIP](out/Pagewren-Phase-3-x64.zip) contain the same executable. SHA-256 is `9A00A79E39291B98D02265B6B429B6BCC0614DCE26677C44C8D5B262C85600E5`. The earlier package is kept under `out/phase-three-pre-rename-x64`. The new name appears in the executable properties, window, menus, dialogs, filenames and both Start menu shortcuts. Installer checks ran in a temporary directory. Existing notes stay in their original data directory.

All three native tests passed on WinLibs GCC x64 Debug and Release. The new profile test covers a new library, an older live database, a restored library marker and precedence when both names have data. The editor exposes the name “Note text” through Microsoft Active Accessibility. All seven original Windows harness modes passed on Release, plus the new performance mode. The synthetic test profiles used a private desktop.

| Local measurement | Result |
|---|---:|
| Final package, 100 capture and reopen cycles | 100 passed |
| Warm paste / first acknowledged commit, p95 | 50.0 / 58.6 ms |
| 30 launches of a 64 KiB note, first character accepted, p95 | 59.13 ms |
| Running process, delivered hotkey message to first character, p95 | 10.33 ms |
| 64 KiB idle private working set / commit at 30 s | 2.91 / 3.60 MiB |
| 300 s idle CPU on one logical core | 0.016% |
| 1 MiB, 10,000 blocks, paste / reopen | 1.23 s / 289 ms |
| Private working set, paste peak / editing peak / after reopen | 18.27 / 25.88 / 9.79 MiB |
| OS total working set high-water mark while editing | 49.93 MiB |

The five-minute observation and the first 100 captures preceded a version-resource-only change that populated the Windows file properties. The final package repeated 100 captures and the 30 s idle check. Sampled private memory used a 20 ms target interval, with OS high-water counters recorded separately. The local laptop runs Windows 11 build 26300 on an i7-8750H with 8 GB installed, 12 logical processors, Intel UHD 630 driver 24.20.100.6223, 1920 × 1080 at reported 59 Hz and 96 DPI. The power plan was HP Recommended. The project lives on the E drive. These are local measurements.

[Raw evidence](out/pagewren-evidence) includes startup process I/O counts, nearest-rank latency samples, traces, peak memory and [12 native rendering samples](out/pagewren-evidence/proofs). The samples show handwriting, mixed scripts, selection, wrapping, neutral code, and suppression of rules in the system-color path at 100%, 125%, 150% and 200% editor zoom. Scroll, typing and undo also passed at each zoom in the 1 MiB fixture.

Two 60 s runs each delivered and saved all 480 characters. Synchronous dispatch with per-character tracing had 1.64 ms p95 and a 193.91 ms maximum. Three dispatches exceeded 90 ms. Repeating with `--performance-only --no-typing-trace` gave 1.49 ms p95 and a 3.72 ms maximum. The difference is consistent with synchronous trace I/O contributing to the stalls. Two runs cannot establish the cause. Tracing is off by default. These times stop at dispatch completion, before presentation.

The Windows desktop control connection failed before settings changes. Hindi Phonetic is registered but disabled. Live IME and Narrator checks, physical DPI changes, Windows high contrast and key-to-present timing are still open. MSVC and reboot-cold reference qualification are also pending. No subsequent phase was started.

## Phase One · Capture

The Phase One Windows alpha is implemented and staged. Debug and Release builds passed with WinLibs GCC 16.2.0. The MSVC build and the architecture's reference-device performance sign-off remain open.

| Milestone | State |
|---|---|
| Read the architecture, choose the name, and set the Phase One scope | Complete |
| Scaffold the native Windows build and pin SQLite | Complete |
| Implement normal launch, Quick Note, and single-instance activation | Complete |
| Implement Inbox storage, autosave, restore, and recovery | Complete |
| Stage the per-user alpha and verify capture behavior | Complete on this Windows setup |
| Qualify performance on the reference workload in §06–07 | Local baseline recorded, reference runs pending |

Phase Zero feasibility records were absent. The alpha uses the standard Rich Edit child window selected in the brief.

## Verification

| Check | Result |
|---|---|
| Native capture and reopen | 100 cycles retained exact Unicode text, tabs, trailing spaces, final line breaks, and the caret. The clipboard copy used CRLF. |
| Inbox and activation | Untouched Quick Note left zero rows. Explicit save kept a whitespace-only note as Untitled. Two secondary Quick Note launches reached one draft. An occupied hotkey preserved capture through the Quick Note launch command. |
| Recovery | Held write lock, access-denied data folder, Save Copy, Retry, and newer edits during an in-flight save passed. Injected disk-full writes rolled back and succeeded on retry in the SQLite test. |
| Alpha staging | Both per-user shortcuts targeted the staged executable. The Quick Note shortcut passed `--quick`. The import table contained Windows libraries and the Windows UCRT. |

Local Release results on Windows build 26200, using a private test desktop:

- Warm relaunch, 100 samples. Launch to accepted paste was **38.2 ms p95**. Launch to acknowledged first commit was **45.2 ms p95**, with an explicit save after applying the paste.
- A 64 KiB note measured **2.30 MiB private working set**, **2.95 MiB private commit**, and **0.052% of one logical core** in the 30-second idle sample.
- The local harness uses a private desktop and controlled fixtures. Reboot-cold trials, startup file-I/O tracing, and the full reference workload including competing applications remain pending.

The staged executable and installer are in `out/package`. The capture trace, summary, import list, and executable SHA-256 are in `out/evidence`.

## Phase Two · Durable editing · Done

The [§24 durability exit gate](Paperly-Architecture.md#section-24) passed on x64 Debug and Release on 16 December 2026. Manual editor qualification remains open under §§22 and 25.

The storage worker opens v3 libraries and upgrades v1 and v2 after publishing a verified SQLite backup alongside the live database. Note bodies, spans, carets, and scroll positions use stable blocks. The editor uses the v1 visual line until it can record a scroll anchor from the current layout. Rich Edit input is reconciled against the pre-edit selection, and the editor owns undo and redo. Undo is capped at 100 groups and 4 MiB. Oversized replacements checkpoint the current revision before applying the edit.

The storage test passed against the pinned SQLite source. It covered repeated paragraphs, span rebasing, 750 randomized Unicode edits, undo limits, acknowledgements with later edits pending, durable replay, version restore, Trash, and backups. It terminated child processes before commit, after commit, during migration, and before and after restore publication. Each database reopened at a consistent state.

### Earlier compatibility checks on 16 December 2026

The initial implementation passed the storage and migration tests with the accessible 32-bit MinGW compiler and the pinned SQLite source. The migration test compiled directly with a Windows SDK constant supplied on the command line. The Store and UI smoke builds used temporary compatibility adapters for the older toolchain and isolated data paths. The staged Phase One x64 storage test also passed. Its package hash and existing shortcut targets matched the previous evidence. PowerShell policy prevented a fresh installer run.

| Check | Observed result |
|---|---|
| Backup and startup | Seven damaged snapshots passed SQLite's own checks and were rejected by the new document checks. The prior library stayed selected. Three unsupported or unrelated databases retained their schema and journal mode. |
| Reading position | Caret and scroll updates survived reopen without a new content revision. A stale position was rejected and editing continued after a temporary write lock. |
| Capture | 100 Unicode round trips passed. Warm p95 was 67.3 ms to paste and 147.9 ms to acknowledged commit with an explicit save. |
| Windows integration | Concurrent Quick Note activation, hotkey fallback, delayed saves, lock recovery, denied directory, standard Save As dialog, exact UTF-8 copy, Retry, undo, redo and simulated composition passed. |
| Large note | A 1 MiB mixed-script paste with 10,000 paragraphs survived undo, redo, save and reopen. Paste into an empty note took 8.26 s, down from about 13.3 s in the first smoke run. Reopen took 4.22 s. Private working set after reopen was 9.67 MiB. |

The local traces and per-cycle data are under `out/review/final-*`. These are compatibility measurements. The later x64 runs below supersede this compatibility build.

### Follow-up implementation and verification

The single SQLite writer, stable block identities and transactional restore remain in place. The platform-independent Session controller owns pending switch decisions, deferred saves and generation tracking. The Windows adapter still owns worker dispatch and the Rich Edit control. Small edits update only the changed range during undo and redo. Whole-document and bulk edits use the native text loader.

The Edit menu supports Find, F3 and Shift+F3 with wraparound. On a conflicting save, File > Recover as New Note saves the current editor text under a new draft identity. The original stays intact. The View menu offers system, light and dark colors, three typefaces and optional ruled paper. These choices last for the session. High contrast suppresses rules.

The updated compatibility build passed 100 capture cycles, all six harness modes, the migration suite, randomized incremental undo checks and delayed-save controller tests. Warm paste and commit p95 were 50.9 ms and 145.2 ms. The large paste took 7.89 s. The trace shows about 3.96 s in the initial text load, another 3.90 s until selection completed and 34 ms applying a small undo. See `out/review/new-large-note/capture-trace.csv`. These measurements do not qualify x64 performance.

### Native x64 baseline before bulk-load changes on 16 December 2026

WinLibs GCC 16.2.0, CMake and Ninja are accessible under `out/DevTools`. The compiler target is x86_64-w64-mingw32. Both Debug and Release passed both CTest suites and all six Windows harness modes with isolated test profiles. Each build retained 100 Unicode capture and reopen cycles. Logs are in `out/verify-gcc-debug/evidence` and `out/verify-gcc-release/evidence`.

| Local x64 build | Warm paste p95 | First acknowledged commit p95 | 1 MiB paste | 64 KiB idle private working set |
|---|---:|---:|---:|---:|
| Debug | 46.4 ms | 53.7 ms | 6.44 s | 2.81 MiB |
| Release | 51.6 ms | 58.0 ms | 6.53 s | 2.80 MiB |

The Release large-note trace measured 3.34 s loading text and another 3.17 s through caret placement. The first save took 42 ms from dispatch through acknowledgement. Applying a small undo took 42 ms. Reopen took 3.23 s. The timings include work around native calls and are local measurements.

The tested Release binary was staged in `out/phase-two-x64` and matched the build hash. A temporary install under `out/phase-two-install-check` verified both shortcut targets and the Quick Note argument. The original Phase One package remains intact.

### Bulk editing and recovery verification on 16 December 2026

The Release test pasted the same 1 MiB UTF-8 fixture with 10,000 paragraphs, Hindi, Hebrew, emoji, tabs and combining marks. The original trace is in `out/perf/before/capture-trace.csv`. Final logs and traces are under `out/verify-gcc-{debug,release}/evidence`.

| Local Release operation | Before | After |
|---|---:|---:|
| Clipboard preparation through paste return | 6.53 s | 1.23 s |
| Native load including setup | 3.34 s | 168 ms |
| Caret positioning and layout | 3.17 s including reconciliation | 1.04 s |
| First save dispatch through acknowledgement | 42 ms | 43 ms |
| SQLite COMMIT alone | Unmeasured | 13 ms |
| Reopen at the top | 3.23 s | 227 ms |

Bulk loading temporarily suppresses Rich Edit automatic font assignment. The original language options are restored before caret placement. Dense notes default to horizontal scrolling to avoid laying out every wrapped line on the way to the end. **View > Word wrap** restores wrapping for the current note. Native caret positioning still dominates the pause. In the Release trace, undo took 5 ms, redo took 1.58 s including caret placement, and undoing a small insertion took 29 ms. The private working set after reopening was 10.51 MiB.

Both x64 builds passed both CTest suites and all six Windows modes, including 100 capture cycles each. The native history test round-trips the 1 MiB fixture and verifies the 4 MiB and 100-group limits. The Windows test covers partial replacement, end-of-paste caret position, wrap layout, redo, and exact stored text. A blocked pre-edit checkpoint followed by new typing and Retry preserved the newer text. Replacing more than 4 MiB of UTF-16 data retained an exact safety revision.

| Build | Large paste | Warm paste p95 | First acknowledged commit p95 | Idle private working set |
|---|---:|---:|---:|---:|
| Debug | 1.34 s | 62.4 ms | 69.3 ms | 2.82 MiB |
| Release | 1.23 s | 67.5 ms | 74.1 ms | 2.83 MiB |

The staged executable and temporary install both matched the Release SHA-256 `206712b8a7fc5702472591938c4e9aedd7900eda763f7d28a278998d683b8fd6`. Both shortcuts passed the target, argument and working-directory checks. The staged build repeated the large-note test in 1.25 s and another 100 capture cycles with 58.5 ms warm paste p95 and 67.9 ms first acknowledgement p95. See `out/perf/staged` and `out/perf/staged-capture`.

These are local observations. Warm small-note p95 includes process launch and was higher than in the earlier run. Reference-device performance qualification is still pending.

The installed input profiles are en-IN and en-US. Real Hindi composition, Narrator and visual inspection across 100–200% DPI are outstanding under §§22 and 25. The harness exercises composition messages and checks menu state and text layout.

## Phase Three · Writing surface · 16 December 2026

The original x64 Release build is archived in `out/phase-three-pre-rename-x64`. Its SHA-256 matches the built executable at `514F01434136BDF0F8F83016EE7D44B6710A2D38C1A7550BCEF29CF5E28DD6F6`. Phase One and Phase Two packages are unchanged. Existing libraries are backed up before upgrading to v4. Tests used temporary profiles.

- WinLibs x64 Debug and Release each passed all three CTest suites. The native surface test measures wrap and rule positions at 100%, 125%, 150% and 200% **editor zoom**. It checks heading alignment, bold, missing personal font fallback, code background and high-contrast rule suppression. It renders into a test device context.
- The Windows surface harness verified exact CF_UNICODETEXT round trips after save and reopen with Hindi, Hebrew, emoji, combining marks, punctuation, tabs, trailing spaces and final newlines. It also checked semantic formatting and undo, Inbox inheritance, source metadata, Tab in code, F11 and Escape, picker previews, selection during zoom and window size on relaunch.
- The Release build passed the durability, session, recovery, hotkey and large-note modes. The staged build repeated the surface mode and passed 100 capture, close and reopen cycles. A concurrent test had received another fixture from the shared private clipboard. The harness now serializes clipboard ownership across test processes.
- Traces are under `out/p3-{debug,release}/evidence/large-note` and `out/phase-three-evidence/{surface,capture}`. Timings are local observations with synthetic inputs.

| Release measurement | Local result |
|---|---:|
| 64 KiB note, private working set / commit after 30 seconds | 3.02 / 3.76 MiB |
| 30-second idle CPU sample, one logical core | 0.000% |
| 100 warm captures, p95 paste / first acknowledgement | 54.7 / 61.3 ms |
| 1 MiB mixed text, 10,000 blocks, private working set after reopen | 9.81 MiB |
| Large paste / save acknowledgement / undo / redo | 1.26 s / 44.8 ms / 9.0 ms / 1.31 s |
| Large note, p95 synchronous WM_CHAR dispatch over 20 samples | 1.19 ms |

The 30-second idle and post-reopen memory samples are within the §06 memory targets. The 1 MiB paste still spends about 983 ms positioning the caret. The private-desktop traces record scroll and character dispatch. Onscreen key-to-present latency, peak memory and five-minute idle CPU on the reference machine remain unqualified. Manual Narrator, real Hindi input and physical 100–200% DPI and high-contrast checks are still needed for §25. The installed input profiles are English only.
