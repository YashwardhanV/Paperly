# Paperly

**Windows application architecture and phased build guide**

Design specification 1.0 · 4 December 2026 · C++20 · Windows x64

Paperly is a general-purpose notebook and text saver. A person should be able to open it, paste a sentence and close it without naming a file. The same note can grow into a handwritten-looking notebook with code examples and export as a well-aligned PDF, reflowable EPUB or plain text.

**Reference scenario.** An 8 GB Windows laptop already has Chrome, Claude and ChatGPT open. Optimize for the moment the user launches Quick Note and pastes, for the first keystroke after returning from another app, and for the memory the notebook occupies between those actions.

**Status.** This is a build specification. Numerical limits are proposed acceptance targets. Windows benchmarks, device compatibility and renderer proofs belong to the phases below. The proposed reference release is an offline, per-user, Windows 11 x64 desktop app.

**Implementation status / 18 December 2026.** [Phase 8](#section-30) has an unsigned Windows x64 candidate. The [release checklist](packaging/CHECKLIST.md) tracks clean-account testing, signing and unassisted tasks. [Phase 7](#section-29) endurance review and reference qualification remain open. See the [handoff](HANDOFF.md), [results](PROGRESS.md#phase-eight) and [remaining tasks](TODO.md).

## Contents

**Product and runtime**

- [01 · Product contract](#section-01)
- [02 · Everyday flows and edge cases](#section-02)
- [03 · Technical decisions](#section-03)
- [04 · Runtime boundaries and ownership](#section-04)
- [05 · Launch, activation and idle behavior](#section-05)
- [06 · Memory and responsiveness budgets](#section-06)
- [07 · Performance lab and regression policy](#section-07)

**Editor, storage and interaction**

- [08 · Document model and edit transactions](#section-08)
- [09 · Native editor, paper and scripts](#section-09)
- [10 · Persistent storage and query design](#section-10)
- [11 · Save protocol, recovery and history](#section-11)
- [12 · Search, navigation and study tools](#section-12)
- [13 · Workspace, type and color](#section-13)
- [14 · Input, clipboard and accessibility](#section-14)
- [15 · Motion and interruption](#section-15)

**Output and build engineering**

- [16 · Export jobs and sharing](#section-16)
- [17 · Fixed-page PDF](#section-17)
- [18 · Reflowable EPUB and plain text](#section-18)
- [19 · Build system and dependency boundaries](#section-19)
- [20 · CMake scaffold and engineering controls](#section-20)

**Phased delivery and acceptance**

- [21 · Build sequence and evidence](#section-21)
- [22 · Phase 0 / Retire the hard risks](#section-22)
- [23 · Phase 1 / Ship the capture loop](#section-23)
- [24 · Phase 2 / Make editing durable](#section-24)
- [25 · Phase 3 / Build the writing surface](#section-25)
- [26 · Phase 4 / Organize and retrieve](#section-26)
- [27 · Phase 5 / Add interruptible motion](#section-27)
- [28 · Phase 6 / Publish the three formats](#section-28)
- [29 · Phase 7 / Qualify efficiency](#section-29)
- [30 · Phase 8 / Package, upgrade and release](#section-30)
- [31 · Release acceptance matrix](#section-31)

**Implementation appendices and sources**

- [32 · Implementation appendix / Schema and save contracts](#section-32)
- [33 · Implementation appendix / Build presets](#section-33)
- [34 · Implementation appendix / Failure and resource limits](#section-34)
- [35 · Engineering references / Windows and storage](#section-35)
- [36 · Engineering references / Output and interface](#section-36)

<a id="section-01"></a>

## 01 · Product contract

### What the first release delivers

- **Capture.** Launch into a focused note. Save unnamed text in an Inbox. Resume the previous note and caret on a normal launch. Copy stored text back into any application.
- **Write.** Each note is a continuous, vertically scrolling ruled page. Type searchable text in handwriting-style fonts. Select a conventional reading font, cursive title face or monospace code. Text remains editable in every style.
- **Organize.** Make notebooks, rename and reorder notes, move Inbox items, search across note bodies, jump to headings, and attach a ribbon to a paragraph. A single notebook can contain a shopping list, a journal entry and code.
- **Refine.** Offer optional highlights, margin questions and revision mode. Study controls appear when invoked. A newly opened note contains only a caret and the commands needed to write.
- **Share.** Export a note or an ordered notebook. PDF is for a particular page size, EPUB for adjustable reading width, TXT for reusing the text. Sharing starts with a local file picker.
- **Recover.** Autosave, restore a recent revision, recover a deleted note from Trash and make a portable backup. Provide a visible response to a failed save.

### Boundaries and defaults

Handwriting in this release means typed text displayed using a font. Support a licensed personal handwriting font already installed by the user. Training a font from handwriting samples, freehand stylus capture, OCR, accounts, collaborative editing and cloud sync would each need a separate design. The app owns no background service. Quit releases its process, shortcuts and workers.

Default to local storage, handwriting body style, a light/dark editor that follows the initial system theme, system motion preference, and paper-white PDF export. Users can select always-dark paper independently. Notebook-level font and paper choices inherit from application preferences until overridden. Export theme has its own setting. The user can leave every organizational and study feature unused.

**Definition of success.** The capture, editing, recovery and three export journeys pass the functional tests, and measured release builds meet the budgets on the reference device. An empty-window memory screenshot alone cannot qualify a release.

<a id="section-02"></a>

## 02 · Everyday flows and edge cases

| Action | Expected result | Boundary case |
|---|---|---|
| Launch normally | Open the last note at its saved paragraph, offset and scroll position. | A removed note returns the user to its notebook or Inbox. An empty library opens a blank writing surface. |
| Launch Quick Note | Show a focused empty sheet. The first meaningful edit creates the Inbox entry. | Closing an untouched draft creates no row. Pasting before storage is ready buffers the edit in the active session and shows its unsaved state. |
| Name a note | Suggest the first nonblank line, capped at 80 grapheme clusters for display. Manual titles survive later edits. | An unnamed note with only whitespace may be explicitly saved as Untitled. Renaming changes metadata without altering the body. |
| Organize | Drag a note or choose Move, Move up or Move down. Reorder affects notebook contents and export order. | Moving between notebooks previews the destination style. An explicit note-level style survives the move. |
| Switch notes | Commit pending changes, restore the target caret and give it focus. | If a commit fails, retain the dirty text and offer Retry or Save Copy. Never silently replace a dirty session. |
| Close or quit | Wait for the last save acknowledgement. Restore prior session on next normal launch. | Show an actionable error on disk failure. Exiting with unsaved changes requires a deliberate choice. |
| Find a saved phrase | Show title, notebook and an excerpt. Enter opens at the match. Escape returns to writing. | Empty query shows recent titles. No matches offers title/body scope and literal search. |
| Export a notebook | User selects order, format and appearance, previews, then saves. | Cancel preserves the previous destination. Editing can continue against the live notebook after the export snapshot is taken. |

A Quick Note entered from another application should return focus there on dismissal when Windows permits it. Enter inserts a newline in both windows. Ctrl+Enter saves and dismisses Quick Note. If the application is already open, a second launch activates the existing instance. Opening Quick Note while a normal note is dirty follows the same save-and-switch contract; keep only one editing surface active. Closing Quick Note can restore the previous note.

**Examples used throughout QA.** A pasted address with tabs and an empty final line, an English/Hindi journal entry, and a technical note with a heading, C++ code and a margin question. A feature is complete only when the ordinary text-saving flow still feels simple.

<a id="section-03"></a>

## 03 · Technical decisions

| Decision | Selected implementation | Engineering consequence |
|---|---|---|
| Language and platform | C++20, MSVC, Win32, Unicode, Windows 11 x64. | One native editor process. Use RAII for handles, COM interfaces and database statements. Rust would also be viable; shared editor and loading policy drive this choice. |
| Text input | System Rich Edit in Msftedit.dll. Start with a standard child HWND. | Native selection, caret, keyboard and IME establish the baseline. Put rendering experiments behind an adapter. See §09 and source [1]. |
| Drawing | Win32 for controls and GDI for rules, temporary snapshots and effects. Direct2D remains optional. | Start a graphics device lazily. Maintain a plain-paint path on render failure or remote sessions. [2] |
| Storage | SQLite amalgamation with FTS5, one local database per OS user. | One writer, short transactions, bounded readers, local lookup. Cross-note search, order and backup share the same source of truth. [3–6] |
| PDF | A separate export executable with PangoCairo shaping and Cairo PDF output. | Heavy text-layout dependencies and export peaks live outside the startup process. Prove font embedding, selection and mixed scripts before locking package versions. [9–10] |
| EPUB and TXT | Separate EPUB and TXT helpers with semantic XHTML/CSS, libzip and explicit text encoding. | Per-format wrapping and validation. XML is generated with escaping. ZIP entries use disk-backed sources. [11–13] |
| Build and distribution | CMake presets, Ninja, locked native dependencies, per-user installer and separate symbols. | Reproduce a release from a clean checkout. First release assumes x64. ARM64 is a later qualification target. [17] |
| Execution model | One UI thread, one serialized storage worker, on-demand search and helper processes. | No always-on worker pool, web runtime, tray agent or network startup dependency. Export workers exit on completion. |

**Decision boundaries.** Store content and formatting semantically. Keep application theme, export theme and font resolution separate. Treat a passing reference-device measurement as the evidence for a performance claim. If a backend fails its prototype gate, record the fixture, measured cost, user-visible fallback and replacement candidate in an architecture decision record before adopting it.

<a id="section-04"></a>

## 04 · Runtime boundaries and ownership

| Component | Owns | Inputs and outputs |
|---|---|---|
| Shell / activation | Top-level window, focus, app commands, single-instance activation and current view. | Receives Launch, Capture, OpenNote and Export. Posts immutable completions to the UI dispatcher. |
| EditorSession | One native editor view, active selection, native-to-model map, dirty block set and bounded undo. | Converts edits into block mutations. Accepts a committed revision acknowledgement and find/bookmark destinations. |
| DocumentCore | Note, Block, Span, Anchor, style tokens and export options. | Pure functions for split, merge, rebase, normalized text and order. No HWND, database handle or render device. |
| Store | SQLite writer, migrations, revisions, Trash, backup and checkpoints. | SaveBatch → SaveAck or typed error. Search and snapshot have their own read connections. |
| Paper / Motion | Visible line geometry, brushes and temporary transitions. | Draws viewport rectangles. Does not own note text, change selection or decide when a save succeeds. |
| ExportCoordinator | Destination choice, immutable snapshot, progress, cancellation and final publication. | Starts the child with explicit job metadata. Helper reads only the job input and writes staging output. |
| Platform / diagnostics | Paths, clocks, clipboard, OS settings, UI Automation and trace events. | Supplies narrow injectable interfaces. Release traces contain timings and sizes, never note text. |

Use value types or move-only ownership across subsystem boundaries. A SQLite handle stays on its owning thread. UI objects are used on the UI thread. Worker completions include request ID, note ID and generation. Reject stale view results after a switch; still record a valid save acknowledgement against its original note.

### Write, save and export flow

```mermaid
flowchart TD
    A["Editor session"] --> B["Dirty blocks and generation"]
    B --> C["Single writer"]
    C --> D{"SQLite commit"}
    D -->|Failed| E["Keep draft and offer recovery"]
    D -->|Committed| F["Save acknowledgement"]
    F --> G{"Current generation saved?"}
    G -->|No| B
    G -->|Yes| H["Show saved state"]
    H -->|Export requested| I["Snapshot selected revisions"]
    I --> J["Export helper"]
    J --> K{"Output validated?"}
    K -->|Yes| L["Publish destination file"]
    K -->|No| M["Keep previous destination"]
```

An export requested during an in-flight save records a barrier for the selected content. Capture the first consistent snapshot satisfying that barrier. The queue serializes the snapshot start with the selected revisions so a later edit cannot slip between the chosen revision set and its snapshot. Use a reader-worker handshake: after the writer commits the barrier, start the read transaction and perform its first read before releasing queued later writes. Copy on the reader while the writer resumes. Never hold up foreground input to wait for pagination.

**Backpressure.** Allow one in-flight save and one coalesced pending batch per active session. Keep the newest pending version of each dirty block and its dependent operations. One live search request and one export job may run at a time. Replace obsolete search requests and cancel old work cooperatively. Dispatch a bounded number of results per UI message.

**Shutdown order.** Stop accepting new capture/export requests, resolve dirty state, cancel or explicitly finish a running export, drain outstanding acknowledgements, close readers and writer, release rendering resources, then destroy the window. Never wait for a worker that is synchronously waiting for the UI thread. Process exit releases the registered hotkey.

<a id="section-05"></a>

## 05 · Launch, activation and idle behavior

### Critical path

1. Timestamp entry. Parse a small fixed command set including normal launch and `--quick`. Locate per-user data in LocalAppData. Activate the embedded DPI-awareness manifest and load the minimum UI resources.
2. Acquire a per-user, per-session single-instance mutex. A secondary process forwards a bounded activation message to the primary process over a user-scoped named pipe, then exits after acknowledgement. Wait briefly for a primary that is still starting. After timeout, show a retryable startup error.
3. Create the shell and Rich Edit surface. Apply cached theme and last-window placement from a small, atomically replaced settings file. Clamp an off-screen window to a visible monitor. Give the Quick Note caret focus as soon as input can be retained.
4. Kick storage initialization to the worker. Normal launch loads the previous note and reconciles its saved caret before declaring it ready. Quick launch may accept text into a pending draft while the DB opens. Mark a draft saved only after its first successful commit.
5. After input readiness, load the first sidebar page and optional font metadata for the current style. Defer font enumeration, historical revisions, search reader, preview engine, animation assets and export dependencies until the corresponding command runs.

**Existing-instance activation.** Use a private pipe with a current-user access policy, a bounded message length and an allowlisted command. A second instance sends only a verb and validated arguments. Queue activation behind any pending save barrier; capture input in a pending draft buffer if the commit takes longer than the activation budget. When the global shortcut is taken, expose a configurable alternative. A Start menu Quick Note shortcut launches even when the process has exited.

**Idle contract.** Use the blocking message loop. An edit arms a one-shot save timer. Animation schedules frames only during visible transitions. Search starts after typing a query. Maintenance runs as bounded work after meaningful writes or explicit commands. Minimize tears down optional graphics caches and stops animation immediately. Count sleep and wake separately. First-time database setup and migrations have separate traces.

**Instrumentation.** Mark ProcessStart, ActivationForwarded, ShellPainted, EditorCanAcceptInput, FirstPasteApplied and FirstCommit. For normal launch add RestoredNoteEditable. Time to first paint is a diagnostic; the user-facing launch metric ends when a synthetic keystroke or paste reaches the intended document.

<a id="section-06"></a>

## 06 · Memory and responsiveness budgets

All numbers below are initial engineering gates for Release x64 on the reference machine. MiB means 1,048,576 bytes. Private working set measures resident private pages. Private committed bytes reveal allocations that paging can hide. Record both, plus GPU allocations and child processes during preview/export. [7–8]

| Scenario | Initial gate | Measurement boundary |
|---|---|---|
| Cold Quick Note / warm relaunch | p95 ≤ 1,000 ms cold / ≤ 350 ms warm | Shortcut invocation to first accepted paste. Separate first-ever setup. |
| Existing-process Quick Note / resume | p95 ≤ 150 ms / ≤ 250 ms | Hotkey to editable capture, or foreground activation to first keystroke reflected in the note. |
| Normal note at idle | ≤ 50 MiB private working set; ≤ 80 MiB private committed | 64 KiB note, sidebar visible, 30 s after save, no export. Measure cold and after a longer session. |
| Steady typing / idle CPU | p95 ≤ 32 ms key-to-present; idle < 0.2% of one logical core | 60 Hz display. Sample typing for 60 s and idle CPU for 5 min. Exclude OS-owned cursor blinking from app timer counts. |
| Large active note | ≤ 95 MiB private working set | 1 MiB UTF-8 mixed document, 10,000 blocks; scroll, paste, undo, save. Record transient peaks separately. |
| Search / note switching | p95 ≤ 200 ms to first 25 warm indexed hits; ≤ 180 ms to editable 64 KiB note | 10,000-note dataset. Cold search is measured separately. Count stale search results applied to UI; require zero. |
| Motion / export | ≤ 12 MiB explicit transient pixel buffers; ≤ 220 MiB combined peak private commit in standard export | 1080p display; export a 100-note, 5 MiB text notebook. Measure helper and editor simultaneously. |
| Endurance | ≤ 5 MiB retained private-commit growth between cycles 20 and 200 | Repeat open, edit, search and switch with fixed-sized data. Include handle and graphics resource counts. |

**Planning envelope for 50 MiB.** Start with 18 MiB for native shell, control and runtime, 9 for document and undo, 5 for SQLite caches/statements, 4 for font/layout data, 3 for sidebar/search results, and 11 for allocator variance and unassigned headroom. These allocations guide investigation. Measure actual process totals and identify shared pages separately. Disable speculative caches before shrinking user-visible content.

**Under memory pressure.** Cancel prefetch/search excerpts, release off-screen preview and transition surfaces, keep unsaved edits and foreground typing. Avoid forcing working-set trims just to improve screenshots. At high DPI downscale or skip effects that exceed the byte budget.

<a id="section-07"></a>

## 07 · Performance lab and regression policy

**Reference profile.** Physical Windows 11 x64 laptop, 8 GB installed RAM, 4 logical cores or more, SSD, 1920 × 1080 at 60 Hz. Record exact CPU, OS build, usable RAM, power mode, DPI, graphics driver, executable hash, dependency lock and corpus version. Repeat on an integrated GPU at 150% DPI. Alongside controlled tests, run the user's real scenario with Claude, ChatGPT and Chrome open; record system available memory and competing workload before every run.

### Reproducible scenarios

- Generate deterministic corpora with a fixed seed. Small = 64 KiB note. Large = 1 MiB and 10,000 blocks. Search = 10,000 notes × approximately 2 KiB with a known token distribution. Export = 100 ordered notes totaling 5 MiB. Include Hindi, emoji, mixed direction, tabs, long code, blank lines and anchored questions.
- For first-run-on-device, launch on a freshly created profile. For cold runs, reboot between observations and wait for a defined idle interval. Take at least 20 cold runs across release qualification. For warm relaunch, fully exit and reopen 30 times without rebooting. For hotkey capture, keep one instance running. Keep each category in its own series.
- Drive input through the normal Windows entry points. Use a monotonic clock and app trace markers. Cross-check completion with UI Automation or ETW presentation events. Window paint does not end the readiness timer. Fail the input test if a keystroke or paste routed to the focused editor is dropped. Collect median, p95, max and sample count.
- Sample process private bytes, working set, private working set, handles, threads, GDI/USER objects, app CPU delta and system hard faults. For export collect process-tree totals at the same instants. Use WPR/WPA traces for slow startup, disk reads and blocked UI spans. Use 50 ms process-tree samples during export and capture native high-water counters at phase boundaries. Report sampling resolution alongside peaks. [7–8]
- Run capture after 30 minutes backgrounded, then run 200 switches with edits. Track CPU time divided by elapsed wall time for the single-core idle percentage. Record dropped or delayed input. Compare normal mode, motion disabled and an intentionally constrained graphics path.

**Regression rule.** Fail a release for lost text, a hard gate violation on repeat, or unbounded retained growth. Investigate a ≥ 15% median or p95 regression against the last accepted build on the same rig, even within budget. Save raw measurements, percentile method, trace and build identifier. CI can run functional tests on a VM; numerical certification uses the reference laptop. A memory-pressure run is interpretable only with its starting system memory and background workload recorded.

<a id="section-08"></a>

## 08 · Document model and edit transactions

**Representation.** A notebook owns ordered notes. A note owns ordered blocks with stable 64-bit IDs; use SQLite-assigned committed IDs and session-local temporary IDs with acknowledgement mapping for new rows. A block has one role (paragraph, heading 1–3, list item, quote or code), alignment, list depth and text. A span describes emphasis, strong, highlight or link over a half-open text range. Paragraph questions and ribbons refer to block identity. View state stores a block and an offset, never a pixel position alone.

Store validated UTF-8. In persisted spans and anchors, offsets count UTF-16 code units within a block to match Windows text operations. Specify the unit in field names. Use an adapter to map between UTF-8 bytes, native control offsets and grapheme boundaries. No operation may split a surrogate pair; clamp user-facing cursor and highlight endpoints to grapheme boundaries. Do not normalize the characters of pasted code. Paragraph breaks in the semantic stream represent LF; an empty last block preserves a trailing newline.

### Edit protocol

1. Capture the affected native selection, pre-edit block IDs and composition/undo-group state. Translate a native change into ReplaceRange plus role/span mutations. Native notifications are invalidation signals; they do not supply a complete change log. Verify the changed slice against the previous projection.
2. For IME, keep provisional characters visible and outside durable history. On composition commit, publish one semantic edit. For an ambiguous native change, expand reconciliation by neighboring blocks. If the affected range still cannot be identified, compare the active document with its projection once and record the reconciled edit. Never scan every block on an ordinary keystroke.
3. On split, the left block retains its ID, the right gets a new ID and trailing spans move. On merge, the first surviving block keeps its ID and offsets shift by the left text length. Anchors track their surviving text. Fully deleted anchors become recoverable detached annotations with a short context excerpt, visible in the ribbon/question panel.
4. Apply the edit to the session, assign a monotonic generation, update dirty blocks and schedule save. Record inverse semantic operations including formatting, block IDs and anchors. Group contiguous typing; separate paste, formatting, composition and movement. Undo applies a new change and therefore autosaves.
5. Own one undo history. Disable the control's redundant native history with EM_SETUNDOLIMIT set to zero once semantic undo passes IME tests. Limit semantic history to 100 groups or 4 MiB, evicting oldest complete groups. For an edit exceeding the cap, create a pre-edit on-disk revision before applying it; expose Restore previous version. [1]

**Large inputs.** Qualify editable notes through 4 MiB normalized UTF-8 and 50,000 blocks, whichever limit arrives first. Beyond that offer to split into linked, ordered notes or save the full text to a chosen TXT file. Confirm the split; preserve code lines, order and all characters. Never silently truncate a paste.

<a id="section-09"></a>

## 09 · Native editor, paper and scripts

### Rendering proof that precedes polish

Build a standard Rich Edit child-window prototype for selection, clipboard, keyboard, native text services, IME, Narrator and DPI changes. Test a windowless Rich Edit host using ITextServices/ITextHost if needed for background compositing. The native child owns its paint cycle; painting behind an opaque child is insufficient. Require a working baseline-aligned ruled surface and accessibility before selecting the final adapter. [1, 18]

Derive ruling from **visible visual lines**, including wrapped lines. Enumerate visible line ranges from the active layout, obtain character/line geometry, apply the measured ascent/descent of the actual line, and draw a one-physical-pixel rule below the baseline. Compare native text and overlay coordinates in the same DPI transform. Invalidate old and new rectangles after scroll, reflow, font changes and IME commit. Never allocate a bitmap as tall as the note.

Use a separate margin lane for ribbons and questions. Plain-paper mode is always available. If a prototype cannot reliably composite full-width rules, keep the accessible editor and a ruled margin as a temporary development fallback. The release gate still requires full-width baseline-aligned ruling in the supported handwriting layout. Do not sacrifice native selection or text accessibility to ship a visual effect.

### Fonts and fidelity

- Default candidate: Kalam Regular for handwriting; it covers Latin and Devanagari. Use Dancing Script as the candidate for cursive Latin titles, with Kalam for Devanagari titles; confirm both on a complete page before shipping. Use an installed standard reading face and monospace code face; offer an installed personal font via the picker. Track and ship redistribution notices for every bundled font. [14–15]
- Resolve family per role and fallback per missing script. Store the selected family name plus fallback role. Missing font on restore selects a readable fallback, records the substitution in settings and preserves the original preference.
- Load the chosen handwriting face on demand. An unused font catalog, thumbnail gallery or animation atlas has zero startup allocation. Enumerate alternatives only when the picker opens. Preview with a real paragraph and code sample.
- Apply code indentation as real tabs/spaces; a soft wrap has no stored newline. Use a four-space display tab stop by default. Support keyboard selection across mixed roles, native IME candidate placement and bidirectional text. Code blocks have their own neutral background and no ruling.
- Test across 100%, 125%, 150% and 200% scaling, including moving a live window between monitors. Check English/Hindi mixing, combining marks, emoji sequences, right-to-left selections and glyph fallback. Keep caret and selection visible after reflow. [16]

<a id="section-10"></a>

## 10 · Persistent storage and query design

Use one database in the user's LocalAppData application folder. Resolve the folder through the platform API. Store settings, recovery copies and export staging in separate subfolders. Never place the live WAL database in a synchronized or network folder. Use explicit Backup/Restore for portability. [3–6]

| Table / key | Essential fields and constraints |
|---|---|
| notebooks(id) | title, sort_key, style_json, created_utc, modified_utc. Reserve a stable Inbox row. |
| notes(id) | notebook_id FK, manual_title nullable, derived_title, sort_key, style_override_json, rev, timestamps, deleted_utc nullable. Index (notebook_id, deleted_utc, sort_key, id). |
| blocks(id) | note_id FK, sort_key, kind, depth, align, text_utf8, attr_json (including list type and start number). Index (note_id, sort_key, id). Store code's internal LFs. Bound nesting to 6 levels. |
| spans(id) | block_id FK, from_u16, to_u16, kind, value. Index (block_id, from_u16). Validate endpoints and supported kinds on write. |
| anchors(id) | note_id FK, block_id nullable, at_u16, kind, label, question, detached_context. Enforce same-note ownership. Detached anchors keep note recovery context. |
| view_state(note_id) | caret_block, caret_u16, first_visible_block, line_offset_dip, zoom. Missing anchors fall back to nearest surviving block. |
| revisions(id) | note_id, rev, created_utc, reason, codec_version, payload. Unique (note_id, rev); checkpoint inserts reuse existing snapshot. |
| block_fts(rowid) | FTS5 external-content index over blocks.text_utf8. rowid = blocks.id. Insert/update/delete triggers track old and new text. Join to notes and filter Trash. |
| migrations(version) | applied_utc, build. Keep SQLite user_version in sync. Stable format version for JSON metadata and revision payloads. Add a batch_receipts table and retry fields as specified in §32. |

Use signed integer order keys spaced by 1024. Insert between adjacent keys using a midpoint; on exhaustion, renumber the affected note or notebook in one transaction. Ties sort by ID. Bind user data through prepared statements. Enable foreign keys on each connection, set WAL for the live library, use FULL synchronous on writer/critical commits, and a limited busy timeout on workers. Kick retries to the worker queue. Never block the UI on a busy handler.

Begin with a 2 MiB writer page-cache target, 1 MiB per active reader and mmap disabled; validate the complete process footprint. SQLite cache_size is a suggestion, not a hard memory ceiling. Use disk-backed temporary storage for large sorts. Close idle optional readers. A migration backs up first, verifies free space, runs inside an appropriate transaction, then checks schema, references and index counts before opening the editor for writes. A newer unsupported schema opens read-only or offers a copy.

<a id="section-11"></a>

## 11 · Save protocol, recovery and history

**State transitions.** Clean → Dirty(g) on edit; Dirty → Saving(g) on dispatch. A successful commit of g marks Clean only if the current generation still equals g. If the user typed meanwhile, persist the newer generation next. Saving → Error retains dirty content and enables Retry / Save Copy. An old acknowledgement never clears newer edits.

- Debounce ordinary typing for 600 ms after the last edit, with a maximum 3 s between dispatches while typing continuously. Ctrl+S, note switch, close and export request flush immediately. A Save indicator becomes “Saved” only after SQLite confirms COMMIT. Bound exposure to uncommitted work and make that interval visible.
- A SaveBatch carries note ID, expected DB revision, session generation, changed block/span/anchor operations and title changes. Start a short write transaction, check expected rev, apply mutations plus FTS triggers, increment rev and commit. Conflict rolls back the batch and offers recovery as a new note. No blind last-write-wins.
- New unsaved drafts have an in-memory identity. Assign persistent IDs transactionally and remap subsequent queued references on acknowledgement. Use a unique draft token or deterministic batch ID to detect replay after an uncertain completion. Serialize create, rename, reorder and move with the same writer.
- On disk full, locked file or access denied, report which note is unsaved, allow copy to another location and retry with backoff. On corruption, stop writes, preserve the original and open a recovery flow using a validated backup. Do not attempt automatic destructive repair.
- Capture a history checkpoint before large edits and restoration, plus at most one periodic snapshot per five minutes of dirty work. Retain up to 20 revisions per note with a proposed 100 MiB global history target. Evict oldest ordinary checkpoints first. A single large safety checkpoint may temporarily exceed the history budget. History pruning must never touch live notes.
- Trash is soft deletion. Restore returns to the original notebook or Inbox if the parent disappeared. Purge after 30 days or explicit Empty Trash with confirmation. A notebook-delete prompt gives options to move its notes to Inbox or send the collection to Trash.
- For Backup, use SQLite's online backup API to a new database, run quick_check, verify schema/version and copy settings plus required metadata into a versioned bundle. Restore into staging, run integrity and foreign-key checks, close live connections, preserve the previous library, and atomically switch data only after validation. Never copy just the main file of an open WAL database. [3, 5]

**Crash contract.** The last acknowledged commit reopens intact. Text after that acknowledgement may be pending. Inject crashes before and after commit, during checkpoint, migration, backup and restore; test retry after disk space returns. Recovery diagnostics may include error codes and byte counts, never user text.

<a id="section-12"></a>

## 12 · Search, navigation and study tools

**Search.** Query indexed text using parameter-bound FTS5 MATCH with a generated literal-token expression for ordinary searches. Escape or quote FTS operators used as user text; binding alone does not change MATCH syntax. Prefix matching is explicit. Use the Unicode tokenizer. Show 25 results initially, page additional hits by stable rank and ID, and cancel superseded queries. Return note/block IDs and an excerpt, then resolve the visible match in the editor. Never interpret byte offsets as UTF-16 offsets. [4]

Treat punctuation-sensitive code, file paths and arbitrary substrings separately. Offer literal find within the active note. For exact search across all notes, scan persisted blocks in bounded batches on the worker, support cancellation, report progress and clearly label partial results. Normal word search uses the index. A freshly edited block can be searched locally before its DB save finishes.

**Navigation.** Sidebar shows Inbox, notebooks and recent notes; fetch titles in pages of 50. A note outline derives from heading blocks on demand. Esc closes transient search or annotation panels and returns focus to the previous editor position. Move, rename, reorder and restore are available through the keyboard. Persist selection and scroll using stable IDs with valid fallback after edits.

**Ribbons and margin questions.** Attach a ribbon with an optional name to a paragraph. A question stores prompt, answer-block anchor and order. Revision mode shows the prompt with Reveal answer, Previous and Next actions; it never modifies the source paragraph. A collapsed margin shows accessible indicators at narrow widths. Deleting the anchored material puts the annotation in “Needs placement” with Reattach and Remove commands. Undo restores the original attachment.

**Study export.** The author chooses to omit questions, include them inline, or collect them at the end of each chapter. A wide PDF may additionally use margin callouts. If a callout does not fit its anchor page, place a numbered end-of-chapter entry and a reference at the anchor. EPUB uses semantic asides or chapter-end links. Detached annotations are listed before export so the user can omit or reattach them.

**Acceptance journey.** Paste a shopping list into Inbox, move it, find a word, reopen at the matching line. Then open a Java note, attach a ribbon and a question, insert 100 paragraphs above the answer and find it again. The same results must survive save, close, reopen, notebook reorder and revision restore.

<a id="section-13"></a>

## 13 · Workspace, type and color

**Layout in device-independent pixels (DIP).** At ≥ 1,000 DIP, use a 232-DIP notebook sidebar, flexible editor, and optional 192-DIP annotation panel. At 720–999 DIP, collapse annotations to a margin button; below 720 DIP, make navigation a dismissible drawer and leave the editor full width. A 40-DIP command row holds New, Find and a labeled overflow for less frequent commands. The writing column targets 640–760 DIP with 24–48 DIP gutters. Quick Note opens at roughly 480 × 320 DIP and is resizable.

| Role | Dark scheme | Light scheme / sizing |
|---|---|---|
| Paper / chrome | #20211F / #191A18 | #FAF8F1 / #F0EEE7. Separate surfaces with a 1-DIP edge. |
| Ink / supporting text | #F2EFE6 / #C0C1B8 | #22241F / #50544B. Supporting text carries status and metadata. |
| Rule / ribbon / focus | #3D413B / #E9BC70 / #A6D4FF | #D8D8CC / #845716 / #175EAA. Use outlines and labels alongside color. |
| Body handwriting | 20 DIP, proposed 30–32 DIP baseline interval | Adjust line interval to actual ascent and descent. Tall mixed-script lines may expand. |
| UI / code | System UI at 14 DIP; code at 15 DIP | Code line height about 1.45×. Respect user zoom and Windows text settings. |
| Title / headings | 30 DIP title; 24 and 21 DIP headings | Keep a clear hierarchy in a conventional reading font and personal-font modes. |

High contrast takes its colors from the system. Measure final foreground/background contrast, including selected text, status and focus indicators; target 4.5:1 for normal text and 3:1 for focus boundaries. A handwriting face must be legible across a full page. Apply custom type only to content; UI labels retain the system UI font.

### Workspace navigation

```mermaid
flowchart TD
    A["Normal launch"] --> B["Last active note"]
    Q["Quick Note shortcut"] --> I["Inbox draft"]
    I -->|Continue writing| B
    B --> N["Notebook navigation"]
    B --> E["Endless ruled editor"]
    N --> S["Search results"]
    N --> L["Ordered notes"]
    L -->|Select note| E
    S -->|Jump to match| E
    E --> M["Ribbon and question margin"]
    M -->|Reveal answer| R["Revision mode"]
    E --> X["Export dialog"]
    X --> P["Format preview"]
```

The desktop editor keeps navigation on the left and reading order follows the active text direction. At narrow widths the navigation and annotation panels become dismissible surfaces. Quick Note opens directly to a compact editor. The toolbar exposes title and body role, font, highlight and export through the overflow when space is limited.

**States.** Empty notebook shows one action, New note. Empty note focuses the caret. Saving appears only when a save takes long enough to matter; errors persist. Search makes the current match distinguishable from authored highlights. Focus mode hides chrome while compensating the scroll anchor so the active sentence stays in place. Keep caret location stable when opening or closing side panels. Dark editor and export presets are independent.

<a id="section-14"></a>

## 14 · Input, clipboard and accessibility

| Command | Default input / behavior |
|---|---|
| New / quick capture | Ctrl+N in app; configurable system-wide shortcut while running, proposed Ctrl+Alt+N. Start menu Quick Note works after Quit. |
| Save / finish capture | Ctrl+S flushes. Ctrl+Enter saves and dismisses Quick Note. Enter always inserts a newline. |
| Find / search notebooks | Ctrl+F current note; Ctrl+Shift+F across notebooks. F3 / Shift+F3 move between matches. |
| Paste / paste as code | Ctrl+V reads Unicode text into current style. Ctrl+Shift+V pastes a code block. Commands also exist in Edit menu. |
| Undo / redo / format | Ctrl+Z / Ctrl+Y. Ctrl+B / Ctrl+I toggle inline spans. A role menu applies headings, code, quote and lists. |
| Navigation / focus | F6 cycles navigation, editor and auxiliary panels. Esc dismisses the top transient view. F11 toggles focus mode. |
| Export | Ctrl+Shift+E opens export for the current scope. Present a real Save dialog and keep keyboard focus within it until dismissal. |

**Text saver contract.** Clipboard copy uses CF_UNICODETEXT. Round-trip Unicode characters, tabs, spaces, blank lines, combining sequences and a final logical newline. Canonical internal line endings are LF, Windows clipboard output uses CRLF. Preserve literal quotes and dashes, and make typographic substitutions opt-in. Reject unsupported binary clipboard objects. If a paste exceeds limits, show measured size and offer safe alternatives before inserting. Source URLs are optional explicit metadata. Avoid automatic clipboard monitoring and remote title fetching.

**Accessible by design.** Use native controls wherever possible. For custom navigation, ribbons and drawing surfaces, expose UI Automation roles, names, focus, selection and actions. The actual editable text must remain accessible through text patterns, including caret and selections. Verify a full capture-to-export flow with Narrator, keyboard and a high-contrast theme. Use an accessible progress/status region for saving and errors; announce transitions once, without interrupting every keystroke. [18]

**Input boundaries.** Test IME composition, dead keys, touch keyboard, high DPI and clipboard ownership changes between focus and paste. Route Tab to focus traversal in the shell; in a code block Tab indents and Shift+Tab outdents. Provide F6 and an explicit Leave editor command so this mode cannot trap focus. A document link opens only on intentional activation. Require user action to leave the app for an external web URL.

<a id="section-15"></a>

## 15 · Motion and interruption

Default to Follow Windows. Offer Full, Reduced and Off. Follow Windows maps disabled system animations to Off. Respect high contrast and use a simple instant transition for remote sessions, device loss or resource pressure. An explicit Reduce motion setting retains immediate focus changes. Every action remains understandable with motion off. [2, 16]

| Trigger | Full motion design | Reduced / interruption behavior |
|---|---|---|
| Switch notes | 160–190 ms edge curl, outgoing leaf above the live destination. Fold shadow peaks at 16% opacity. Reverse direction for backward navigation. | Reduced uses an optional 60 ms fade. On typing, pointer down or another navigation, dispose the overlay immediately and deliver input to the committed target. |
| Create note | New sheet slides 16 DIP and settles in 110 ms with ease-out. | Instant focus. Quick Note launches with no entrance animation in all modes. |
| Apply highlight | 140 ms sweep over the selected visible glyph bounds. Final highlight is committed before drawing. | Immediately show the final authored highlight. Never animate on every paint. |
| Locate match / ribbon | One 160 ms tint at the destination, then normal selection or ribbon focus. | Static outline with a visible marker. Repeat only on deliberate navigation. |
| Focus mode / sidebar | 120 ms slide for chrome. Preserve first visible anchor and caret. | Instant layout. Keep editor scroll stable. |
| Open another notebook | Optional 180 ms cover-edge reveal confined to its header. | Skip on first launch, fast switching or reduced mode. Endless vertical scrolling has no page turn. |

**Compositing algorithm.** Capture only the outgoing visible editor area after the old note has a safe save path. Rebind the live editor to the destination first. Draw a noninteractive, nonactivating overlay using the clipped snapshot; approximate the curl with 8–12 vertical strips, a moving edge and a narrow shadow. There is no need for a physics simulation. Geometry uses actual viewport size and DPI. A mid-turn scroll or resize completes the transition immediately.

**Frame and memory controls.** Drive progress from monotonic elapsed time, request at most one pending frame, cap at display refresh or 60 Hz, and stop after completion. Proposed paint budget 4 ms p95 on the reference device; two frames beyond 16.7 ms simplify the next effect. Estimate bytes before allocation as stride × height × number of surfaces, including staging copies. A single 1920 × 1080 BGRA image is roughly 7.9 MiB; two exceed the 12 MiB effect budget. Prefer one snapshot over live content. Render a reduced-size snapshot directly, or skip the effect before allocating an oversized intermediate. No full-document bitmap, looping idle animation or idle frame timer.

**Windows implementation · Phase 5.** View > Motion stores Follow Windows, Full, Reduced or Off in the local editor settings. Full uses a 180 ms turn with ten strips and a peak shadow alpha of 40/255. A direct jump to a search match prioritizes the destination tint. Reduced and Off use the static destination outline and instant layout. The optional fade is omitted. Native Rich Edit keeps focus, the caret and the final selection. The overlay returns HTTRANSPARENT and never accepts activation.

The coordinator uses one top-down GDI bitmap with one extra column for the blend source. It checks (width + 1) × height × 4 before allocation and checks the bitmap's actual stride afterward. A single high-resolution waitable timer runs only for the current effect. The UI thread waits for input or the next deadline. A failed draw disables motion until a preference or display change. Two expensive paints skip the next effect. The implementation uses the existing GDI path to avoid a second graphics device and staging texture.

**Exit checks.** Issue six rapid navigation commands, type during the first frame, minimize mid-turn, change DPI and simulate device loss. Verify the last target, zero lost keystrokes, released temporary surfaces, and no effect timer at idle.

<a id="section-16"></a>

## 16 · Export jobs and sharing

**Scope and options.** Export current note, selection of notes, or ordered notebook. Start with notebook order and allow temporary reordering for this export. Persist explicitly chosen format defaults separately from writing preferences. An export job records locale, book title, optional author, note IDs/order, options version, font policy and a unique job ID.

1. Flush pending selected-note edits. Capture an export request only after their commit acknowledgements. If a save fails, show its error and offer Retry or export explicitly identified last-saved content.
2. A worker opens a short read transaction for a consistent SQLite snapshot. Copy selected metadata, blocks, spans and anchors into a job-local staging database in order, in bounded chunks. End the read transaction as soon as the snapshot is materialized. Record revision IDs. Subsequent edits remain live and cannot change the job.
3. Cap the snapshot read-transaction duration for the qualified 5 MiB case at 2 s. For oversized libraries use a cancellable preparatory step with explicit progress; if a reader pins the WAL beyond a 32 MiB growth guard, stop cleanly and offer retry with a smaller selection. Never keep a live read transaction open through pagination. [3]
4. Start one export helper. Read sequentially from the staged snapshot. The editor receives throttled progress at most four times per second. Cancel signals the helper between blocks, pages and ZIP entries. If it stops responding, terminate only that job and remove its private staging data on cleanup.
5. Write to a unique temporary file on the destination volume, close and validate it, then publish via same-volume replacement after overwrite confirmation. Preview uses the same snapshot and options. If a destination becomes locked, retain the staged result and offer Save As or Retry. Source notes remain independently usable.
6. Success offers Open file and Show in folder. Hand off to the system shell on explicit action. Quit asks whether to finish or cancel a running export. Clean abandoned staging on next successful startup after the editor is ready.

**Export helper isolation.** Link heavy PDF layout/font libraries only to the PDF module in the helper. Use delayed loading or a format-specific module so TXT never initializes PDF rendering. Give the job folder user-only permissions, validate job format and bounds, and use absolute app-owned DLL paths. Export previews run asynchronously and cap page bitmaps. On close, release the preview stack and let the helper exit.

<a id="section-17"></a>

## 17 · Fixed-page PDF

**Page geometry.** A4 starts at 210 × 297 mm, Letter at 8.5 × 11 in. Convert once to PDF points (72 pt/in). Start with 18 mm side and 20 mm top/bottom margins; render header/footer within designated bands. Example: an A4 page with 18 mm side margins has a 174 mm writing width before optional callouts. Default light paper, optional dark screen-sharing preset and independent ruling toggle. The final PDF should contain selectable text.

**Layout and shaping.** Resolve export-safe fonts before measurement. Feed attributed paragraphs to Pango at an explicit 72-DPI PDF context, applying script-aware shaping, bidirectional text, wrap width and role-specific spacing. Draw the same measured lines via PangoCairo to the Cairo PDF surface. Use floating-point point coordinates until emission. A page preview displays the rendered bytes of this export, so display DPI and editor line wrapping cannot alter PDF pagination. [9–10, 19]

- Keep a heading with at least two lines of following body when possible. Keep at least two body lines on either side of a page break for paragraphs ≥ four lines. For impossible combinations on a small usable page, relax widow/orphan constraints before clipping text; ensure forward progress.
- Preserve list nesting, hanging indents, explicit alignment and writing direction. Keep RTL paragraph anchoring correct. Code uses a monospace face and four-space tab stops; wrap long visual lines at the available width with a continuation indent. Stored code is unchanged. Never shrink a whole notebook to fit one long line.
- Pack one page at a time with limited lookahead. For very long code, split at visual lines without breaking a grapheme. Print continuation labels outside selectable code where feasible. Fall back to an end-of-chapter question if the optional right margin cannot hold the callout.
- Each chapter starts on a new page. For notebook contents, do a measurement pass writing chapter/page start offsets to a small disk-backed index, then render with known contents length. Iterate contents pagination if the number of pages changes. Add clickable contents links, chapter outlines and PDF page numbers. Qualify destination targets in two viewers.
- Embed or subset only approved font files. Preflight allowlisted export families including fallback scripts; report substitutions before export. Color emoji rendering and text extraction are separate tests. Use a verified monochrome glyph fallback for unsupported color glyphs. When a required glyph cannot be represented, warn with its location and offer a fallback font.

**Verification.** Test A4 and Letter in both themes. Inspect rendered goldens for descender clipping, headings, code width, Hindi shaping and position of rules. Extract text for exact sample phrases and copy code back out. Preview the actual PDF asynchronously. The Windows implementation uses PDFium in the PDF helper, with one 1,050-pixel-wide page in the editor. Windows.Data.Pdf [19] remains an alternative.

<a id="section-18"></a>

## 18 · Reflowable EPUB and plain text

**EPUB package.** Generate EPUB 3 reflowable content. Write the first ZIP entry as uncompressed mimetype with exactly the ASCII bytes application/epub+zip and no extra field in its local header. Include META-INF/container.xml pointing to the OPF, the OPF package with identifier, title, language, modified timestamp, manifest and ordered spine, a navigation XHTML document and one or more XHTML resources per chapter. The spine order matches the user's export selection. Use safe generated internal paths and stable fragment IDs. [11–13]

**Mapping.** Headings become h1–h3, paragraphs p, nested lists ul/ol/li, quotes blockquote and code pre/code. Emphasis and strong emphasis remain semantic elements. Write language tags and direction when known. XML-escape text, attribute values and metadata separately. Split unusually long chapters at block boundaries, keeping logical order and contents links. A single oversized code block can span resources only at explicit line boundaries with tested continuation markup.

**Layout.** Use relative font sizes and line heights, logical margins and a narrow-screen stylesheet. Body alignment follows the block's reading direction. Avoid absolute positioning, forced A4 dimensions or a ruled background that assumes fixed line height. Code uses pre-wrap plus a tested long-token fallback. Place margin material inline or at chapter end. Expose optional publisher handwriting through embedded licensed fonts and generic fallbacks. Readers may override colors, fonts, line breaks and pagination. Allow device dark mode by default.

**Preview and test.** A lightweight app preview offers narrow/wide text width and larger type using the same semantic blocks and style mapping. Label it “Approximate EPUB layout.” Validate the actual artifact in EPUBCheck and at least two independent reading environments, including the target Kindle import path and a standard EPUB reader. Verify contents navigation, mixed scripts, indentation, fallback fonts and reflow with enlarged text. No exact page count is promised. [11–12]

**TXT.** Default to UTF-8 without BOM with explicit Windows CRLF or portable LF setting. Preserve inline text, tabs, repeated spaces, Unicode sequences, blank lines and trailing logical newline. For one note output only body text. For a notebook emit each chapter title on its own line, a blank line and the note body; ask for an explicit separator preference if the user wants a different layout. Omit decorative syntax and questions by default. An optional appendix adds questions as labeled plain text. Streaming encoder handles newline conversion across buffer boundaries.

**Acceptance.** A strict Unicode fixture round-trips between clipboard, note, reopened note and TXT under the selected newline policy. Unzip EPUB, verify the actual central-directory order and first local header, parse XHTML and OPF, run EPUBCheck, and follow every internal link. No raw filesystem path or author machine username is included in exported metadata.

<a id="section-19"></a>

## 19 · Build system and dependency boundaries

### Repository contract

| Location / target | Responsibility |
|---|---|
| src/core → notebook_core | Pure C++20 blocks, spans, edit operations and snapshot DTOs. No Win32/SQLite includes in public model headers. |
| src/store → notebook_store | SQLite amalgamation wrapper, migrations, FTS triggers, revision codecs and queue. No HWND dependencies. |
| src/win → Paperly | WIN32 executable, manifest, shell, Rich Edit adapter, keyboard, clipboard and optional Direct2D. |
| src/export → paperly_export, txt, pdf, epub | Stage selected revisions, validate job data, generate one format per process and publish locally. |
| tests/{unit,integration,ui,perf,fixtures} | Deterministic data, contract tests, UI driver, traces, export golden inputs and expected checks. |
| cmake, deps, packaging | Presets, pinned dependency manifest/lock, SHA-256 hashes, third-party notices, packaging scripts and per-user installer recipe. |

Use an x64 MSVC developer shell, CMake ≥ 3.25, Ninja and a pinned Windows SDK. Pin the toolchain/compiler, SQLite amalgamation and render/ZIP libraries to exact versions and hashes in the repository after Phase 0 qualification. Compile SQLite with SQLITE_ENABLE_FTS5 and extension loading disabled. Avoid process-global allocator changes before measurement. Use normal dynamic CRT distribution with a tested redistributable strategy. Qualify static or dynamic linkage per dependency license and packaging constraints.

### Proposed commands from a clean checkout

```powershell
cmake --preset win-x64-debug
cmake --build --preset debug
ctest --preset debug
cmake --preset win-x64-release
cmake --build --preset release
ctest --preset release
cmake --install out/release --prefix out/phase-six-x64
```

Check in CMakePresets.json with configure, build and test presets matching these names and directories. Set CMAKE_BUILD_TYPE separately for each Ninja configure preset. A packaging job inspects installed files, resolves runtime DLLs, collects notices and symbols, and signs the release installer with timestamping. Signing credentials stay outside source and logs. [17]

**Distribution checks.** Install and uninstall as a standard user on a clean VM without developer tools. Verify Quick Note shortcuts, offline startup, correct font registration scope, dependency discovery, upgrade of an older database and removal of binaries while retaining user data. Provide an explicit data removal choice. No auto-start registration by default.

<a id="section-20"></a>

## 20 · CMake scaffold and engineering controls

The following outline shows the Phase 6 build order. See the [top-level CMake file](CMakeLists.txt) and [export targets](src/export/CMakeLists.txt) for compiler flags, hash checks and install rules.

```cmake
cmake_minimum_required(VERSION 3.25)
project(Paperly VERSION 0.1.0 LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(CTest)
add_subdirectory(src/store)
add_subdirectory(src/export)
add_subdirectory(src/win)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
```

In src/win define add_executable(Paperly WIN32 ...), apply UNICODE and _UNICODE, embed the per-monitor-v2 application manifest, link paperly_store, paperly_export and required Windows libraries. Load Msftedit.dll from the system directory before creating the control. Link PDF dependencies exclusively into the helper-side PDF module. Add explicit install(TARGETS ...) for the editor and three helpers and rules for resource files, redistributables and notices. Sources are listed explicitly for reproducible reviews.

**Configuration gates.** Debug enables symbols, assertions and selected AddressSanitizer runs. Release enables optimization, linker dead-code elimination and PDB generation; publish symbols separately. Compare link-time optimization on the measurement rig before enabling it. CI treats warnings in first-party code as errors; vendor code builds with its supported flags.

**CI graph.** Configure → build → core/store unit tests → fixture migrations and export validation → Windows UI smoke → staged install inspection → reference-device performance qualification → signed artifact smoke. Check the editor's import table for accidental PDF/Pango/libzip dependencies. Capture installer hash, SBOM/license inventory, dependency provenance, build manifest and benchmark report with the candidate.

**Thread and error rules.** Standardize errors into retryable storage, out-of-space, invalid data, cancellation, UI unavailable and fatal initialization. Use RAII rollback/cleanup. Catch exceptions at window procedure, worker and process boundaries; translate to user-visible recovery paths. Use trace IDs to correlate events without logging titles, pasted strings, paths or clipboard contents.

<a id="section-21"></a>

## 21 · Build sequence and evidence

Each phase ends with a usable vertical slice and evidence attached to its release candidate. The sequence builds the app in increasing order of risk and scope. Phases 1–8 depend on the previous gate; subsystem experiments may be conducted earlier without changing the shipping order.

| Phase | Deliverable at the end | Required proof |
|---|---|---|
| 0 · Feasibility | Disposable Windows editor and export spikes, fixed benchmark corpus | Native input, ruled baseline, accessibility and mixed-script PDF feasibility; measured starting footprint. |
| 1 · Capture | Installable local Quick Note alpha | Paste, close, reopen, recover committed text; first cold/warm traces. |
| 2 · Durable model | Structured documents, undo, safe autosave and restore | Crash, Unicode, undo and save-race tests pass. |
| 3 · Notebook UI | Endless ruled editor, fonts, light/dark themes and keyboard flows | Baseline alignment, Narrator, DPI and large-note gates. |
| 4 · Library | Notebooks, search, ribbons and optional study actions | 10,000-note search, stable anchors, history and move/reorder tests. |
| 5 · Motion | Interruption-safe turns and focus/highlight effects | Input remains responsive, temporary buffers are bounded, all effects stop when idle. |
| 6 · Export | Current note / notebook to TXT, PDF and EPUB | Actual PDF preview, validated EPUB, exact TXT round-trip and cancel-safe publishing. |
| 7 · Efficiency | Qualified low-memory release candidate | Repeatable physical-device startup, idle, endurance and pressure results. |
| 8 · Release | Signed, upgradable per-user desktop package | Clean install, offline launch, upgrade/restore drill, user acceptance and retained benchmark artifacts. |

**Dependency policy.** Introduce a dependency in the first phase that needs it. A PDF spike in Phase 0 runs separately; it cannot become an editor import. Keep each feature removable behind a narrow interface until its acceptance gate passes. Delay graphically expensive polish when editor input or data recovery fails.

**Definition of done for every phase.** Commit the implementation, fixtures, expected results, test commands, known limits and benchmark delta. Review accessibility and text fidelity for any new control. Any missed threshold gets a measured cause, accountable owner and revised test before sign-off. A phase is a deliverable milestone; no calendar duration is assumed.

<a id="section-22"></a>

## 22 · Phase 0 / Retire the hard risks

**Entry.** Approved product contract, access to a real 8 GB Windows laptop, one clean Windows VM and the documented fonts. The ability to produce this guide does not certify the target machine.

1. Establish the CMake skeleton, build identifiers, trace markers and deterministic sample generator. Record baseline Windows memory after settling and record the first machine profile.
2. Make two tiny editor experiments. First qualify native Rich Edit for keyboard, IME, selection, undo behavior, screen reader and cold startup. Second qualify full-width rules, mixed font sizes, wrapped lines and a code block using the least expensive viable host.
3. Test PangoCairo/Cairo separately with a two-page A4/Letter fixture containing Hindi, Latin, nested lists, a long token and a code sample. Check PDF text selection and actual font embedding. Try Windows PDF raster preview. Record binary dependency list and peak helper memory.
4. Build a single-surface page-turn mock in the test shell. At 1080p and 200% DPI, log estimated and observed pixel allocations. Make one downsample-or-skip decision deterministic.
5. Test candidate handwriting families at body size for an entire page; include Devanagari conjuncts and ambiguous Latin glyphs. Record legal distribution/embedding provenance for the chosen bundled versions.

**Deliver.** A short decision record for each experiment, visual goldens, trace IDs, a locked dependency manifest, the reference corpus checksum and a compatibility matrix by OS build. Retire failed experiments after recording their evidence.

**Exit gate.** Native caret, IME and Narrator work in the chosen host. Rules track reflow to within 1 physical pixel of the measured intended offset on fixed-font Latin samples; mixed-script lines avoid clipping and follow their actual baselines. PDF mixed-script shaping and search/copy work in two viewers. If the windowless host fails accessibility, preserve the native child and reopen the ruled-surface decision. Do not start permanent custom editor work on an unproved assumption.

<a id="section-23"></a>

## 23 · Phase 1 / Ship the capture loop

**Entry.** Phase 0 selected a viable native host and the cold-start test method.

1. Create shell, global activation routing, per-user storage paths, Quick Note Start menu entry and foreground-focus behavior. Add normal launch and Quick Note command lines. Only register the optional system hotkey while the app is running.
2. Build the local SQLite writer, first schema migration, Inbox, note title derivation and one semantic paragraph type. Start with plain Unicode content and one active note. Implement the draft token before introducing any asynchronous retry.
3. Wire insert/paste → dirty state → worker transaction → visible save acknowledgement. Add bounded failure UI with Retry and Save Copy. Blank drafts exit without cluttering Inbox.
4. Close and reopen the app through its ordinary Windows entry points. Restore the most recent note. Launch again while already running and verify that the draft ownership path stays single-instance.
5. Run the capture harness and record time to accepted paste and acknowledged first commit separately. Inspect imported DLLs and startup file reads. Remove optional initialization found in the hot path.

**Deliver.** An internal per-user alpha capable of saving a paragraph and retrieving it after a process restart, with a trace and minimal error handling. The visible editor is useful even before notebook organization is added.

**Exit gate.** One hundred capture/close/reopen cycles retain the exact expected text after acknowledged commits. A held DB lock, low disk space and denied data directory produce specific recovery actions. A second simultaneous Quick Note launch causes neither duplicate records nor lost paste. Hotkey conflict leaves Start menu capture usable. Record cold/warm/idle values against §06; resolve structural startup overruns before adding UI decoration.

<a id="section-24"></a>

## 24 · Phase 2 / Make editing durable

**Entry.** Capture path, IDs and transaction boundary are working.

1. Introduce stable blocks, spans, note revisions, split/merge and view anchors. Migrate the Phase 1 note bodies preserving order and trailing empty lines. Record an irreversible data-format change only after the backup and restore fixture passes.
2. Build the minimal projection map, dirty-range reconciliation and IME composition transaction. Add semantic undo/redo with a single owner. Exercise repeated-character edits where a naïve longest-prefix diff could anchor the wrong paragraph.
3. Implement generation-based saves, durable draft/batch replay detection and save acknowledgement routing. Inject delayed or failed commits while the user continues typing. Add explicit flush for switch, export and exit.
4. Add version previews and restore-as-new-change, Trash, online backups and staging restore. Validate fixture upgrades from each previously shipped schema. Implement recovery when the DB is too new or unreadable.
5. Run randomized semantic edits against a simple reference text model and replay them after serialization. Compare Unicode text, anchors, spans and block order after undo and reopen.

**Deliver.** A durable editor and schema migration path. Each acknowledged edit can be recovered after restart. Recovery choices are accessible without using a mouse.

**Exit gate.** Kill the process before commit, after commit but before UI acknowledgement, during migration and during restore. The database is either on the old or new consistent version. A delayed acknowledgement never clears later dirty content. A large paste has an undo entry or an explicit recoverable pre-edit revision. Retained undo allocations remain under their cap for the reference corpus. Notes saved by the Phase 1 fixture migrate and reopen correctly.

<a id="section-25"></a>

## 25 · Phase 3 / Build the writing surface

**Entry.** Data can be edited safely and the final editor host has passed the feasibility gate.

1. Integrate the complete endless ruled layout and neutral code blocks. Implement visible-line measurement, paragraph alignment, list nesting, heading styles and ink selection. Add per-notebook defaults and per-note override tokens.
2. Add body handwriting, cursive title, ordinary reading and monospaced code choices. Resolve missing personal fonts. Add picker previews and editor zoom while preserving a stable document anchor.
3. Deliver light, dark, system and high-contrast appearance, small-window layout, plain or ruled paper, focus mode and persisted window geometry. Restore monitors and zoom gracefully after hardware changes.
4. Implement paste as plain notebook text, paste as code, copy text fidelity, optional source metadata and keyboard escape paths for all editor panels.
5. Expose accessible names and state, then run end-to-end keyboard/Narrator editing and composition with actual Hindi input services. Run large-note reading, editing and undo at 100–200% DPI.

**Deliver.** The author can write a journal page, a multiline snippet or a study note on the same surface. Editing and copying still use real text.

**Exit gate.** A stored mixed-script sample survives clipboard → note → reopen → clipboard with the documented line-ending conversion alone. Rules follow visual lines after wrapping and zoom, skip code and remain legible in dark and light themes. Every command is accessible by keyboard. Verify normal idle and 1 MiB large-note budgets and record scroll/typing traces.

<a id="section-26"></a>

## 26 · Phase 4 / Organize and retrieve

**Entry.** The document and editor contracts are stable.

1. Add notebooks, sidebar paging, manual titles, moves, reorder and notebook removal with user-directed handling of its notes. Add active-note and per-notebook visual settings to existing rows with defaults.
2. Build FTS5 schema/triggers, backfill existing data and verify counts. Add local find, indexed library search and an explicitly slower punctuation-sensitive literal mode. Return snippets with stable block destinations.
3. Create bookmark ribbons, heading outline and margin questions. Implement split/merge/rebase policies, a panel for detached anchors, keyboard placement and revision-mode reveal.
4. Integrate Trash search filtering, restore, history inspection and backup management in the visible UI. Verify that deleting, restoring and moving a note updates search results without a restart.
5. Establish one benchmark snapshot for 10,000 notes. Test fast query changes while a note moves to another notebook or gets deleted. Discard obsolete results while preserving current input focus.

**Deliver.** A complete general-purpose note library with optional study tools. The quick-capture window stays free of chapter, bookmark and quiz controls.

**Exit gate.** The 10,000-note search scenario meets §06 or produces a resolved optimization ticket ahead of release. Returning to a ribbon after inserting material above it reaches the same paragraph. Restored notes recover their order or use a documented fallback. Cursor-based paging produces no duplicate or skipped titles on a stable snapshot. No query result or metadata list eagerly loads every note body.

<a id="section-27"></a>

## 27 · Phase 5 / Add interruptible motion

**Implementation.** See [§15](#section-15) for the Windows behavior and [Phase Five evidence](PROGRESS.md#phase-five) for measurements. The v5 schema and the Phase Four installation remain compatible. The automated checks exercise input messages and simulate display and renderer changes. The [qualification list](TODO.md) separates physical checks.

**Entry.** Content switching, undo and search selection already work with all motion disabled.

1. Add one motion coordinator with a generation, destination identity, disposable surface and time origin. One transition owns the overlay at a time. The live editor remains responsible for focus and input.
2. Implement the inexpensive highlight and destination marker first; then implement focus-mode slide and the bounded one-snapshot page curl. Add creation and optional header-cover effects last.
3. Read the Windows motion setting and watch it for changes. Provide Full, Reduced and Off in preferences. Disable optional effects immediately on minimize, device loss and cap breach.
4. Instrument animation duration, frame misses, estimated/observed surface allocation, cancellation and input dispatch. Collect UI-thread traces with many short notes and one large note.
5. Verify each trigger using keyboard, mouse and a touchpad. Repeated selection, resize, minimize, move-to-another-monitor and typing must resolve to the current note before the next keystroke.

**Deliver.** Enabling motion gives visual continuity when browsing. It adds no startup animation to Quick Note and creates no idle render loop.

**Exit gate.** Frame and temporary-memory limits in §15 pass. Measure end-of-animation allocations and retained bytes after 200 note switches. Reduced and Off modes complete the same actions. Focus and text match the final target when the user types during the first transition frame. A failed rendering device returns to plain painting and leaves the note editable.

<a id="section-28"></a>

## 28 · Phase 6 / Publish the three formats

**Windows implementation · Completed locally on 17 December 2026.** [Phase Six evidence](PROGRESS.md#phase-six) records the local checks and open qualification work. The [user guide](packaging/README.md) covers the export dialog. The editor, database schema, profile discovery and Quick Note activation remain compatible with Phase 5.

- The File command and Ctrl+Shift+E use the existing session save barrier. Retry resumes a failed save. The modal options dialog reads titles in notebook order. A first read pins a separate SQLite transaction before editing resumes. The background thread copies selected notes one at a time and exits the transaction before starting a child. The job records revision and block IDs, styles, byte ranges converted from UTF-16 spans, questions, order, locale, metadata and options. Ribbons and source URLs stay private.
- The job directory uses an owner-only ACL under the active profile. The editor starts one format executable from its own export directory in a kill-on-close Windows job. The child receives the private working directory and an optional PDF page number. A 250 ms timer updates progress. Cancellation signals a file and allows a second for cooperative exit. Startup removes marked abandoned jobs. The result stays available through a failed publication. Save As copies to a unique file in the destination directory, flushes, closes and renames it after confirmation.
- PDF uses PangoCairo at 72 DPI, a restricted Fontconfig map and a disk page index. Fixed-height contents rows allow the number of contents pages to be known before pagination. The second pass emits links, outlines, page numbers and selectable text. In both PDF and EPUB, a matching first paragraph or title supplies the chapter heading once and retains its inline formatting. PDFium reopens the output for each preview page and exits. The separate runtime avoids a WinRT dependency in the WinLibs build. A missing glyph warning identifies the first affected chapter and paragraph. Questions follow paragraphs or appear at chapter end. Optional margin callouts are deferred.
- EPUB uses generated filenames, disk-backed ZIP sources and a split threshold of 256 KiB of chapter markup at block boundaries. Rich Edit approximates a chapter using the same block styles and local fonts. The preview limits long text to an excerpt. TXT streams paragraphs and omits questions by default. Notebook chapters are separated by two chosen line breaks.
- The snapshot has a 32 MiB WAL growth guard and a two-second guard on the standard fixture. The SQLite page cap, preflight and periodic file checks enforce a 512 MiB staging budget. EPUB reserves space for both entry files and the archive. Publication also needs free space on the destination volume.

**Entry.** The model supports the complete exportable content and stable notebook order.

1. Build helper lifecycle, immutable snapshot, cancellation and temporary publication. Ship TXT first to test Unicode, newline policy, empty final paragraphs and notebook separators. Complete fault injection during save and rename.
2. Build the PDF shaping and pagination pipeline. Add A4/Letter, light/dark presets, margins, font substitution reporting, lists, chapter navigation, code wrapping and heading/page-break rules. Make preview render the actual generated PDF.
3. Implement reflowable EPUB, OPF, nav, XHTML, CSS and ZIP layout. Embed only permitted fonts, keep navigation stable across chapter splitting, and qualify headings, code, direction, size and line-height changes in reading systems.
4. Add the shared export dialog, scope, ordering controls, study-question placement and a narrow/wide approximate EPUB preview. Surface warnings for detached questions and missing glyph coverage before final save.
5. Test pressurized conditions: other apps open, low disk space, target locked, cancel halfway, edit source mid-export and close the main editor while a job is running. Confirm previous output is intact on failure.

**Deliver.** A single note and an entire notebook can each be exported to all three formats; the main editor does not carry PDF rendering dependencies after export closes.

**Exit gate.** Validate ZIP headers, links and EPUBCheck; read the Kindle import and one standard EPUB reader. Compare PDF preview to saved pages and run two-viewer copy/search checks. Compare TXT bytes under both newline policies. Confirm unchanged snapshot order when notes are reordered concurrently. The standard job meets the combined 220 MiB target and releases child resources when complete.

<a id="section-29"></a>

## 29 · Phase 7 / Qualify efficiency

**Entry.** All shipping features are integrated in a production-like Release build.

1. Run the §07 cold, warm, hotkey, return-to-app, search, long-note and export matrix. Retain full results for at least two builds so regressions have a baseline. Identify expensive DLL loads and synchronous disk I/O before considering micro-optimizations.
2. Profile memory by shell/control, editor projection, undo, SQLite, snippets, glyph/render caches and export. Count both private committed and resident memory. Test high-DPI and screen-reader sessions separately; report their costs explicitly.
3. Run eight hours of mixed edit/search/idle cycles and the fixed 200-switch endurance test. Inspect private bytes, handle counts, GDI objects and GPU allocations after warm-up. Repeat several export/cancel jobs while editing a separate note.
4. Set final product defaults for preview resolution, cache eviction and query page size based on measurements. Profile a release-like install with antivirus, competing apps and real power settings. Preserve input and save reliability under pressure.
5. Re-run text fidelity, recovery and accessibility tests after each optimization. Triage budget overruns using source traces and repeat the same reproducible fixture after a fix.

**Deliver.** A benchmark report per OS/hardware profile, annotated traces for the slowest actions and a release candidate with measured limits.

**Exit gate.** All numerical gates in §06 pass on the defined reference run. All pressure runs report their starting background conditions and any degradation. Record exceptions with scope, owner and release decision, never as passed measurements. No lost keystrokes in controlled trials, no unbounded cache growth and no idle redraw loops.

<a id="section-30"></a>

## 30 · Phase 8 / Package, upgrade and release

**Local implementation.** [Setup source](packaging/Paperly.iss) installs the editor and its offline runtime under the user profile. Inno Setup tracks installed files separately from the note library. Removal preserves all libraries. Optional data deletion is a separate user-confirmed Explorer action described in the [guide](packaging/README.md#optional-permanent-removal). [Package tests](tests/release.py) and [schema tests](tests/release_upgrade.py) use isolated profiles. The entry and exit conditions below still apply to the signed release.

**Entry.** Functional and performance gates passed on the release candidate.

1. Produce the per-user signed installer, uninstall flow, Quick Note and normal shortcuts, notices, dependency inventory, release notes and hashes. Confirm package size separately from runtime memory. Install the same signed build used for final smoke tests.
2. Test a clean standard-user account with the network disconnected. Cover missing optional system fonts, alternate input languages, high contrast, a taken hotkey and a display removed between sessions.
3. Upgrade a previous install with a sizeable library. Make a verified backup before schema changes, verify current and old fixtures, then simulate failure. A prior binary must never overwrite a newer schema it cannot interpret.
4. Ask testers to complete three unassisted tasks: save a pasted address; write a note with prose and code, then copy the code back; and export a notebook for both print and Kindle reading. Record completion time and failure points without collecting their note text.
5. Verify removal: quit unregisters hooks and exits helpers; uninstall removes binaries/shortcuts while preserving notes by default. Explicit data removal describes affected folders and obtains confirmation.

**Deliver.** Installable Windows x64 package, release checklist, restore instructions, compatibility matrix and benchmark report for that version. Publishing the future app and its signing identity is a separate release action.

**Exit gate.** Reinstall and restore on a clean machine, compare note counts, sampled text hashes, annotations and notebook order. Re-run capture, keyboard navigation and all export formats from the installed build. Publish only performance numbers measured from the named release, with workload and hardware attached.

<a id="section-31"></a>

## 31 · Release acceptance matrix

| ID | Scenario and observable pass condition | Gate |
|---|---|---|
| CAP-01 | Simultaneous normal/quick launches create one primary. Paste before store-ready survives its first commit. Untouched draft leaves no row. | 1, 8 |
| DAT-01 | Edit after an older save started, then close. Reopen at newest acknowledged revision. Commit, history restore and migration crash points produce consistent data. | 2, 8 |
| TXT-01 | Copy/restore nested indentation, path punctuation, trailing spaces, combining characters and final empty line. TXT bytes match fixtures after selected newline conversion. | 2, 3, 6 |
| UI-01 | Narrow and wide windows, dark/light/high contrast, keyboard and Narrator complete capture, find and export. New DPI preserves caret and aligned rule. | 0, 3, 8 |
| LIB-01 | Library with 10,000 notes returns indexed results and correct paragraph. Delete, restore, rename, duplicate text, reindex and reorder preserve identity. | 4 |
| ANK-01 | Split, merge, delete, undo and restore a paragraph. Ribbon and question follow specified rebase policy; detached items are visible. | 2, 4 |
| FX-01 | Cancel page turn on first frame, type immediately, resize, minimize and repeat 200 times. Correct note owns all typed text; no retained animation timer. | 5, 7 |
| PDF-01 | A4/Letter pages with large titles, code, asides and mixed scripts. Preview/saved geometry match, text is selectable and chapter links land correctly. | 0, 6 |
| EPUB-01 | ZIP local header, EPUBCheck, nav links, reflow and embedded-font fallback pass. Enlarged type on narrow device preserves lists and code. | 6 |
| EXP-01 | Edit and reorder during snapshot/export, cancel or fill disk mid-write. Job uses one consistent selection and existing destination stays intact on failure. | 6 |
| PERF-01 | Physical reference rig produces the startup, idle, peak, latency and endurance evidence in §06–07. | 1, 3, 7 |
| REL-01 | Offline clean install, upgrade from old schema, backup/restore, uninstall/reinstall; data and user preferences survive expected transitions. | 8 |

**Failure triage.** Treat lost or corrupted notes, wrong-target paste, silent truncation, broken restore and destructive export replacement as release blockers. Rendering discrepancies that make text unreadable or break navigation also block the affected format. Every reported case records expected outcome, fixture, environment and reproduce steps; retain only consented synthetic or redacted content.

<a id="section-32"></a>

## 32 · Implementation appendix / Schema and save contracts

The following SQLite fragment defines the stable identity and search relationship. It assumes the notes table in §10 already exists. Add the other §10 tables in migrations. Use permanent INTEGER PRIMARY KEY AUTOINCREMENT IDs for persisted anchor targets so a deleted ID cannot be reassigned to unrelated content.

```sql
CREATE TABLE blocks (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE,
  sort_key INTEGER NOT NULL,
  kind TEXT NOT NULL, depth INTEGER NOT NULL DEFAULT 0,
  align TEXT NOT NULL DEFAULT 'start',
  text_utf8 TEXT NOT NULL DEFAULT '',
  attr_json TEXT NOT NULL DEFAULT '{}',
  CHECK(depth BETWEEN 0 AND 6)
);
CREATE INDEX blocks_order ON blocks(note_id, sort_key, id);
CREATE VIRTUAL TABLE block_fts USING fts5(
  text_utf8, content='blocks', content_rowid='id', tokenize='unicode61'
);
CREATE TRIGGER blocks_ai AFTER INSERT ON blocks BEGIN
  INSERT INTO block_fts(rowid,text_utf8) VALUES(new.id,new.text_utf8);
END;
CREATE TRIGGER blocks_ad AFTER DELETE ON blocks BEGIN
  INSERT INTO block_fts(block_fts,rowid,text_utf8)
    VALUES('delete',old.id,old.text_utf8);
END;
CREATE TRIGGER blocks_au AFTER UPDATE OF text_utf8 ON blocks BEGIN
  INSERT INTO block_fts(block_fts,rowid,text_utf8)
    VALUES('delete',old.id,old.text_utf8);
  INSERT INTO block_fts(rowid,text_utf8) VALUES(new.id,new.text_utf8);
END;
```

Create the live table and triggers before inserts; run the FTS5 rebuild command when migrating existing rows. Validate actual MATCH hits for inserted, updated and deleted terms; querying an external-content table's total row count alone does not verify its index. Bound MATCH input length, emitted tokens, result count and statement execution time. [4]

**Save identity.** Add unique client_draft_id to notes for first-create retries and last_batch_id to each note for idempotent serialized saves. In one transaction check for a previously committed matching batch, verify expected rev, apply changes, then update rev and last_batch_id. The commit acknowledgement includes note ID, new rev, applied session generation and any temporary-ID mappings. Session-local IDs must resolve identically on retried creates: persist a bounded batch receipt with temporary → permanent mapping until acknowledgement or session recovery.

<a id="section-33"></a>

## 33 · Implementation appendix / Build presets

Minimal CMakePresets.json matching the commands in §19. Run inside an initialized x64 MSVC environment. Both presets build the three export helpers and stage their runtime beside Paperly.exe.

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "win-x64-debug",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/out/debug",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Debug",
        "BUILD_TESTING": "ON"
      }
    },
    {
      "name": "win-x64-release",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/out/release",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Release",
        "BUILD_TESTING": "ON"
      }
    }
  ],
  "buildPresets": [
    {"name": "debug", "configurePreset": "win-x64-debug"},
    {"name": "release", "configurePreset": "win-x64-release"}
  ],
  "testPresets": [
    {"name": "debug", "configurePreset": "win-x64-debug"},
    {"name": "release", "configurePreset": "win-x64-release"}
  ]
}
```

**Dependency lock.** Record library name, source URL, exact upstream release or commit, download hash, build switches, linkage, license and whether the dependency is ever loaded by the main executable. Record font family, style, file hash, embedding eligibility and fallback coverage in a separate font manifest. A CI check rejects an untracked runtime binary or changed font hash. The Phase 0 outputs supply concrete pins for the eventual app repository.

<a id="section-34"></a>

## 34 · Implementation appendix / Failure and resource limits

| Event | App behavior and observable evidence |
|---|---|
| Free disk falls during save | SQLite transaction rolls back on error. Keep unsaved text in the editor, pin its session, offer Retry or Save Copy elsewhere, and keep a persistent status. |
| Long reader stalls WAL checkpoint | Release obsolete readers; use passive checkpoint after meaningful write batches, outside typing. Inspect WAL growth. Reserve truncate checkpoints for an idle/closed-reader window. |
| Graphics device lost or monitor changes | Dispose of device-bound surfaces, retain source model and native text state, recreate for current DPI on demand. Resume input immediately. |
| IME in progress at capture switch | Ask the text service to commit or finalize through its supported path. Queue the switch until end-composition; if canceled, persist only committed text. |
| Note grows beyond qualification limit | Intercept the edit before destructive replacement, show size and available options. Splitting writes ordered notes transactionally; on failure preserve the original and paste payload. |
| Very long unbroken line | Bound shaping work by visible region/segment where possible; use grapheme-safe visual wraps. Validate that the platform keeps acceptable responsiveness at the supported maximum. |
| Export requested from a changing library | Copy selected content in one consistent read snapshot and release reader. Bound helper IPC payloads, temporary disk use and progress rate. On failure keep last published file. |
| Local-only data expectations | App folder uses the user's Windows access permissions. Database, revisions, backups and exports contain readable note content; display that fact in Backup settings. Logs use operation, code, count and duration only. |

**Proposed secondary limits.** Search entry 512 Unicode characters, initial result page 25, UI result cache at most 100, sidebar title cache 200 rows, zoom 75–200%, PDF preview bitmaps at most 16 MiB total, one running export and two pending save slots. Page size and retained cache size are separate knobs. Cap purpose-built export staging by a preflight estimate and actual bytes written; propose 512 MiB for the initial job scratch quota. On quota failure, stop and offer a smaller selection or alternate staging location.

**Filesystem safety.** Generate all temporary names and chapter paths internally. Validate backup entries against an allowlist, reject absolute/parent paths, cap decompressed sizes and validate database structure before restore. Escape note text while serializing markup. Permit http/https document links only by explicit user activation. A pasted command stays editable text. Initialize optional diagnostics locally and obtain an explicit export action for sharing a trace.

<a id="section-35"></a>

## 35 · Engineering references / Windows and storage

Primary technical references checked for this design on 4 December 2026. Bracketed numbers in the guide identify the relevant contract or specification. Performance thresholds are project proposals.

- **[1] Rich Edit controls and undo.** Microsoft describes the control versions, text features and native undo limit. [Rich Edit controls](https://learn.microsoft.com/en-us/windows/win32/controls/about-rich-edit-controls) · [EM_SETUNDOLIMIT](https://learn.microsoft.com/en-us/windows/win32/controls/em-setundolimit)
- **[2] Direct2D.** Platform drawing and device resources for optional paper effects. [Direct2D overview](https://learn.microsoft.com/en-us/windows/win32/direct2d/direct2d-overview)
- **[3] SQLite write-ahead logging.** Reader/writer behavior, shared memory, checkpoints and long readers. [Write-ahead logging](https://www.sqlite.org/wal.html)
- **[4] SQLite FTS5.** Tokenization, MATCH syntax, external-content tables, triggers and index rebuild. [FTS5 reference](https://sqlite.org/fts5.html)
- **[5] SQLite online backup.** Backup API and consistent database snapshots. [Online backup](https://sqlite.org/backup.html)
- **[6] SQLite pragmas.** Per-connection configuration, cache targets, synchronous policy and integrity checks. [PRAGMA reference](https://sqlite.org/pragma.html)
- **[7] Windows memory measurement.** Process working set, memory counters and interpretation. [Process memory usage](https://learn.microsoft.com/en-us/windows/win32/psapi/process-memory-usage-information)
- **[8] Windows Performance Recorder.** Capture system and application traces for startup, blocking and resource analysis. [Windows Performance Recorder](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/windows-performance-recorder)

**Reading order for the first prototype.** Begin with [1] and [18] for the editor host, [7–8] for measurement and [3–6] for the first durable note. Use [9–15] to settle the heavier export and font decisions in a separate feasibility build.

<a id="section-36"></a>

## 36 · Engineering references / Output and interface

- **[9] PangoCairo.** Text layout and shaping integration for Cairo backends. [PangoCairo reference](https://docs.gtk.org/PangoCairo/)
- **[10] Cairo PDF surfaces.** PDF creation, page geometry and document navigation. [Cairo PDF API](https://www.cairographics.org/manual/cairo-PDF-Surfaces.html)
- **[11] EPUB 3.3.** Package, navigation, content documents, reflow and container requirements. [W3C specification](https://www.w3.org/TR/epub-33/)
- **[12] EPUBCheck.** Specification-conformance validation and its role alongside actual reader tests. [EPUBCheck](https://www.w3.org/publishing/epubcheck/)
- **[13] libzip.** Bounded archive creation using file-backed sources. [zip_source_file](https://libzip.org/documentation/zip_source_file/)
- **[14] Kalam.** Published font description, script coverage and distribution license. [Family description](https://github.com/google/fonts/blob/main/ofl/kalam/DESCRIPTION.en_us.html) · [Kalam license](https://github.com/google/fonts/blob/main/ofl/kalam/OFL.txt) · [Dancing Script license](https://github.com/impallari/DancingScript/blob/master/OFL.txt)
- **[15] Font embedding and redistribution.** Check document embedding and app redistribution separately for each font. [Microsoft typography FAQ](https://learn.microsoft.com/en-us/typography/fonts/font-faq)
- **[16] Windows settings.** Honor system motion preferences, scale per monitor and handle runtime DPI changes. [AnimationsEnabled](https://learn.microsoft.com/en-us/uwp/api/windows.ui.viewmanagement.uisettings.animationsenabled) · [High-DPI desktop development](https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows)
- **[17] CMake presets.** Configure, build and test presets and schema versions. [CMake presets manual](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html)
- **[18] Accessible custom hosts.** Windowless Rich Edit hosting and Windows accessibility providers. [Windowless Rich Edit](https://learn.microsoft.com/en-us/windows/win32/controls/windowless-rich-edit-controls) · [UI Automation](https://learn.microsoft.com/en-us/windows/win32/winauto/entry-uiauto-win32)
- **[19] Native PDF preview.** Rendering an actual PDF page asynchronously for preview. [PdfPage.RenderToStreamAsync](https://learn.microsoft.com/en-us/uwp/api/windows.data.pdf.pdfpage.rendertostreamasync?view=winrt-26100)
