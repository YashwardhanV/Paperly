# Paperly tasks

The [roadmap](Paperly-Architecture.md#section-21) has nine phases, numbered 0–8. Phase 8 has an unsigned 0.8.0 package. Reference qualification is open. See the [handoff](HANDOFF.md) for commands and [progress](PROGRESS.md#phase-eight) for evidence.

## UI rebuild / [plan](docs/UI-REBUILD.md)

Each phase gets its own branch, and new chrome runs only with `chrome=new`. `chrome=classic` stays the default and must pass every existing suite.

- [ ] **U0 Foundations** on `ui/u0-foundations`.
  - Built Theme, Commands, Canvas (GDI+ with a GDI fallback), 40 icons, Uia and the `chrome` flag.
  - The renderer is chosen in [ADR 0001](docs/adr/0001-chrome-renderer.md).
  - Evidence is in [progress](PROGRESS.md#ui-u0).
  - Popup moves to U1 and Sheet to U4.
  - Three of the four exit gate checks pass. Classic also passed the Debug half of `verify_x64.py --prefix ui-u0`.
  - Tick U0 once the Release half passes. That run was stopped for low system memory during the Release build.
- [ ] U0 visual follow-up on the interactive desktop:
  - Look at `chrome=new` at 100 %, 150 % and 200 % scaling, in light, dark and high contrast.
  - Confirm that Narrator reads the probe's name and role and announces status changes through UIA.
- [ ] **U1 Title bar, no menu bar, Ctrl+K** on `ui/u1-titlebar-palette`, committed together with U2 and U3.
  - Built: the custom title bar, the Ctrl+K palette (the plan's `Popup`), the find bar and the Undo toast. Evidence is in [progress](PROGRESS.md#ui-u1).
  - The command and search gates pass in Release.
  - Hit tests, the maximise button and MSAA names pass.
  - Tick U1 after the desktop checks: the Snap Layouts flyout, Alt+Space, dragging between monitors at different DPI, and Narrator speaking the palette count.
- [ ] **U2 Sidebar and note list**, in the same tree as U1.
  - Built: the sidebar, the rich note list, scrolling instead of paging, row actions, Trash, and the responsive widths. Evidence is in [progress](PROGRESS.md#ui-u2).
  - The switch, scroll-memory and Narrator-row gates pass in Release.
  - Keyboard actions pass; Pin arrived in U6. Copy as Markdown arrived in U3 (selection or whole note); the row menu entry waits for U6.
  - Tick U2 after a high-contrast check of focus rectangles.
  - Settings and dragging a note to a notebook arrived in U4. Deferred to U5–U6: the Today, Ribbons and Review rows, and drag to reorder.
- [x] **U3 Editor chrome and easier writing**, committed with U1 and U2 on `ui/u1-titlebar-palette`. Done 20 December 2026.
  - Built: the format toolbar, paper styles, format as you type, the slash menu, the selection bubble, code block chips, margin chips, quiet saving and hiding the toolbar while typing. Evidence is in [progress](PROGRESS.md#ui-u3).
  - The undo, code-block, focus and typing-budget gates pass, checked by `ui_shortcuts` and `tests/ui_editor.py`.
  - The desktop checks were done by hand on the interactive desktop: Hindi Phonetic composition, Narrator on the toolbar, slash menu and bubble, high contrast, and 150 % and 200 % scaling.
  - Deferred to U6: Checklist in the slash menu and as `[ ] `, Link in the bubble and Link to note in the slash menu.
- [ ] **U4 Sheets instead of dialogs, and Settings** on `ui/u4-sheets-settings`.
  - Built: `Sheet`, confirm and prompt sheets, the Move, Custom font and Note info popovers, inline names in the library, the Export sheet with a live preview, and the Settings page. Evidence is in [progress](PROGRESS.md#ui-u4).
  - The export, keyboard and dark-mode gates pass, checked by `tests/export_ui.py` and `tests/ui_sheets.py`.
  - Removing the dialogs from `Paperly.rc` moves to U7, because classic still uses them.
  - Tick U4 after the desktop checks: Narrator on the sheets, Settings and inline names; high contrast; 150 % and 200 % scaling; dragging a note to a notebook and a chapter in Export with a real pointer; and the fade under Full motion.
- [ ] **U5 Study and spaced review** on `ui/u5-study-review`.
  - Built: schema v6 with its verified `.v5-backup`, the Study panel, revision on the page, scheduling, and Review with its sidebar row. Evidence is in [progress](PROGRESS.md#ui-u5).
  - The four exit gates pass, checked by `migration_test`, `schedule_test` and `tests/ui_study.py`.
  - Classic keeps its Revision mode dialog until U7. The Ribbons and Today rows arrived in U6.
  - Tick U5 after the desktop checks. The main one is Narrator during revision: focus stays out of the page, but scan mode may still read covered text from Rich Edit. Also Narrator in the Study panel and Review, high contrast, and 150 % and 200 % scaling.
- [ ] **U6 New features.** Nine features, each on its own branch.
  - [ ] Smart paste, on `ui/u6-smart-paste`. Built; evidence is in [progress](PROGRESS.md#ui-u6). Tick it after the desktop checks: paste a real answer copied from Claude and from ChatGPT, look at the toast in light, dark and high contrast, and hear Narrator read it.
  - [ ] Copy for AI, and Copy as Markdown in the note row menu, on `ui/u6-copy-for-ai`. Built. Tick it after the desktop checks: paste a copied note into Claude and ChatGPT, open the row menu by hand, and look at the bubble in dark.
  - [ ] Checklists, with `[ ] ` and the slash menu, on `ui/u6-checklists`. Built. Tick it after the desktop checks: Narrator on an item and its box, high contrast, and an exported EPUB in a reader.
  - [ ] Note links and backlinks, with Link in the bubble and Link to note in the slash menu, on `ui/u6-note-links`. Built. Tick it after the desktop checks: Narrator on the `[[` list, on a link and on “Linked from”, high contrast, and links in an exported EPUB in a reader.
  - [ ] Pin and Today, with their sidebar rows and Ribbons, on `ui/u6-pin-today`. Built. Tick it after the desktop checks: Narrator on a pinned row and the Today row, high contrast, the row menu and the notebook menu in Settings by hand, and AltGr+P on a keyboard where it types a letter.
  - [ ] Sort Inbox, on `ui/u6-sort-inbox`. Built. Tick it after the desktop checks: Narrator going through a few notes, high contrast, the Sort button and the notebook cards by mouse, and 150 % and 200 % scaling.
  - [ ] Ctrl+Tab and back/forward, on `ui/u6-ctrl-tab`. Built. Tick it after the desktop checks: Ctrl+Tab on a real keyboard, Narrator reading the rows, high contrast, and 150 % and 200 % scaling.
  - [ ] Version history with differences, on `ui/u6-version-history`. Built. Tick it after the desktop checks: Narrator on the list, the summary and the changes, high contrast, the list and buttons by mouse, and 150 % and 200 % scaling.
  - [ ] Automatic backups, on `ui/u6-auto-backups`. Built. Tick it after the desktop checks: a day of normal use with the real 60 seconds, a OneDrive folder chosen in the dialog, Narrator on the settings and the toast, high contrast, and 150 % and 200 % scaling.
- [ ] **U7 Feedback, first run, cleanup and release.** Steps 1–6 are built, each on its own branch cut from the one before. Evidence is in [progress](PROGRESS.md#ui-u7).
  - [ ] Undo toasts, on `ui/u7-undo`. Built. Tick it after the desktop checks: Narrator reading the toast, and Undo by mouse after removing a notebook.
  - [ ] Save error banner, on `ui/u7-save-banner`. Built. Tick it after the desktop checks: Narrator announcing it once, high contrast, and 150 % and 200 % scaling.
  - [ ] Empty states, on `ui/u7-empty-states`. Built. Tick it after the desktop checks: Narrator, high contrast, and the action buttons by mouse.
  - [ ] First-run welcome, on `ui/u7-welcome`. Built. Tick it after the desktop checks: a real new profile where Ctrl+Alt+N is free, so the card shows its keycaps; Narrator through the cards; high contrast.
  - [ ] Keyboard sheet and Settings section, on `ui/u7-keyboard`. Built. Tick it after the desktop checks: Ctrl+/ on a keyboard where `/` is on another key, Narrator on the list, dark and high contrast.
  - [ ] Quick Note, on `ui/u7-quick-note`. Built. Tick it after the desktop checks: Keep on top over other programs, the notebook menu by mouse, Open in Paperly from Ctrl+Alt+N, Narrator, high contrast, and 150 % and 200 % scaling.
  - [ ] Delete the old UI. Waits for the open desktop checks of U0–U2 and U4–U6, because classic is the way back until then.
  - [x] Release. Version 1.0.0 went out on 23 December 2026, with both interfaces and unsigned, before the desktop checks and the qualification list in the [plan](docs/UI-REBUILD.md). Those stay open.

## Phase Eight / Release qualification in progress

- [x] Build per-user x64 Setup with uninstall, both shortcuts, portable archive, inventory, hashes, [release notes](packaging/RELEASE-NOTES.md) and [recovery guide](packaging/README.md#recover-after-reinstall-or-transfer).
- [x] Exercise isolated upgrade, backup, remove, reinstall, restore and export. Verify blocked migration, retry and newer-schema refusal. See [results](PROGRESS.md#phase-eight).
- [ ] Complete the [compatibility matrix and unassisted tasks](packaging/CHECKLIST.md) and Phase 7 reference checks on the candidate.
- [ ] Obtain publisher signing access after qualification. Verify signatures, repeat tests on the same signed artifact and archive final measurements before release approval. Publication is separate.

## Phase Seven · Qualify efficiency · In progress

- [x] Retain local Phase 6 and 7 traces for startup, typing, search, switching, large edits, idle and export. Compare matched builds and investigate regressions.
- [x] Profile the earlier 110.73 ms search p95. Reduce broad-query reads and verify ranking, pagination, Trash filtering and snippet destinations.
- [x] Qualify 200 fixed-size search, edit and save cycles in each of Full, Off and simulated pressure. Check immediately interrupted animations, resize, minimize, concurrent export edits, cancellation and post-close integrity.
- [x] Repeat recovery, text fidelity, native accessibility and format checks on the candidate. Verify the portable package and temporary installation.
- [ ] Review the [timed report](out/phase-seven-lab/endurance.md) after 30 minutes minimized and eight awake hours. Inspect growth since warm-up, late spikes, handles, GDI and GPU counters. Require complete.json for each run.
- [ ] Complete [§§06–07 and 29](Paperly-Architecture.md#section-29) on the reference setup. Collect 20 reboot-cold samples, physical shortcut and key-to-present timings, WPR/WPA startup, allocation, file and blocked-thread attribution. Repeat at 150% DPI, with a screen reader and with the specified competing apps.
- [ ] Confirm live accessibility and motion checks below. Record any exceptions and the release decision for this exact build.

## Phase Six · Export · Done locally

- [x] Add the save barrier, private revision snapshot, bounded staging, isolated helpers, progress, cancel, shutdown and safe publication with Retry and Save As.
- [x] Add current note, selected notes and notebook order, temporary reorder, format defaults and study questions. Warn for detached questions and missing PDF glyphs.
- [x] Compare UTF-8 TXT bytes after reopen for LF and CRLF, including tabs, Unicode, blank lines, trailing spaces, final newline and chapter separators.
- [x] Verify PDF previews against saved pixels, both paper sizes and themes, selectable phrases, wrapped code and 26 chapter destinations across two contents pages.
- [x] Validate EPUB packaging, semantic markup, split chapters and reflow. Pass EPUBCheck and local Kindle conversion and inspect the converted text.
- [x] Confirm snapshot consistency under reorder, edits and Trash. Test blocked save, locked destination, partial write failure, cancellation and quit. Check the 100-note, 5 MiB job against 220 MiB.
- [x] Stage, archive and verify the x64 package, shortcuts, Phase Five reopen and installed export journeys. See [§28](Paperly-Architecture.md#section-28) and [the report](PROGRESS.md#phase-six).

## Export release qualification

- [ ] Check Arabic copying and spacing through desktop PDF viewers. PDFium reordered one mixed-script sample during extraction. Recheck physical reader layout, Narrator and high-contrast export controls on the release hardware.

## Phase Five · Interruptible motion · Done

- [x] Add Follow Windows, Full, Reduced and Off, with persistent settings and runtime changes.
- [x] Add highlight sweeps, destination cues, focus and sidebar slides, forward and reverse turns, creation and notebook header effects. Keep Quick Note instant.
- [x] Bound a single viewport bitmap to 12 MiB and release it and the timer on completion or interruption.
- [x] Verify six rapid selections with a held writer, queued input, a large note, immediate typing, resize, minimize, synthetic DPI, simulated pressure and rendering failure.
- [x] Verify all modes and record paint, dispatch, allocation and cleanup traces over 200 edited switches per build. Check another 200 complete turns and the Phase Four upgrade in a temporary install.
- [x] Stage the x64 ZIP and verify its files and both shortcut targets.

## Live motion qualification · §§15, 27 and 31

- [ ] On physical hardware, repeat keyboard, mouse and precision touchpad navigation, highlight, ribbon, creation, sidebar and focus actions. Move a turning note between monitors at different DPI values. Check legibility, direction, caret, first visible text and input continuity.
- [ ] Repeat the timing workload on the reference laptop with compositor tracing. Investigate occasional long dispatch and completion samples recorded in [progress](PROGRESS.md#phase-six).

## Phase Four · Organize and retrieve · Done

- [x] Upgrade existing libraries to v5 after publishing a backup. Backfill and validate the FTS5 title and paragraph indexes.
- [x] Add a paged sidebar, notebook creation and removal, manual titles, note and notebook ordering, moves, style previews and defaults.
- [x] Add cancellable word, prefix and literal search with title and body scopes, snippets, Trash filtering and block destinations.
- [x] Implement ribbons, heading outline, margin questions, revision mode, detached context, reattachment, undo and revision restore.
- [x] Verify ordering and paging over a stable snapshot, indexing after moves and Trash changes, and ribbon placement after 100 inserted paragraphs.
- [x] Measure 25 indexed results and switching to editable 64 KiB notes on a 10,000-note snapshot. Test rapid queries during a move and deletion with the writer temporarily locked.

## Reference hardware

- [x] Record local startup process I/O counters, warm capture, existing-process dispatch, typing and idle results in [PROGRESS.md](PROGRESS.md).
- [ ] Build with x64 MSVC and run the reference workload in §06–07, including per-file startup tracing and reboot-cold samples.

## Phase One · Capture

- [x] Create the CMake build, pin SQLite, and embed the native application manifest.
- [x] Implement normal launch, Quick Note, and optional global hotkey routing.
- [x] Implement the Inbox, draft identity, Unicode autosave, restore, Retry, and Save Copy.
- [x] Create per-user shortcuts and stage the alpha.
- [x] Verify 100 capture cycles, simultaneous activation, occupied-hotkey capture, held-write recovery, Save Copy, and Retry.
- [x] Record local warm and idle measurements and inspect Release imports.
- [ ] Run reference-device performance qualification and attach its evidence.

## Phase Two · Durable editing · Done

The [§24 durability exit gate](Paperly-Architecture.md#section-24) passed on x64 Debug and Release on 16 December 2026. Manual editor qualification remains open under §§22 and 25.

- [x] Carry forward the Phase One schema as a migration fixture and verify backup and restore of committed WAL data.
- [x] Migrate the fixture in staging to ordered blocks with stable IDs and block-local UTF-16 caret positions.
- [x] Wire the verified backup and transactional live upgrade into startup. Open and save notes through the v2 block tables.
- [x] Restore the legacy visual scroll line and capture a block anchor on the next save.
- [x] Track the selected edit range, preserve block IDs through split and merge, and rebase spans.
- [x] Connect bounded semantic undo and redo, composition reconciliation, and pre-edit checkpoints for oversized replacements.
- [x] Persist save receipts and verify replay, edits after dispatch, and rollback.
- [x] Add version previews, restore as a new revision, Trash, online backup, and validated staging restore.
- [x] Run randomized semantic edits and process-crash tests at the save, upgrade, and restore boundaries.
- [x] Reject damaged note data before publishing a restore. Check live notes, Trash and preservation of the previously active library.
- [x] Save caret and scroll changes without adding content revisions. Test stale positions and a locked writer followed by new typing.
- [x] Check Save Copy through the standard English file picker and run a 1 MiB, 10,000-paragraph round trip on the compatibility build.
- [x] Build x64 Debug and Release, pass both CTest suites and all six Windows harness modes in each, and verify staged shortcuts.
- [x] Profile large pastes, reopening and undo on x64. Record load, selection, undo and save acknowledgement timings.
- [x] Time the native text load, layout during caret placement, scrolling and SQLite COMMIT separately. Reduce initial text load and selection latency.
- [x] Check the 1 MiB mixed-script fixture against the 4 MiB history limit and enforce 100 groups. Recover the exact prior revision after oversized replacements. Prevent stale replacements after a failed checkpoint.
- [x] Confirm bulk paste inside an existing selection, the following insertion point, surrounding text, wrap transitions, undo and redo.

## Implemented follow-ups

- [x] Extract the save decisions, pending switch and generation tracking from `App` into a testable session controller. Keep Rich Edit messages and layout in the Windows adapter.
- [x] Offer **Recover as new note** for revision conflicts, keeping the newer original intact.
- [x] Add keyboard Find within the active note using Ctrl+F, F3, Shift+F3 and Escape. Keep library-wide indexing in Phase Four.
- [x] Apply partial undo and redo through the affected Rich Edit range. Add session-scoped theme, typeface and ruled paper controls.

## Phase Three · Writing surface

- [x] Add paragraph alignment, heading levels, lists and nesting, quotes, code, bold, italic and highlight. Retain formatting across undo, autosave, migration and version restore.
- [x] Add Inbox defaults and optional note overrides for ink, paper, body face and cursive title. Preserve missing personal faces and display a readable fallback.
- [x] Measure visual lines and test wrapped ruling, neutral code, zoom and high-contrast suppression. Add font previews, focus mode, narrow layout and window placement.
- [x] Verify Unicode clipboard round trips with CRLF, code paste, tab indentation, source metadata, keyboard dismissal and reopen.
- [x] Run the local 64 KiB idle and 1 MiB native editor scenarios and record scroll and typing traces.
- [x] Verify Paperly version metadata, shortcut targets, previous profile discovery, and active-library precedence.
- [x] Measure five-minute idle CPU, sample peak memory for 1 MiB paste and editing, and check warm startup and Quick Note activation on the local laptop.
- [x] Inspect the twelve native editor samples for wrapping, rules, code, mixed scripts and selection at 100–200% editor zoom. Check the accessible name via MSAA.
- [ ] Measure actual key-to-present latency and complete the live checks below before signing off §25.

## Manual editor qualification · §§22 and 25

The current display uses 100% scaling. The automated tests cover native rendering at four zoom levels and simulated composition messages. The live checks below still require access to the interactive Windows desktop.

- [ ] Verify composition and one-step undo with Hindi Phonetic. Confirm that provisional text stays outside autosave.
- [ ] Verify Narrator announces the editor, selected text, keyboard focus, formatting state and save errors. Complete a keyboard-only capture and reopen.
- [ ] Check the ruled surface visually at each supported DPI with mixed scripts, selection and high contrast.
