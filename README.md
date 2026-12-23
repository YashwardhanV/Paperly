# Paperly

A fast, private notebook for Windows. Open it, type a thought, close it. There is nothing to name and nothing to save by hand, and a quick note can grow into a full notebook you can study from and export.

Paperly works offline. It has no account, no sync and no telemetry, and your notes stay in one folder on your PC.

![The library: notebooks on the left, notes in the middle, and a ruled page](docs/images/library.png)

## Download

Get the latest version from [Releases](https://github.com/YashwardhanV/Paperly/releases). It needs 64-bit Windows 11.

- **Setup** installs for your user only and does not ask for administrator rights.
- **ZIP** runs from any folder once you extract all of it.

Paperly is in **beta**, and the downloads are not signed yet, so Windows SmartScreen may warn you about an unknown publisher. You can check a download against `SHA256SUMS.txt` on the release page with `Get-FileHash`.

> **Coming from 0.8.0?** Back up your library first. The first start upgrades it to a new format that 0.8.0 cannot open. Paperly keeps a verified copy of the old library beside it, ending in `.v5-backup`.

## What it does

- **Quick Note.** Press Ctrl+Alt+N in any program, type, and press Ctrl+Enter. It is saved to your Inbox, or to a notebook you choose.
- **Writing.** Headings, lists, checklists, quotes, highlights and code blocks, with shortcuts as you type: `# ` for a heading, `[ ] ` for a checklist. Pasted Markdown is formatted, and a note can be copied as Markdown.
- **Find anything.** Ctrl+K searches notes, notebooks and commands.
- **Study.** Mark a paragraph with a question, cover the answers, and review them later on a spaced schedule.
- **Link notes.** Type `[[` to link to a note. Each note lists the notes that link to it.
- **Stay safe.** Automatic saving, version history that shows what changed, Trash, and a checked backup every day.
- **Export.** PDF, EPUB and plain text.

| Quick Note | Version history |
| --- | --- |
| ![A Quick Note window](docs/images/quick-note.png) | ![An earlier version with added and removed text marked](docs/images/version-history.png) |

Press **Ctrl+/** in the app to see every keyboard shortcut.

## The new interface

This beta has two interfaces. The new one, shown here, is chosen in Setup. The classic one is still the default when you use the ZIP or build Paperly yourself. To switch, close Paperly and set this in `%LOCALAPPDATA%\Paperly\writing.ini`:

```ini
[Editor]
chrome=new
```

Use `chrome=classic` to go back. The classic interface will be removed before 0.9.0 is final.

## Build it

You need CMake 3.25 or later, Ninja, and a 64-bit C++20 compiler for Windows. Paperly is developed with GCC 16.2 from WinLibs. The libraries it needs are in `deps`, so nothing is downloaded.

```powershell
cmake --preset win-x64-release
cmake --build --preset release
ctest --preset release
```

The app is then `out/release/src/win/Paperly.exe`. The [architecture guide](Paperly-Architecture.md) explains how it works, and the [handoff notes](HANDOFF.md) cover the code and the tests.

## License

Paperly is released under the [MIT License](LICENSE).

The libraries and fonts bundled with it keep their own licenses. They are listed in [deps/README.md](deps/README.md), and their full texts are installed in `export/licenses` and `export/fonts`.
