# Paperly for Windows x64 · 0.9.0 beta 1

Setup turns on the new interface unless you untick it. There, Ctrl+K finds notes and commands, Ctrl+/ lists every keyboard shortcut, and Ctrl+, opens Settings. **The rest of this guide describes the classic interface**, whose menus the new one keeps under the ⋯ button. The portable ZIP starts in classic. To switch, close Paperly and set `chrome=new` or `chrome=classic` under `[Editor]` in `writing.ini`, in the folder that holds your library.

Close Paperly, Pagewren and Marginleaf. Run the x64 Setup executable as your regular Windows user. Setup installs under `%LOCALAPPDATA%\Programs\Paperly`. Search Start for **Paperly** or **Paperly Quick Note**. To update, back up first, quit and run the new setup. Use **Settings > Apps > Installed apps > Paperly > Uninstall** to remove the installed files and shortcuts. Your library, settings and backups stay in place.

For portable use, extract the ZIP before opening the app or running the installer. Close any running copy of Paperly, Pagewren or Marginleaf first.

Open `Paperly.exe` to resume your last note. Run `Paperly.exe --quick` to start a Quick Note. The optional `Install-Paperly.ps1` script copies the app to your user profile and creates both Start menu shortcuts.

## Writing

Use Ctrl+N for Quick Note, Ctrl+O for the library and Ctrl+S to save immediately. Look for **Saved to Inbox** or **Saved to notebook** before treating an edit as saved. Ctrl+Z undoes an edit and Ctrl+Y redoes it. Ctrl+F searches the current note. F3 and Shift+F3 move between matches.

**Format** applies paragraph styles to the current paragraph or the selected paragraphs. Choose a title, heading, list, quote or code. Lists support six levels of indentation. Use Ctrl+B for bold and Ctrl+I for italic. Highlight and ink are in the same menu.

- Ctrl+V pastes plain text. Ctrl+Shift+V pastes as code. Code uses Consolas and real tabs. Tab indents and Shift+Tab outdents in code. F6 leaves the editor. Copy keeps spaces, tabs and blank lines, with Windows line endings.
- **Edit > Note source** saves an optional URL or reference separately from the text. Clear the field to remove it.
- In **View**, choose a typeface, toggle cursive titles, switch between plain and ruled paper, or follow the system theme. Windows high contrast takes priority. If a personal face is missing, the app keeps its name and displays Segoe UI.
- Body font, cursive titles, paper and ink apply to the current note. Choose **View > Make this the notebook default** to use those choices for notes that follow this notebook. **Use notebook defaults** removes the current note's override.
- Ctrl+Plus and Ctrl+Minus change zoom. Ctrl+0 resets it. F11 enters focus mode. Escape or F11 brings the controls back.

Large notes with thousands of paragraphs can open with horizontal scrolling. **View > Word wrap** changes how the current note is displayed until you switch notes. Wrapping a large note can take a few seconds. The choice leaves saved line breaks unchanged.

## Motion

Choose **View > Motion**. Paperly remembers the choice on this device when you close the app.

- **Follow Windows** uses the Windows animation setting and responds to changes while Paperly is open.
- **Full** turns the page when you open a note, slides in a new sheet and briefly marks highlights and search destinations. The sidebar, focus controls and notebook header also move.
- **Reduced** and **Off** switch immediately. A static outline marks a search result, heading or ribbon until you resume editing or navigating.

Start typing, click or scroll to end a transition immediately. Quick Note opens without an entrance effect. High contrast and remote sessions use instant changes. Paperly also skips effects if the display changes, drawing fails or memory is tight.

## Organize and search

**Library** opens navigation. Use the first dropdown to switch between recent notes, Trash and individual notebooks. **Back** and **Next** page through 50 titles or 25 search hits. Press F6 to cycle between open panels and the editor. On narrow windows, Ctrl+O opens the drawer. Escape returns to writing.

- Choose **Manage > Create notebook**, then **New note** or Ctrl+Shift+N to write there. New notes in the recent or Trash view go to Inbox. Ctrl+N always opens Quick Note.
- **Manage** also renames or reorders the selected notebook. Inbox stays first. Removing a notebook lets you send its notes to Inbox or Trash. Existing Trash items stay deleted.
- Open a note with Enter or a double-click. **Manage** can rename, move or reorder the current note. Clear its title to follow the first nonblank line again. Select a notebook to see manual order. A move appends the note and previews the destination style. Explicit note overrides survive.
- **Ctrl+Shift+F** searches all live notebooks. Select **Titles**, **Body** or **Both**. Words match within a title or paragraph. Prefix matches word beginnings. **Literal (slow)** scans saved text for a case-sensitive substring, including punctuation. Use Ctrl+F for text you just typed. A note can have separate hits for its title and different paragraphs.
- Down moves from the query to results. Enter opens a result and selects the matching text for paragraph hits. Clear the field to browse titles again. Choose **Trash** to search deleted notes and restore one in its original order. If its notebook was removed, it returns to Inbox.

