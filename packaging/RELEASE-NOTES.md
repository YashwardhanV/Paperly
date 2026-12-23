# Paperly 1.0.0 · Windows x64

The first full release. The download is not signed, so Windows SmartScreen may warn about an unknown publisher.

**Before you upgrade from 0.8.0:** back up your library. The first start upgrades it to format v6, in either interface, and 0.8.0 cannot open it afterwards. Paperly keeps a verified copy beside it, ending in `.v5-backup`.

## New

- A new interface, chosen in Setup: a custom title bar, Ctrl+K for notes and commands, a sidebar and note list, sheets instead of dialogs, light and dark, and a Settings page. Set `chrome=classic` under `[Editor]` in `writing.ini` to go back.
- Writing: a format toolbar, shortcuts as you type, checklists, links between notes, and Markdown in and out.
- Study: covered answers and spaced review across notebooks.
- Pinned notes, a note for today, sorting the Inbox, and Ctrl+Tab between recent notes.
- Version history that shows what changed, Undo for moves and removals, and a checked backup every day.
- Quick Note can go to any notebook, stay on top, and open in the full window.

## Not checked yet

The automated checks pass. These have not been tested by hand on this build: Narrator, high contrast, 150 % and 200 % scaling, and a clean Windows account.

Uninstalling keeps your notes and settings. See README.md for recovery, and DEPENDENCIES.md and export/licenses for notices.
