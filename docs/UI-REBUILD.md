# Paperly UI/UX rebuild — phase-by-phase plan

Dec 19, 2026 · @Yashwardhan Verma

## Summary

Paperly gets a new interface in eight phases, U0 to U7. Only the window chrome is rebuilt; the editor, storage, export helpers and motion code stay. Every phase ends with a working build that passes the existing test suites, so you can stop after any phase and ship.

The screens are on the design canvas: [Paperly UI/UX redesign](https://claude.ai/artifact/7tFBztGKymnzmpE2213WRM). Section numbers like §06 refer to `Paperly-Architecture.md`.

**What changes**

- The classic menu bar, the sidebar’s search form and its paging buttons, the five header buttons and every `DIALOGEX` box in `Paperly.rc`.
- `layout()` in `main.cpp` and the native controls in `panels.cpp`, which today are placed with fixed pixel maths.
- New: Ctrl+K search and commands, a custom title bar, a rich note list, typing shortcuts, sheets instead of dialogs, a Settings page, spaced review, and the features in phase U6.

**What stays**

- Rich Edit, `editor_document`, the semantic undo history and the save barrier.
- SQLite and the store worker. The schema has been v6 since U5, the rebuild's only migration.
- The export helpers (`pdf.exe`, `epub`, `txt`), the motion overlay, activation and the global hotkey.
- The §13 palette, which is already good. The redesign adds an accent colour and a few surface tones.

**Guardrails for every phase**

- **No new UI runtime.** No WinUI 3, XAML Islands, WebView2 or Electron. They would break the §06 gate of 50 MiB private working set for a normal note at idle.
- **Native controls, custom painted.** Keep a real HWND (ListView, Toolbar, Button, Edit) for anything a person can focus or click, and paint it with custom draw or owner draw. Focus, keyboard, accessibility and virtualisation then come from Windows. Paint from scratch only the title bar, scrims and margin chips.
- **Budgets hold.** Quick Note p95 ≤ 150 ms in an existing process, key-to-present p95 ≤ 32 ms, search p95 ≤ 200 ms, note switch p95 ≤ 180 ms, idle CPU < 0.2 % of one core. Measure each phase against the Phase 8 build with `tests/efficiency.py` and `tests/capture.py`.
- **Quick Note stays instant.** The editor takes input before any new chrome is created or painted.
- **Keyboard parity.** Every mouse action has a key path. Narrator reads every new control by name, role and state. High contrast uses system colours.
- **One escape hatch.** `writing.ini` gets `[Editor] chrome=new|classic` from U0 to U6, so the old UI can come back if a phase misbehaves. U7 deletes it.

## How to run each phase with Claude Code

One phase is one branch and one Claude Code session, the way phases 0–8 were built. Give it this doc, `HANDOFF.md`, §§13–15 of the architecture and the canvas board for that phase.

1. **Plan.** Claude Code reads the phase, lists the files it will touch and the tests it will add, and waits for your OK.
2. **Build behind the flag.** New chrome runs when `chrome=new`. `chrome=classic` must still start and pass every existing suite.
3. **Verify.** Run `python tests/verify_x64.py`, the phase’s new UI journey, and the efficiency comparison against `out/phase-eight-x64/Paperly.exe`.
4. **Record evidence.** Save traces and screenshots under `out/ui-uN-evidence/`. Add a section to `PROGRESS.md` and tick the phase in `TODO.md`.
5. **Look at it.** Run the app at 100 %, 150 % and 200 % scaling, light, dark and high contrast, then compare with the canvas board. Fix visual gaps before the exit gate.

Prompt to start a phase:

```text
Read docs/UI-REBUILD.md, phase U<n>, plus HANDOFF.md and Paperly-Architecture.md §§13–15.
Work on branch ui/u<n>-<name>. Keep chrome=classic working.
First give me a plan: files to change, new files, tests to add, risks. Wait for my OK.
Then build it, run tests/verify_x64.py and the phase exit checks, and write evidence to out/ui-u<n>-evidence/.
Do not add WinUI, XAML Islands, WebView2 or any new runtime. Native controls with custom draw only.
```

Export this doc as Markdown into the repo as `docs/UI-REBUILD.md` so Claude Code can read it.

## Design tokens and shared pieces

All colours, sizes and type live in one `src/win/theme.h` table; no other file calls `RGB()`. High contrast replaces every colour with a system colour.

| Token | Light | Dark | High contrast | Used for |
| --- | --- | --- | --- | --- |
| `mica` | #ECEAE2 | #1B1C1A | `COLOR_WINDOW` | Title bar, sidebar, fallback when Mica is off |
| `surface` | #F7F5EE | #20211F | `COLOR_WINDOW` | Note list, panels, sheets |
| `paper` | #FFFDF7 | #232422 | `COLOR_WINDOW` | Editor background |
| `rule` | #E8E3D5 | #33362F | none | Ruled lines, dividers |
| `ink` | #22241F | #EDEAE0 | `COLOR_WINDOWTEXT` | Text |
| `inkSecondary` | #5A5E55 | #B4B5AC | `COLOR_WINDOWTEXT` | Meta, counts, hints |
| `accent` | #2B54C4 | #8FB0FF | `COLOR_HIGHLIGHT` | Primary button, selection, focus |
| `onAccent` | #FFFFFF | #10142A | `COLOR_HIGHLIGHTTEXT` | Text on accent |
| `ribbon` | #9A6216 | #E9BC70 | `COLOR_HOTLIGHT` | Ribbon marks |
| `highlight` | #FCE7A1 | #6B5318 | `COLOR_HIGHLIGHT` | Authored highlight |
| `success` | #3E7A4F | #7CC48F | `COLOR_WINDOWTEXT` | Saved tick |
| `danger` | #B3261E | #FFB4AB | `COLOR_WINDOWTEXT` | Save errors, delete |

**Sizes in DIP.** Spacing 4, 8, 12, 16, 24, 32. Radius 6 for controls, 8 for rows and cards, 10 for surfaces, 12 for sheets. Row height 32 in the sidebar, 36 for the primary button, 46 for the toolbar, 44 for the title bar.

**Type.** Chrome uses Segoe UI Variable Text, falling back to Segoe UI: 17 semibold for headings, 13.5 for body, 12 for meta, 11.5 caps for section labels. Content fonts are unchanged: Segoe Print 19 on a 32 DIP rule, Segoe Script titles, Consolas or Cascadia Mono 13.5 for code.

**Shared pieces, built once in U0 and reused everywhere**

| Piece | File | What it does |
| --- | --- | --- |
| `Theme` | `theme.h/.cpp` | Resolves tokens for light, dark and high contrast; replaces the colours in `palette()` |
| `Canvas` | `canvas.h/.cpp` | Rounded fills and strokes, text with ellipsis, icons, focus rings, on one cached back buffer per control |
| `Icons` | `icons.h` | About 35 stroke icons as path data at 16 and 20 DIP; no image files |
| `Commands` | `commands.h/.cpp` | One table of every command: id, title, keywords, shortcut, enabled check, handler |
| `Popup` | `popup.h/.cpp` | Non-activating popup for menus, the slash menu, the selection bubble and toasts |
| `Sheet` | `sheet.h/.cpp` | In-window modal panel over a scrim, with a focus trap, Esc and Enter |
| `Uia` | `uia.h/.cpp` | Names, roles and states for owner-drawn parts; announcements for status changes |

## Phase U0 · Foundations

U0 builds the shared pieces and settles one open question by measurement: which renderer draws anti-aliased chrome inside the memory budget. Nothing visible changes yet.

**Build**

1. `Theme` with the token table above. Move every colour out of `palette()` in `main.cpp` into it. Read `AppsUseLightTheme` and `SPI_GETHIGHCONTRAST` as today, and handle `WM_SETTINGCHANGE` for live switching.
2. A renderer spike, recorded as an architecture decision record. GDI `RoundRect` has jagged corners, so compare two options on rounded rectangles, icons and text:
   - **GDI+** (`gdiplus.dll`): anti-aliased paths, small footprint, no GPU device.
   - **Direct2D DC render target + DirectWrite**: best text and colour emoji, but loads a heavier stack. §03 says Direct2D stays optional and starts lazily.
   - Pick the one that keeps the §06 gate (≤ 50 MiB private working set for a normal note at idle) with at least 4 MiB headroom. Keep plain GDI as the fallback for remote sessions and render failures, as §03 requires.
3. `Canvas` on the chosen renderer, with one back buffer per control that is reused and freed on hide.
4. `Icons`: about 35 stroke icons (plus, search, inbox, clock, ribbon, question, trash, settings, sort, more, bold, italic, highlight, list, checklist, quote, code, link, export, pin, calendar, undo, check, close, chevrons and others).
5. `Commands`: move every `AppendMenuW` id into one table. Menus, accelerators, the palette and the toolbar all read from it.
6. `Uia`: extend the existing `nameControl()` helper to set role and state on owner-drawn controls. Add `announce(text)` using `UiaRaiseNotificationEvent`, keeping the current `EVENT_OBJECT_NAMECHANGE` as fallback.
7. The `chrome=new|classic` flag in `writing.ini`.

**Exit gate**

- [ ] New `theme_test.cpp` in CTest checks every text and background pair: ≥ 4.5:1 for text, ≥ 3:1 for focus rings, in light and dark.
- [ ] The renderer decision record lists private working set, private commit, startup time and Quick Note p95 for each option.
- [ ] Every command in the menus exists in `Commands`, checked by a test that walks the menu handles.
- [ ] `chrome=classic` passes every existing suite unchanged.

## Phase U1 · Title bar, no menu bar, Ctrl+K

U1 gives the biggest visible change for the least risk: the menu bar goes, and every command moves into one search box. Canvas boards 1, 2 and 3.

**Build**

1. **Custom title bar.** Handle `WM_NCCALCSIZE` so the client area covers the caption but keeps the resize border, then call `DwmExtendFrameIntoClientArea`. Set `DWMWA_SYSTEMBACKDROP_TYPE` to Mica on Windows 11 22H2 and later; elsewhere paint `mica`. In `WM_NCHITTEST` return `HTCAPTION` for empty title bar space and `HTMINBUTTON`, `HTMAXBUTTON` and `HTCLOSE` for the caption buttons, so the Snap Layouts flyout still works. Paint caption buttons at Windows 11 sizes (46 × 44 DIP). Handle the maximised border offset and per-monitor DPI changes.
2. **Remove the menu bar.** Call `SetMenu(nullptr)`. Keep the HMENUs for right-click menus and the ⋯ overflow buttons. Accelerators stay the same. Alt or F10 alone opens the palette in command mode.
3. **Ctrl+K palette** (board 3). A `WS_POPUP` window owned by the main window: a native EDIT for the query and an owner-data ListView for results. Results come from the existing `Panels::run()` reader thread and generation check. Groups: Notes (25, more on scroll), Commands from `Commands`, Notebooks.
4. **Simpler search choices.** The user picks Everything, Titles, Note text or Exact characters. These map to the current scopes and to `SearchMode::literal`. Prefix matching on the last word is automatic while typing, so “Prefix” is no longer a choice.
5. **In-note find bar.** Replace `FindTextW` with a slim bar at the top of the paper: query, “3 of 12”, previous and next, match case, close. F3, Shift+F3 and Esc work as today.
6. **Title bar search pill** opens the palette. Typing `>` in it shows commands only; `#` filters by notebook.

**Remove**: `CreateMenu` bar setup in `main.cpp`, `FindTextW` and its `findWindow_` message loop handling.

**Exit gate**

- [x] Every command in `Commands` can be found and run from the palette, checked by a test that walks the table.
  - `ui_commands` walks the table. `ui_palette.py` finds all 83 commands the palette offers and runs two.
- [x] Search p95 to first 25 hits stays ≤ 200 ms on the 10,000-note benchmark; stale results applied to the UI stay at zero.
  - Release p95 was 32.5 ms, with no stale results.
- [ ] Snap Layouts, Aero Snap, double-click to maximise, drag between monitors at different DPI and the system menu (Alt+Space) all work.
  - The hit tests and the maximise button pass.
  - The flyout, Alt+Space and dragging between monitors at different DPI still need the desktop.
- [ ] Narrator reads the palette as a search box with a results list and announces the result count.
  - The MSAA names and roles pass, and the count goes through `Uia::announce`.
  - Listening to Narrator is still to do.

**Status (20 December 2026).** U1 was built on `ui/u1-titlebar-palette`, with evidence in [progress](../PROGRESS.md#ui-u1). Deviations:

- The title bar is painted opaque `mica`, with no DWM backdrop.
- Ctrl+N stays Quick Note, so New note is Ctrl+Shift+N.
- The palette shows one row per note.
- The classic `FindTextW` and menu code stay for `chrome=classic`.

## Phase U2 · Sidebar and note list

U2 is the largest phase: the combo box, list box and nine buttons in `panels.cpp` become a sidebar and a rich note list. Canvas boards 1, 2 and 4.

**Build**

1. **Sidebar** (232 DIP). An owner-drawn ListView in report mode with no header. Fixed rows: New note (primary), Inbox, Today, Recent, Ribbons, Review, Trash. Then a “Notebooks” label with +, then one row per notebook with its cover colour and note count, then Settings at the bottom. Drag a notebook to reorder it.
2. **Note list** (300 DIP). An `LVS_OWNERDATA` ListView. Each row is 3 lines: title, a 2-line snippet, then date and ribbon or question counts. Pinned notes sit at the top under a small “Pinned” label.
3. **Paging becomes scrolling.** Keep the keyset cursors from `library.cpp`. When the visible range comes within 10 rows of the end (`LVN_ODCACHEHINT`), fetch the next 50.
4. **Data.** Extend `browse()` to return a snippet (the first 140 characters after the title), `updated_at`, and counts of ribbons and questions. Compute these in the reader transaction; never on the UI thread.
5. **Actions on a row.** Enter opens. F2 renames in place. Delete moves to Trash with an Undo toast. Ctrl+Shift+↑/↓ reorders. Drag a row onto a sidebar notebook to move it. Right-click gives Open, Rename, Move to…, Pin, Copy as Markdown and Move to Trash.
6. **Trash** uses the same list, with Restore and Delete forever in the row menu and Empty Trash in the header ⋯.
7. **Responsive widths.** ≥ 1180 DIP: sidebar, list and editor. 860–1179: the sidebar becomes a 56 DIP icon rail (board 4). < 860: the list becomes a drawer (Ctrl+O). Quick Note shows none of them.

**Remove**: `booksBox`, `bookMenu`, `modeBox`, `scopeBox`, `resultsList`, `matchInfo`, `previousHits`, `nextHits`, `openHit`, `hideLibrary`, and the 20-item popup in `showInbox()`.

**Exit gate**

- [x] Note switch p95 ≤ 180 ms to an editable 64 KiB note on the 10,000-note benchmark (`tests/library_ui.py`).
  - Release p95 was 54.1 ms, measured by `tests/ui_library.py benchmark`.
- [x] Scrolling from the top to the bottom of 10,000 notes holds the typing and dispatch budgets, and private commit grows < 5 MiB.
  - Dispatch p95 was 6.9 ms and typing p95 4.9 ms.
  - Commit grew 2.15 MiB.
  - Snippets are kept only within 300 rows of the view.
- [x] Keyboard only: reach, open, rename, move, reorder, pin and trash a note.
  - Pin arrived in U6, on Ctrl+Alt+P.
- [x] Narrator reads a row as “Collections Framework, Java Notes, today 9:41, 1 ribbon, 2 questions”.
  - The accessible name adds “, open” for the open note.
  - The time follows the locale.
- [ ] High contrast shows system colours and a visible focus rectangle on every row.
  - This needs the desktop.

**Status (20 December 2026).** U2 was built in the same tree as U1, with evidence in [progress](../PROGRESS.md#ui-u2). Deferred:

- To U4–U6: the Today, Ribbons, Review and Settings rows, Pin, Pinned and Copy as Markdown in the row menu. U3 added Copy as Markdown for a selection or a whole note.
- Drag to reorder or move. The keyboard equivalents work.
- The plan's “Remove” list, which waits until `chrome=classic` retires.

## Phase U3 · Editor chrome and easier writing

U3 makes writing need fewer clicks: formatting happens as you type, and the toolbar becomes optional. Canvas boards 1, 7 and 8.

**Build**

1. **Format toolbar.** A native Toolbar with custom draw, reading `Commands`. Buttons reflect the current selection (bold on, role Heading 2) from `EN_SELCHANGE`. When narrow, low-use buttons move into ⋯.
2. **Paper styles.** One “Aa Paper” menu replaces five View menu toggles. Presets: Notebook (Segoe Print, ruled, cursive title), Clean (Segoe UI, plain), Study (handwriting, ruled, wide margin), Night (dark paper). Each preset writes the existing appearance token, so no schema change. “Make default for this notebook” stays.
3. **Format as you type.** At the start of a paragraph: ` #  ` ` ##  ` ` ###  ` headings, ` -  ` or ` *  ` list, ` >  ` quote, ` [ ]  ` checklist (after U6), ```` ``` ```` then Enter for code. Inline: `**bold**`, `_italic_`, `==highlight==`. Each conversion is a semantic edit in `editor_document`, so Ctrl+Z right after it restores the typed characters in one step. Never runs inside code, during IME composition (`composing_`), or when Settings turns it off.
4. **Slash menu.** Typing `/` at the start of a paragraph or after a space opens a small list at the caret (`EM_POSFROMCHAR`): Heading 1–3, List, Checklist, Quote, Code, Ribbon, Question, Link to note, Today’s date. Typing filters it; Enter applies; Esc leaves a literal `/`.
5. **Selection bubble** (board 8). After a mouse selection, a small non-activating bar appears above it: Bold, Italic, Highlight, Link, Ribbon, Ask a question, Copy as Markdown. Ctrl+. opens it from the keyboard. It never takes focus from Rich Edit.
6. **Code block chrome.** A language label and a Copy button at the block’s top right. Copy uses `CF_UNICODETEXT` with CRLF, as the clipboard contract in §14 requires.
7. **Margin chips.** The “R” and “?” buttons become 28 DIP owner-drawn buttons with a ribbon icon and a “?” disc, named for Narrator.
8. **Quiet saving.** The footer shows “Saved”. “Saving…” appears only after 400 ms. Errors move to the banner in U7.
9. **Hide toolbar while typing** (setting, on by default). After 2 s of typing the toolbar fades; moving the mouse or pressing Alt brings it back. Reduced and Off motion hide it without a fade.

**Exit gate**

- [x] One Ctrl+Z after any autoformat restores the literal characters; redo reapplies it.
  - `ui_shortcuts` checks every block and inline shortcut, the code fence and the slash cuts in the model; `tests/ui_editor.py` repeats them in the window.
- [x] Hindi Phonetic composition never triggers autoformat or the slash menu; provisional text stays out of autosave.
  - The journey sends the composition messages: no conversion, no slash menu, and a save during composition writes nothing new.
  - Typing with the real Hindi Phonetic keyboard was checked by hand on the desktop.
- [x] The slash menu and bubble never open inside code blocks, never steal focus, and close on Esc and on typing elsewhere.
- [x] Key-to-present p95 ≤ 32 ms with the toolbar visible and with it hidden.
  - Measured by `tests/ui_editor.py benchmark` as dispatch and as input to the editor's paint; the private desktop cannot time presentation, as with `tests/capture.py`.
- [x] Undo groups and history limits (100 groups, 4 MiB) behave as before.
  - `ui_shortcuts` holds exactly 100 groups after 201 shortcuts; `surface_test` and `migration_test` pass unchanged.

**Status (20 December 2026).** U3 is done. It was built in the same tree as U1 and U2 and committed with them; the desktop checks (Hindi Phonetic, Narrator, high contrast, 150 % and 200 % scaling) were done by hand. Evidence is in [progress](../PROGRESS.md#ui-u3). Deviations:

- Paper presets fit the existing token: Study is Segoe Print, ruled, with print titles and a 96 DIP margin; Night is ruled Segoe UI on the dark theme, and leaving Night returns to Follow system.
- The language after ```` ``` ```` is not stored; the code chip's label is detected from the code, or reads “Code”.
- Enter at the end of a heading starts a plain paragraph.
- The code chip shows on the block with the caret and the block under the pointer, not on every visible block.
- Quick Note keeps its toolbar in the page header, without Ribbon and Question.
- Checklist, Link and Link to note wait for U6.
- Copy as Markdown, listed under U6, landed here for a selection and for a whole note. U6 still adds tasks, links as `[[Title]]` and Copy for AI.
- Until U4's Settings page, View in ⋯ holds Show format toolbar, Hide toolbar while typing and Format as you type.

## Phase U4 · Sheets instead of dialogs, and Settings

U4 removes every `DIALOGEX` box from `Paperly.rc`. Each one becomes an in-place edit, a small popover or a sheet inside the window, all themed in dark mode. Canvas boards 5 and 11.

| Today (`Paperly.rc`) | Becomes | Notes |
| --- | --- | --- |
| `IDD_NAME` rename, create notebook | Inline rename in the list (F2); new notebook row in the sidebar | No modal at all |
| `IDD_MOVE` | “Move to…” popover with a filter box, plus drag to the sidebar | Shows the destination style preview, as §02 asks |
| `IDD_PERSONAL` writing font | Part of the Paper style menu: “Custom font…” | Font list is still enumerated only when opened |
| `IDD_SOURCE` | Note info popover: source, created, edited, words, versions | Source still stored separately from the text |
| `IDD_REVISION` | Version history view (U6) | Restore still creates a new revision |
| `IDD_REVIEW` | Revision in place and the Study panel (U5) |  |
| Export 400 and 420 | One Export sheet with a live preview (board 5) | The Save As picker stays the real Windows dialog, as §14 requires |
| View menu, Quick Note shortcut menu, File › Back Up and Restore | Settings page (board 11) |  |

**Build**

1. `Sheet`: a scrim painted over the window, a 12 DIP-radius panel holding native controls, a focus trap, Esc to cancel, Enter for the default button. Fades in 120 ms under Full motion, appears instantly otherwise.
2. Dark mode for native controls: `SetWindowTheme(h, L"DarkMode_Explorer", nullptr)` for scroll bars and lists, `DarkMode_CFD` for edit and combo boxes, plus `WM_CTLCOLOR*` brushes from `Theme`. Use only documented calls.
3. **Export sheet.** Scope as one choice (This note, Selected notes, Whole notebook). Chapters as a checklist you can drag to reorder. Format as three cards that say what each is for. Options change with the format. The preview renders the current page through the existing preview path, refreshed 300 ms after the last change.
4. **Settings page**, a full view in the content area, with sections: Appearance (theme, default paper style, zoom), Writing (format as you type, hide toolbar while typing, word wrap), Quick Note (global shortcut, open in Inbox or a chosen notebook), Motion (Follow Windows, Full, Reduced, Off), Library (location, back up now, automatic backups, restore, open data folder), About.

**Exit gate**

- [x] `tests/export_ui.py` drives the new sheet and still checks the real Save As picker, sharing violations and cancel.
- [x] Every sheet can be finished keyboard-only; Esc always returns focus to where it was.
- [x] No white dialog appears in dark mode anywhere, checked by screenshots of each sheet in both themes.
  - `tests/ui_sheets.py screens` reads the panel and field pixels. Revision mode (U5), Version preview (U6) and the Study panel's controls (U5) are still the classic ones.
- [ ] `Paperly.rc` holds only the manifest, version resources, \`IDD\_REVIEW\` (removed in U5) and \`IDD\_REVISION\` (removed in U6).
  - Moved to U7: `chrome=classic` still uses these dialogs. `chrome=new` opens only those two.

**Status (22 December 2026).** U4 is built on `ui/u4-sheets-settings`. The desktop checks (Narrator, high contrast, scaling, and dragging with a real pointer) are open in [TODO](../TODO.md#ui-rebuild--plan); evidence is in [progress](../PROGRESS.md#ui-u4). Deviations:

- Classic keeps its dialogs until U7, as it kept its menus in U1.
- Editing waits while the Export sheet is open. The notes are copied again only when the selection or order changes; a format option only renders again.
- Confirmations that were message boxes are sheets too. U7 still turns some of them into Undo toasts.
- Sheets use Windows 11's own corner radius instead of 12 DIP; on Windows 10 their corners are square.
- Automatic backups came in U6. The notebook Quick Note opens in, and the Keyboard section, came in U7.
- Settings offers Notebook, Clean and Study for new notebooks. Night is the dark theme, so it is the Dark choice.

## Phase U5 · Study and spaced review

U5 moves revision onto the page itself and adds spaced review, so questions come back on the day you are about to forget them. It also lands the one v6 migration that U6 needs. Canvas boards 4 and 10.

**Build**

1. **Schema v6 migration**, following the existing pattern in `migration.cpp`: publish a verified `.v5-backup`, then one transaction. All of v6 lands here, so there is a single upgrade and a single backup (see the schema section below).
2. **Study panel** (320 DIP, right side). Tabs: Outline, Ribbons, Questions. A “Needs placement” card lists detached questions with Reattach to caret and Remove, replacing the `marksList` buttons.
3. **Revision in place.** The editor turns read-only. Each answer paragraph is covered by a painted paper slip drawn by the motion overlay window, so Rich Edit’s text is untouched. Space reveals, ← and → move, Esc ends. The panel shows the question, progress and Reveal.
4. **Spaced review.** After Reveal, four buttons: Again, Hard, Good, Easy (keys 1–4). Scheduling is a small SM-2 variant: Again sets the interval to 1 day and lowers ease by 0.2; Hard multiplies the interval by 1.2; Good by ease (starts at 2.5); Easy by ease × 1.3. Ease stays between 1.3 and 3.0.
5. **Review in the sidebar** shows how many questions are due. Opening it starts a session across all notebooks, oldest due first, capped at 30 per session with “Continue” for more.
6. Revision mode without scheduling still works on one note, as today.

**Exit gate**

- [x] `migration_test.cpp` upgrades every v1–v5 fixture to v6, verifies the `.v5-backup`, and refuses a newer schema as today.
- [x] Review state survives question edits, detach, reattach, undo, version restore, Trash and restore.
- [x] Deleting a question removes its review row; exports are unchanged.
- [x] A 200-question review session holds the typing and memory budgets; no answer text is ever drawn before Reveal.

**Status (22 December 2026).** U5 is built on `ui/u5-study-review`. The desktop checks (Narrator during revision and Review, high contrast, scaling) are open in [TODO](../TODO.md#ui-rebuild--plan); evidence is in [progress](../PROGRESS.md#ui-u5). Deviations:

- Each question has a stable `review_key`. Undo, redo and version restore bring back text and marks but never take back a grade: the state with more reviews wins.
- Slips are opaque child windows above the editor, not a drawing in the motion overlay. They are placed before each editor paint, and revision ends if one cannot be made.
- The note list steps aside during revision, because its snippets can show an answer. In a narrow window the Study panel docks under the page.
- Never-reviewed questions are due at once, after the overdue ones. First intervals are 1, 2, 3 and 6 days for Again, Hard, Good and Easy.
- Again and Hard use fixed steps on the first review; Easy also raises ease by 0.1.
- Review reads an answer from the library only when it is revealed. A code answer is its whole code block.
- Grades are saved in a queue of their own, so they never wait for the editor's save. A grade that fails to save brings its question back.
- Classic keeps its Revision mode dialog (`IDD_REVIEW`) until U7. The Ribbons and Today rows arrived in U6.

## Phase U6 · New features

U6 adds nine features chosen for how Paperly is used: capture from AI chats and the browser, study notes, interview prep and lists. Each is its own small branch and can ship alone. Canvas boards 7–12 and 14.

| Feature | Why it is worth it | Storage | Size |
| --- | --- | --- | --- |
| Smart paste from AI chats | Answers copied from Claude or ChatGPT arrive as Markdown; today they paste as raw `#` and ```` ``` ```` | None | S |
| Copy as Markdown, Copy for AI | Send a note back to an AI chat with headings and code intact | None | S |
| Checklists | Shopping lists and to-dos, named in §01 | Block kind `task` with `attr_json` `{"done":true}` | M |
| Note links and backlinks | Study notes refer to each other (“see HashMap”) | Link span with target note id | M |
| Pin and Today | Keep 3–5 notes at hand; one dated journal note a day | `notes.pinned_at` | S |
| Sort Inbox | Quick Notes pile up; file them in seconds | None | S |
| Version history with differences | See what changed before restoring | None (reads revisions) | M |
| Automatic backups | Durability without sync or accounts | Files on disk | S |
| Ctrl+Tab and back/forward | Jump between the 2–3 notes you are working across | In memory | S |

**Build notes**

1. **Smart paste.** On Ctrl+V, if the text has Markdown structure (a fenced block, or two or more lines starting with `#`, ` -  `, ` >  ` or ` 1.  `), convert it to blocks and spans through the same path as typing shortcuts. Show a toast “Formatted from Markdown · Undo”; Undo gives plain text in one step. Ctrl+Shift+Alt+V always pastes plain. Code fences keep every character, as §14 requires.
2. **Copy as Markdown.** Title as `#`, headings, lists, quotes, ```` ``` ```` code with language, `==highlight==`, `- [ ]` tasks, links as `[[Title]]`. “Copy for AI” adds one line with the notebook and source. Available on a note, a selection and in the bubble.
3. **Checklists.** ` [ ]  ` or the slash menu makes a task. Clicking the box or Ctrl+Shift+Enter toggles it as one undo step. Done items show struck through in `inkSecondary`. Exports: TXT `[ ]` and `[x]`, EPUB and PDF a box glyph.
4. **Note links.** `[[` opens a title search popup; Enter inserts a link span holding the note id, so renames never break it. Ctrl+click or Enter on a link opens the note, as §14 asks for intentional activation. A “Linked from” footer below the last block lists backlinks. A link to a trashed note shows struck through.
5. **Pin and Today.** Pin from the row menu or Ctrl+Alt+P (Ctrl+Shift+P is the command list); pinned notes sit at the top of their notebook. Today (Ctrl+D) opens or creates a note titled like “Sat 19 Dec 2026” in the notebook chosen in Settings (default Journal), caret at the end.
6. **Sort Inbox** (board 9). One Inbox note at a time, large. Keys 1–9 move it to a notebook, P pins, Del trashes, → skips. Shows “4 of 12” and ends on “Inbox is empty”. One notebook is marked “suggested”: the one holding the most FTS matches for the note’s five rarest words, computed on the reader thread.
7. **Version history** (board 12). Versions grouped by day with time and size change. Selecting one shows it read-only with differences against now: added text underlined in `success`, removed text struck in `danger`. Diff by block id first, then words inside changed blocks; blocks over 64 KiB show “changed” without word detail. Restore creates a new revision, as today.
8. **Automatic backups.** Once a day, 60 s after launch on a low-priority thread, run the existing online backup into `%LOCALAPPDATA%\Paperly\Backups`. Keep 7 daily and 4 weekly copies. Settings can point it at any folder, such as a OneDrive folder, which gives an off-device copy without building sync. Typing pauses the backup step loop; it never runs during Quick Note capture.
9. **Ctrl+Tab** shows the last 8 notes while Ctrl is held. Alt+← and Alt+→ move through notes opened this session.

**Exit gate**

- [x] Smart paste round-trips: copy as Markdown, paste back, and the blocks, spans and code bytes are identical. (Except paragraph alignment and marks inside code; see below.)
- [x] Checklist state and link targets survive save, reopen, undo, version restore, backup and restore, and all three export formats.
- [x] Renaming or moving a linked note keeps every link; backlinks update within one save.
- [x] An automatic backup on the 10,000-note library adds no typing latency over the §06 gate and passes the existing restore validation.

**Status (23 December 2026).** Smart paste is built on `ui/u6-smart-paste`, Copy for AI on `ui/u6-copy-for-ai`, checklists on `ui/u6-checklists`, note links on `ui/u6-note-links`, Pin and Today on `ui/u6-pin-today`, Sort Inbox on `ui/u6-sort-inbox`, Ctrl+Tab with back and forward on `ui/u6-ctrl-tab`, Version history on `ui/u6-version-history`, and automatic backups on `ui/u6-auto-backups`. All nine are built; their desktop checks are open. Build order: smart paste, Copy for AI, checklists, note links, Pin and Today, Sort Inbox, Ctrl+Tab and back/forward, version history, automatic backups. Evidence is in [progress](../PROGRESS.md#ui-u6). Deviations so far:

- The round trip keeps text, roles, list depth, marks and code. Markdown has no form for paragraph alignment or for marks inside code, so those are not carried. Links come back as links only in the library they were copied from.
- Copy as Markdown now escapes characters that would read as formatting, and uses `<em>`, `<strong>` and `<mark>` where markers cannot work, such as half a word.
- Paperly marks its own copies on the clipboard. Its Markdown always formats when pasted, even one word; its plain text and code never do.
- Numbered lines keep their number as text, because there is no numbered list role. Tables, links, rules and `` `inline code` `` keep their characters. Headings 4–6 become Heading 3.
- Text whose only structure is `# ` lines and that looks like code stays plain, so a commented script is not turned into headings.
- Format as you type also switches smart paste. Pastes over about 512,000 characters stay plain, so the undo history can hold them.
- The title goes in as `#` only with Copy for AI. Copy as Markdown leaves a typed title out, so its round trip stays exact.
- Copy for AI names Inbox like any notebook. For a selection its line also names the note.
- A row copies the last saved version of its note, without opening it.
- `[x] ` also works and makes a done item. Checklist items nest, up to the same depth as lists.
- The PDF box is drawn, because the packaged fonts have no matching pair of box characters. Text copied from the PDF does not say whether an item is done.
- Exports show the box only; done items are not struck through there.
- `chrome=classic` shows and ticks checklist items but has no command to make one.
- “Linked from” is a strip fixed under the page, not a footer after the last block, because Rich Edit has no room after its text. It is hidden without backlinks and in Quick Note, Focus and revision.
- A link keeps the words it was made with. After a rename it still opens the right note, Copy as Markdown writes `[[New title|old words]]`, and TXT writes the title after the words.
- `[[Title]]` pasted from anywhere else stays text, because a title does not say which note is meant.
- Links are not made in Quick Note, in code, inside another link or across paragraphs. The Link command on linked text removes the link.
- In EPUB and PDF a link to a note in the same export leads to its chapter; other links are only underlined.
- `chrome=classic` draws links and keeps them through edits, but cannot make or open them, and does not strike through a link to Trash.
- Pin is Ctrl+Alt+P, chosen by the user, because U1 gave Ctrl+Shift+P to the command list. Ctrl+Alt is AltGr on some keyboards; where the right Alt key with P types a letter, it still does.
- Each pinned row shows a pin and the word “Pinned” instead of one “Pinned” label above the group, because the rows are one list of equal heights. Pins keep the notebook's own order and are reordered among themselves. Recent shows the pin but keeps its order.
- Today creates the Journal notebook on its first use, and the note at once, with the date as its title. The arrow keys pass the Today row; Enter or a click opens the note.
- Today finds its note by title in its notebook, so a renamed one is not found and Ctrl+D starts another. Restoring a library sets the notebook back to Journal.
- `chrome=classic` lists pinned notes first too, without a mark, and has neither command.
- Sort Inbox opens from a Sort button beside the Inbox heading, the Inbox menu and the command list. It has no shortcut of its own.
- Undo last (Ctrl+Z) takes back every step made since the page opened, in order. An undone move returns the note to its old place in Inbox.
- Keys 1–9 are the first nine notebooks in sidebar order. A suggested notebook further down is offered as 0, and M opens the list of all of them.
- The suggestion looks at the note's first 300 distinct words. It leaves out common English words and any word found in 200 or more paragraphs, and counts only notes already in a notebook. With nothing alike, nothing is suggested.
- After skips the page ends on “That was the last note”, with the number left and a button to go through them again. “Inbox is empty” is said only when it is.
- The card shows the note as plain text, up to about 20,000 characters. The board's “from Ctrl Alt N” is left out, because the library does not record how a note was made.
- Ctrl+Tab puts the open note first and chooses the one before it. While the session has fewer than 8 notes, the ones used last in the library fill the list. Ctrl+Shift+Tab goes the other way. Letting go of Ctrl opens the chosen note.
- “Switch note” in the command list opens the same list without Ctrl held, for the arrows, Enter, Esc or a click.
- Windows keeps Ctrl+Esc for Start, so with Ctrl held Esc opens Start, which also closes the list.
- Back and forward work as in a browser: opening another note drops what was ahead. They pass over notes in Trash. A new note counts once it is saved. All of it is forgotten when Paperly closes.
- Version history saves the open note first, so “now” is what is on the page. The size is in characters against the note now.
- “Added” means added since that version, and “removed” means removed since. Restoring undoes both.
- A paragraph that moved shows as removed in one place and added in the other. A paragraph with little left of its old words shows whole, the old one and then the new one.
- The same words in another style, such as bold or a ticked item, get a dotted underline. The board has no mark for that. Another title, paper, source, ribbon or question is only named in the line above the text.
- So that an underline means one thing, links on this page are not underlined and done items are not struck through.
- When a comparison would take too long, the rest is marked by whole paragraphs, not words.
- Restore asks nothing, because the text it replaces is kept as a version.
- The daily copy is named after its date and the PC, so two PCs can share a OneDrive folder. Each removes only its own old copies.
- “7 daily and 4 weekly” counts copies, not calendar days: the newest 7, then the last one of each of the 4 weeks before them. Time away from Paperly never removes a copy. An old one goes only after a new one has passed its checks.
- While Paperly stays open it looks again every hour, so a new day gets its copy without a restart. A session shorter than a minute makes none.
- The copy waits until no key has been pressed for a second. Quick Note stops it, and it starts over afterwards.
- A library with no notes is not copied, so starting over never pushes good copies out.
- The `Backups` folder is created. A chosen folder that is not there is not, since its drive may only be unplugged. Paperly says so once a session and in Settings, and tries again every hour.
- Classic makes no daily copy.

## Phase U7 · Feedback, first run, cleanup and release

U7 finishes the edges people notice, deletes the old UI, and qualifies Paperly 0.9.0 the same way 0.8.0 was qualified. Canvas boards 6, 13 and 14.

**Build**

1. **Undo toasts instead of confirmations.** Move to Trash, Move to notebook, remove notebook and Sort Inbox actions show “Moved to Trash · Undo” for 6 s at the bottom of the window. Confirmations stay only for what cannot be undone: Empty Trash, Delete forever, Restore library.
2. **Save error banner.** A failed save shows a banner above the paper until it is fixed: “Couldn’t save. Your text is safe in this window.” with Retry and Save a copy…. It replaces today’s status text and `retry_`/`copyFile_` buttons, and is announced once to Narrator.
3. **Empty states** with one action each: empty notebook (New note, tip: Ctrl+K), no search results (try Exact characters), empty Trash, nothing due in Review (next due date).
4. **First-run welcome** (board 13): three short cards on one sheet. Ctrl+Alt+N for Quick Note from anywhere; pick a paper style; Ctrl+K finds anything. Skippable, shown once (`writing.ini` `[Editor] welcomed=1`), never shown in Quick Note.
5. **Keyboard sheet** (Ctrl+/): every shortcut from `Commands`, searchable.
6. **Quick Note** (board 6): notebook picker in its title bar, “Keep on top” pin, Done (Ctrl+Enter) as the one primary button, “Open in Paperly”.
7. **Delete the old UI**: the `chrome` flag, the classic menu code, the old `Panels` controls, the remaining dialogs, and their tests.

**Status (23 December 2026).** Items 1–6 are built on `ui/u7-undo`, `ui/u7-save-banner`, `ui/u7-empty-states`, `ui/u7-welcome`, `ui/u7-keyboard` and `ui/u7-quick-note`, each cut from the one before. Item 7 and the release wait for the open desktop checks of the earlier phases, because `chrome=classic` is the way back until then. Evidence is in [progress](../PROGRESS.md#ui-u7). Deviations:

- Removing a notebook still asks one question, because it has to know where the notes go. The toast then undoes either answer, and the notebook comes back with its notes, order and paper. No schema change.
- Ctrl+Z runs a toast's Undo only while the library has the focus. In the page it undoes typing, as always.
- The welcome shows only over an empty library, so an upgrade never sees it. No paper is chosen in advance: Start writing without a choice changes nothing. A chosen paper becomes the default of Inbox, and Night also sets the dark theme.
- When Ctrl+Alt+N could not be registered, the welcome's first card points to Settings instead of naming a shortcut that does not work.
- The Keyboard section of Settings opens the sheet, so there is one list. Shortcuts cannot be changed there, apart from the Quick Note one.
- Quick Note's title bar has only Close. Choosing a notebook there is for that note; the one it opens in is chosen in Settings. A chosen notebook that is removed falls back to Inbox, and Undo brings the choice back.
- Open in Paperly gives the window the library's own size and place and stays on the note. Ctrl+O does the same.
- Keep on top lasts for that Quick Note and is not remembered.
- In a narrow Quick Note, Open in Paperly leaves the footer; it stays in the palette and on Ctrl+O.

**Release qualification**

- [ ] Every §06 gate on the reference laptop, compared with 0.8.0 using `tests/qualify.py` and `tests/compare_builds.py`.
- [ ] Endurance: ≤ 5 MiB retained growth between cycles 20 and 200, with GDI and USER object counts flat.
- [ ] Accessibility: a full capture-to-export journey with Narrator, keyboard only, and high contrast, at 100–200 % and across monitors with different DPI.
- [ ] Upgrade from an installed 0.8.0 library through the v6 migration, then restore its backup.
- [ ] Signed Setup and portable ZIP, as in `packaging/CHECKLIST.md`.

## Schema v6, risks and order of work

**Schema v6** lands once, at the start of U5, after a verified `.v5-backup`. It matches the v5 tables in `src/store/migration.cpp`.

```sql
-- Pin (U6)
ALTER TABLE notes ADD COLUMN pinned_utc TEXT;            -- NULL = not pinned
CREATE INDEX notes_pinned ON notes(notebook_id, pinned_utc) WHERE pinned_utc IS NOT NULL;

-- Spaced review (U5): stored on the anchor row so it moves with the question
ALTER TABLE anchors ADD COLUMN review_key INTEGER NOT NULL DEFAULT 0;  -- stable identity of a question
ALTER TABLE anchors ADD COLUMN due_utc TEXT;              -- NULL = never reviewed
ALTER TABLE anchors ADD COLUMN interval_days REAL NOT NULL DEFAULT 0;
ALTER TABLE anchors ADD COLUMN ease REAL NOT NULL DEFAULT 2.5;
ALTER TABLE anchors ADD COLUMN reviews INTEGER NOT NULL DEFAULT 0;
ALTER TABLE anchors ADD COLUMN lapses INTEGER NOT NULL DEFAULT 0;
CREATE INDEX anchors_due ON anchors(due_utc) WHERE question = 1;

-- Grades travel with each saved version
ALTER TABLE revisions ADD COLUMN review TEXT NOT NULL DEFAULT '';

-- Note links (U6): kind 3 is already SpanKind::link, so the table is not rebuilt.
CREATE INDEX spans_link ON spans(value) WHERE kind = 3;

-- Checklists (U6): no change. blocks.kind TEXT gains 'task'; done state in attr_json {"done":true}.
```

The save path rewrites anchor rows from `EditorDocument`, so the review columns travel through the in-memory annotation struct and the `revisions.review` text, or a save will reset them. U5’s exit gate checks this.

**Risks**

| Risk | Where | Guard |
| --- | --- | --- |
| Custom title bar breaks Snap, maximise or DPI moves | U1 | `chrome=classic` fallback until U7; test on two monitors at different scaling |
| Owner-drawn controls lose Narrator support | U2, U3 | Native HWNDs with custom draw; a Narrator check in every exit gate |
| New renderer costs memory or startup time | U0 | Measured decision record; create it lazily after the editor accepts input |
| Autoformat surprises people | U3, U6 | One-step undo, never in code or IME, a Settings switch |
| Review state lost on save | U5 | Carry fields through `EditorDocument`; round-trip test |
| Scope grows past a release | U6 | Each feature is its own branch; 0.9.0 can ship without any of them |

**Order of work.** U0 to U4 run in sequence because each builds on the last. U5 must land before U6, because it carries the v6 migration. U6’s nine features can then go in any order. U7 closes the release.

*Diagram: U5 carries the v6 migration, so it lands before U6 (build order · 8 phases, v6 migration in U5)*

Every box ends with a green build that can ship; the U6 features are independent of each other.