## Study a note

Use **Study > Heading outline** to jump to a heading. Place the caret on a paragraph and press Ctrl+Shift+B for a ribbon or Ctrl+Shift+Q for a question. The margin shows **R** or **?**. The **Study** button lists all entries, including those sharing a line.

**Study > Revision mode** shows one question at a time. Choose **Reveal answer** to see the anchored paragraph. Previous and Next follow creation order. Close returns to the editor. Deleting the paragraph moves its annotations to **Needs placement** with a short excerpt. Undo restores the attachment. To move an entry, place the caret at its new destination, select the entry in Study and choose **Reattach**. **Remove** deletes only the annotation.

## Exporting and sharing

Keep the **export** folder beside Paperly.exe. Press **Ctrl+Shift+E** or choose **File > Export**. Paperly saves pending edits first. If saving fails, use Retry. Save Copy remains available for emergency text recovery.

1. Choose the current note, the entire notebook containing it, or selected notes. For a selection, use Ctrl or Shift in the note list. Move up and Move down change only this export. Trash is excluded.
2. Choose a format and where to put study questions. Detached questions are listed and omitted. Cancel and reattach them in Study if you need them. **Remember format settings** saves the defaults in export.ini without storing titles, authors or destinations.
3. Choose **Create preview**. You can keep typing in the editor while Paperly prepares the file. The preview and file use the saved versions and order from when you started. To include later changes, cancel and export again.
4. Choose **Save As**, pick a matching filename and confirm any replacement. If a file is locked, retry after closing it or return to the preview to choose a different destination. **Open file** and **Show in folder** are optional. Close the preview to discard its temporary copy.

| Format | What to expect |
|---|---|
| TXT | UTF-8 without a byte order mark. Choose CRLF or LF. The default single-note file contains just the body. A notebook adds each title and a blank line before its body, with two line breaks between chapters. The preview shows up to 64 KiB. |
| PDF | Choose A4 or Letter, light or dark paper and optional ruling. Preview shows the generated pages. Notebook contents and chapter bookmarks link to the text. When a chapter title matches the first plain paragraph or title, Paperly displays that heading once. Export uses bundled Noto fonts or Kalam in place of editor fonts. Check any missing-glyph warning before saving. For exact code spacing or mixed-direction copying, use TXT. |
| EPUB | The book reflows in your reader. A matching opening paragraph or title doubles as the chapter heading. Optional Kalam handwriting includes its license. The approximate preview uses local fonts and shows an excerpt for large chapters. Try Narrow and Larger type. Reader settings can change page breaks, spacing and fonts. |

Exports and temporary files contain readable text. Check the selected notes, author and questions before sharing. If preparation stops, check disk space and try a smaller selection.

## Keeping notes safe

Paperly looks for an existing library under `%LOCALAPPDATA%` in this order — `Paperly`, `Pagewren`, then `Marginleaf`. It opens the first library it finds in place, keeping settings and backups together. It never merges libraries. A fresh installation stores notes in `%LOCALAPPDATA%\Paperly`.

Paperly 0.9.0 uses library format v6. Before upgrading an older library, Paperly creates a verified backup beside it. For a 0.8.0 library, the backup ends in `.v5-backup`. Keep that file if you may need to return to the previous app, which cannot open the upgraded database.

- **Library > Version History** previews earlier text. Restoring a version makes a new revision, including the saved title, styles and annotations. It keeps the current notebook and order. Oversized replacements save a pre-edit version when the old text exceeds the undo budget.
- **Library > Trash** lists deleted notes that can be restored.
- **File > Back Up Library** takes a snapshot. **File > Restore Library** validates a snapshot before switching libraries.
- If saving fails, use **Save Copy** to keep the text in a file or **Retry** when the library is available. For a revision conflict, **File > Recover as New Note** keeps both versions.

## Recover after reinstall or transfer

1. Use **File > Back Up Library** to save a snapshot outside the install and profile folders. Keep a second copy on a separate drive. Record your notebook order and check a few distinctive notes and annotations.
2. After reinstall, open Paperly normally. If the expected library appears, no restore is needed. If a different library opens, back that one up first.
3. Choose **File > Restore Library** and select your saved snapshot. Check notebook order, note counts, annotations and sample passages after reopening. Restore switches libraries without merging. Preferences are separate from the library snapshot.
4. If validation fails, preserve the original files and try another verified snapshot. Never point an older editor at an upgraded library. For rollback use a copy of the matching pre-upgrade backup in a separate profile.

### Optional permanent removal

Uninstall never deletes user data. To erase it yourself, quit all versions and verify an external backup first. In Explorer open `%LOCALAPPDATA%`. Inspect the Paperly, Pagewren and Marginleaf folders individually. Each may contain different notes, Trash, history, preferences and local backups. Select only the intended profile folder, use **Delete** and confirm the exact path before proceeding. Keep the Recycle Bin copy until you have checked the backup. External exports and snapshots remain separate.
