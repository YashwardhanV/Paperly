#include "commands.h"

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr Key ctrl(WORD key) { return {FCONTROL, key}; }
constexpr Key ctrlShift(WORD key) { return {FCONTROL | FSHIFT, key}; }
constexpr Key shift(WORD key) { return {FSHIFT, key}; }
constexpr Key plain(WORD key) { return {0, key}; }

bool whenConflict(const CommandState& s) { return s.conflict; }
bool whenNestable(const CommandState& s) { return s.canNest; }
bool whenNested(const CommandState& s) { return s.canUnnest; }
bool whenInTask(const CommandState& s) { return s.inTask; }
bool whenInLink(const CommandState& s) { return s.inLink; }
bool whenInCode(const CommandState& s) { return s.inCode; }

constexpr unsigned library = normalOnly;
constexpr unsigned panel = normalOnly | contextual;
constexpr unsigned modern = modernOnly;
constexpr unsigned row = normalOnly | contextual | modernOnly;

// Grouped by classic menu, in menu order. Menu structure, separators and
// submenus are in the layouts below.
constexpr CommandInfo table[] = {
    {quickCommand, Menu::file, L"&Quick Note", L"New Quick Note", L"capture new inbox", {ctrl('N')}, 0, nullptr},
    {inboxCommand, Menu::file, L"&Library", L"Open library", L"notebooks notes browse sidebar inbox", {ctrl('O')}, 0, nullptr},
    {saveCommand, Menu::file, L"&Save", L"Save now", L"write flush", {ctrl('S')}, 0, nullptr},
    {copyFileCommand, Menu::file, L"Save &Copy...", L"Save a copy to a file", L"recovery file text", {}, 0, nullptr},
    {recoverCommand, Menu::file, L"Recover as &New Note", nullptr, L"conflict draft changed on disk", {}, grayedAtStart, whenConflict},
    {exportCommand, Menu::file, L"&Export...", nullptr, L"pdf epub txt book print share", {ctrlShift('E')}, 0, nullptr},
    {backupCommand, Menu::file, L"&Back Up Library...", nullptr, L"backup copy database", {}, 0, nullptr},
    {restoreLibraryCommand, Menu::file, L"&Restore Library...", L"Restore library from a backup", L"backup recover", {}, 0, nullptr},
    {hotkeyDefault, Menu::hotkey, L"Ctrl+Alt+N", L"Quick Note shortcut: Ctrl+Alt+N", L"global hotkey", {}, 0, nullptr},
    {hotkeyAlternate, Menu::hotkey, L"Ctrl+Alt+Shift+N", L"Quick Note shortcut: Ctrl+Alt+Shift+N", L"global hotkey", {}, 0, nullptr},
    {hotkeyOff, Menu::hotkey, L"Off", L"Quick Note shortcut: Off", L"global hotkey disable", {}, 0, nullptr},
    {exitCommand, Menu::file, L"E&xit", L"Quit Paperly", L"close exit", {}, 0, nullptr},

    {undoCommand, Menu::edit, L"&Undo", nullptr, L"revert", {ctrl('Z')}, 0, nullptr},
    {redoCommand, Menu::edit, L"&Redo", nullptr, L"repeat", {ctrl('Y')}, 0, nullptr},
    {cutCommand, Menu::edit, L"Cu&t", nullptr, L"clipboard", {ctrl('X'), shift(VK_DELETE)}, 0, nullptr},
    {copyCommand, Menu::edit, L"&Copy", nullptr, L"clipboard", {ctrl('C'), ctrl(VK_INSERT)}, 0, nullptr},
    {pasteCommand, Menu::edit, L"&Paste as text", L"Paste", L"clipboard", {ctrl('V'), shift(VK_INSERT)}, 0, nullptr},
    {pasteCode, Menu::edit, L"Paste as &code", nullptr, L"clipboard monospace snippet", {ctrlShift('V')}, 0, nullptr},
    {sourceCommand, Menu::edit, L"Note &source...", L"Edit note source", L"url link origin", {}, 0, nullptr},
    {findCommand, Menu::edit, L"&Find...", L"Find in note", L"search", {ctrl('F')}, 0, nullptr},
    {nextCommand, Menu::edit, L"Find &Next", nullptr, L"search match", {plain(VK_F3)}, 0, nullptr},
    {previousCommand, Menu::edit, L"Find &Previous", nullptr, L"search match", {shift(VK_F3)}, 0, nullptr},

    {historyCommand, Menu::library, L"&Version History...", nullptr, L"revisions restore earlier", {}, 0, nullptr},
    {trashCommand, Menu::library, L"&Move Note to Trash...", nullptr, L"delete remove", {}, 0, nullptr},
    {trashListCommand, Menu::library, L"&Trash...", L"Open Trash", L"deleted restore", {}, 0, nullptr},
    {emptyTrashCommand, Menu::library, L"&Empty Trash...", nullptr, L"delete permanently", {}, 0, nullptr},

    {searchLibrary, Menu::organize, L"&Search all notebooks", nullptr, L"find library", {ctrlShift('F')}, library, nullptr},
    {toggleSidebar, Menu::organize, L"Show or hide &sidebar", nullptr, L"library panel", {}, library, nullptr},
    {newPage, Menu::organize, L"&New note in selected notebook", nullptr, L"create page", {ctrlShift('N')}, library, nullptr},
    {renamePage, Menu::organize, L"Rename current &note...", nullptr, L"title", {}, library, nullptr},
    {movePage, Menu::organize, L"&Move current note...", nullptr, L"notebook file", {}, library, nullptr},
    {pageUp, Menu::organize, L"Move current note &up", nullptr, L"order reorder", {}, library, nullptr},
    {pageDown, Menu::organize, L"Move current note &down", nullptr, L"order reorder", {}, library, nullptr},
    {createBook, Menu::organize, L"&Create notebook...", nullptr, L"new notebook", {}, library, nullptr},
    {renameBook, Menu::organize, L"&Rename selected notebook...", nullptr, L"title", {}, library, nullptr},
    {bookUp, Menu::organize, L"Move notebook up", nullptr, L"order reorder", {}, library, nullptr},
    {bookDown, Menu::organize, L"Move notebook down", nullptr, L"order reorder", {}, library, nullptr},
    {removeBook, Menu::organize, L"Remo&ve selected notebook...", nullptr, L"delete notebook", {}, library, nullptr},

    {outline, Menu::study, L"Heading &outline", nullptr, L"headings contents", {}, library, nullptr},
    {ribbon, Menu::study, L"Add &ribbon...", nullptr, L"bookmark", {ctrlShift('B')}, library, nullptr},
    {question, Menu::study, L"Add &question...", nullptr, L"margin study", {ctrlShift('Q')}, library, nullptr},
    {studyPanel, Menu::study, L"Show &ribbons and questions", nullptr, L"study panel bookmarks", {}, library, nullptr},
    {revisionMode, Menu::study, L"Re&vision mode...", nullptr, L"review study quiz", {}, library, nullptr},

    {systemTheme, Menu::view, L"Follow &system", L"Theme: follow system", L"appearance dark light", {}, 0, nullptr},
    {lightTheme, Menu::view, L"&Light", L"Theme: light", L"appearance", {}, 0, nullptr},
    {darkTheme, Menu::view, L"&Dark", L"Theme: dark", L"appearance night", {}, 0, nullptr},
    {readingFont, Menu::view, L"Reading (&Segoe UI)", L"Font: reading (Segoe UI)", L"typeface paper", {}, 0, nullptr},
    {writingFont, Menu::view, L"&Handwriting (Segoe Print)", L"Font: handwriting (Segoe Print)", L"typeface paper", {}, 0, nullptr},
    {codeFont, Menu::view, L"&Monospace (Consolas)", L"Font: monospace (Consolas)", L"typeface paper", {}, 0, nullptr},
    {personalFont, Menu::view, L"&Personal font...", L"Font: personal font", L"typeface custom", {}, 0, nullptr},
    {cursiveTitle, Menu::view, L"&Cursive titles", nullptr, L"script heading paper", {}, 0, nullptr},
    {ruledPaper, Menu::view, L"&Ruled paper", nullptr, L"lines rules paper", {}, 0, nullptr},
    {wordWrap, Menu::view, L"&Word wrap", nullptr, L"lines horizontal scroll", {}, checkedAtStart, nullptr},
    {inheritCommand, Menu::view, L"Use &notebook defaults", nullptr, L"appearance paper", {}, 0, nullptr},
    {defaultsCommand, Menu::view, L"Make this the notebook de&fault", nullptr, L"appearance paper", {}, 0, nullptr},
    {zoomIn, Menu::view, L"Zoom &in", nullptr, L"larger bigger", {ctrl(VK_OEM_PLUS), ctrlShift(VK_OEM_PLUS), ctrl(VK_ADD)}, 0, nullptr},
    {zoomOut, Menu::view, L"Zoom &out", nullptr, L"smaller", {ctrl(VK_OEM_MINUS), ctrl(VK_SUBTRACT)}, 0, nullptr},
    {zoomReset, Menu::view, L"Reset &zoom", nullptr, L"100 actual size", {ctrl('0')}, 0, nullptr},
    {focusCommand, Menu::view, L"Focus &mode", nullptr, L"distraction free hide chrome", {plain(VK_F11)}, 0, nullptr},
    {leaveCommand, Menu::view, L"Leave &editor", nullptr, L"focus panels next region", {plain(VK_F6), shift(VK_F6)}, 0, nullptr},
    {motionBase, Menu::motion, L"Follow &Windows", L"Motion: follow Windows", L"animation", {}, 0, nullptr},
    {motionBase + 1, Menu::motion, L"&Full", L"Motion: full", L"animation", {}, 0, nullptr},
    {motionBase + 2, Menu::motion, L"&Reduced", L"Motion: reduced", L"animation", {}, 0, nullptr},
    {motionBase + 3, Menu::motion, L"&Off", L"Motion: off", L"animation none", {}, 0, nullptr},

    {roleBase, Menu::format, L"&Paragraph", L"Format as paragraph", L"body text role", {}, 0, nullptr},
    {roleBase + 1, Menu::format, L"&Title / Heading 1", L"Format as title / heading 1", L"h1 role", {}, 0, nullptr},
    {roleBase + 2, Menu::format, L"Heading &2", L"Format as heading 2", L"h2 role", {}, 0, nullptr},
    {roleBase + 3, Menu::format, L"Heading &3", L"Format as heading 3", L"h3 role", {}, 0, nullptr},
    {roleBase + 4, Menu::format, L"&List item", L"Format as list item", L"bullet role", {}, 0, nullptr},
    {roleBase + 5, Menu::format, L"&Quote", L"Format as quote", L"blockquote role", {}, 0, nullptr},
    {roleBase + 6, Menu::format, L"&Code", L"Format as code", L"monospace role", {}, 0, nullptr},
    {nestCommand, Menu::format, L"Increase list &depth", nullptr, L"indent nest", {}, 0, whenNestable},
    {unnestCommand, Menu::format, L"Decrease list d&epth", nullptr, L"outdent", {}, 0, whenNested},
    {alignBase, Menu::format, L"Align left", nullptr, L"alignment", {}, 0, nullptr},
    {alignBase + 1, Menu::format, L"Center", L"Align center", L"alignment", {}, 0, nullptr},
    {alignBase + 2, Menu::format, L"Align right", nullptr, L"alignment", {}, 0, nullptr},
    {alignBase + 3, Menu::format, L"Justify", nullptr, L"alignment", {}, 0, nullptr},
    {boldCommand, Menu::format, L"&Bold", nullptr, L"strong", {ctrl('B')}, 0, nullptr},
    {italicCommand, Menu::format, L"&Italic", nullptr, L"emphasis", {ctrl('I')}, 0, nullptr},
    {highlightCommand, Menu::format, L"&Highlight", nullptr, L"marker", {}, 0, nullptr},
    {inkBase, Menu::ink, L"&Automatic", L"Ink: automatic", L"colour color", {}, 0, nullptr},
    {inkBase + 1, Menu::ink, L"&Blue", L"Ink: blue", L"colour color", {}, 0, nullptr},
    {inkBase + 2, Menu::ink, L"&Green", L"Ink: green", L"colour color", {}, 0, nullptr},
    {inkBase + 3, Menu::ink, L"&Plum", L"Ink: plum", L"colour color purple", {}, 0, nullptr},

    // Buttons and keys outside the menus.
    {doneCommand, Menu::none, L"&Done", L"Done with Quick Note", L"finish close capture", {ctrl(VK_RETURN)}, quickOnly, nullptr},
    {retryCommand, Menu::none, L"&Retry", L"Retry saving", L"save error", {}, contextual, nullptr},
    {moreCommand, Menu::none, L"F&ormat", L"Format menu", L"", {}, contextual, nullptr},
    {previousHits, Menu::none, L"Back", L"Previous results", L"", {}, panel, nullptr},
    {nextHits, Menu::none, L"Next", L"Next results", L"", {}, panel, nullptr},
    {openHit, Menu::none, L"Open", L"Open selected result", L"", {}, panel, nullptr},
    {hideLibrary, Menu::none, L"Hide", L"Hide library", L"sidebar", {}, panel, nullptr},
    {bookMenu, Menu::none, L"Manage", L"Manage notebooks", L"", {}, panel, nullptr},
    {gotoMark, Menu::none, L"Go to", L"Go to selected mark", L"", {}, panel, nullptr},
    {reattach, Menu::none, L"Reattach", L"Reattach question", L"", {}, panel, nullptr},
    {removeMark, Menu::none, L"Remove", L"Remove mark", L"", {}, panel, nullptr},
    {panelClose, Menu::none, L"Close", L"Close study panel", L"", {}, panel, nullptr},

    // chrome=new only.
    {paletteCommand, Menu::none, L"Search", L"Search notes and commands", L"palette go to jump open find quick",
     {ctrl('K')}, modern, nullptr},
    {commandPalette, Menu::none, L"Commands", L"Show all commands", L"palette menu actions", {ctrlShift('P')}, modern, nullptr},
    {closeFind, Menu::none, L"Close", L"Close find bar", L"", {}, contextual | modern, nullptr},
    {matchCase, Menu::none, L"Match case", L"Find: match case", L"", {}, contextual | modern, nullptr},
    {rowOpen, Menu::none, L"&Open", L"Open note", L"", {}, row, nullptr},
    {rowRename, Menu::none, L"&Rename", L"Rename note", L"", {}, row, nullptr},
    {rowMove, Menu::none, L"&Move to...", L"Move note to notebook", L"", {}, row, nullptr},
    {rowTrash, Menu::none, L"Move to &Trash", L"Move note to Trash", L"", {}, row, nullptr},
    {rowRestore, Menu::none, L"&Restore", L"Restore note", L"", {}, row, nullptr},
    {rowPurge, Menu::none, L"&Delete forever...", L"Delete note forever", L"", {}, row, nullptr},
    {rowUp, Menu::none, L"Move &up", L"Move note up", L"", {}, row, nullptr},
    {rowDown, Menu::none, L"Move &down", L"Move note down", L"", {}, row, nullptr},
    {rowNewNote, Menu::none, L"&New note", L"New note in this notebook", L"", {}, row, nullptr},
    {rowNewBook, Menu::none, L"New note&book...", L"Create notebook", L"", {}, row, nullptr},
    {rowBookMenu, Menu::none, L"More", L"Notebook actions", L"", {}, row, nullptr},
    {rowCopyTitle, Menu::none, L"&Copy title", L"Copy note title", L"", {}, row, nullptr},
    {undoTrash, Menu::none, L"Undo", L"Undo move to Trash", L"", {}, row, nullptr},
    {undoOrganize, Menu::none, L"Undo", L"Undo move or removed notebook", L"", {}, row, nullptr},
    {listDrawer, Menu::none, L"Notes", L"Show or hide the note list", L"", {}, row, nullptr},

    // chrome=new U3: writing settings, paper styles, the toolbar menus and the selection bubble.
    {toolbarCommand, Menu::none, L"Show format &toolbar", L"Show format toolbar", L"formatting buttons bar", {}, modern, nullptr},
    {hideToolbarCommand, Menu::none, L"&Hide toolbar while typing", L"Hide toolbar while typing", L"formatting fade quiet",
     {}, modern, nullptr},
    {autoformatCommand, Menu::none, L"Format as you t&ype", L"Format as you type", L"markdown shortcuts autoformat slash",
     {}, modern, nullptr},
    {paperBase, Menu::none, L"&Notebook", L"Paper: Notebook", L"style handwriting ruled cursive", {}, modern, nullptr},
    {paperBase + 1, Menu::none, L"&Clean", L"Paper: Clean", L"style plain segoe", {}, modern, nullptr},
    {paperBase + 2, Menu::none, L"&Study", L"Paper: Study", L"style handwriting ruled wide margin", {}, modern, nullptr},
    {paperBase + 3, Menu::none, L"N&ight", L"Paper: Night", L"style dark paper", {}, modern, nullptr},
    {paperMenu, Menu::none, L"Paper style", L"Paper style menu", L"", {}, contextual | modern, nullptr},
    {styleMenu, Menu::none, L"Paragraph style", L"Paragraph style menu", L"", {}, contextual | modern, nullptr},
    {alignMenu, Menu::none, L"Alignment", L"Alignment menu", L"", {}, contextual | modern, nullptr},
    {toolbarOverflow, Menu::none, L"More formatting", L"More formatting menu", L"", {}, contextual | modern, nullptr},
    {bubbleCommand, Menu::none, L"Selection actions", L"Show selection actions", L"bubble format bold italic",
     {ctrl(VK_OEM_PERIOD)}, modern, nullptr},
    {copyMarkdown, Menu::none, L"Copy as &Markdown", L"Copy as Markdown", L"md clipboard ai chat", {}, modern, nullptr},
    {copyCodeCommand, Menu::none, L"Copy code &block", L"Copy code block", L"clipboard snippet", {}, modern, whenInCode},
    {checklistCommand, Menu::none, L"C&hecklist item", L"Format as checklist item", L"task todo to-do checkbox tick role", {}, modern,
     nullptr},
    {toggleTaskCommand, Menu::none, L"Mark &done or not done", L"Mark checklist item done or not done",
     L"task todo to-do checkbox tick complete", {ctrlShift(VK_RETURN)}, modern, whenInTask},
    {dateCommand, Menu::none, L"Insert today's &date", L"Insert today's date", L"date today time stamp", {}, modern, nullptr},

    // chrome=new U4.
    {settingsCommand, Menu::none, L"&Settings", L"Open Settings", L"preferences options appearance backup shortcut motion",
     {ctrl(VK_OEM_COMMA)}, modern | normalOnly, nullptr},
    {keyboardCommand, Menu::none, L"&Keyboard shortcuts", L"Keyboard shortcuts", L"keys help hotkeys cheat sheet list", {ctrl(VK_OEM_2)}, modern,
     nullptr},
    {quickBookCommand, Menu::none, L"Note&book...", L"Choose the notebook for this Quick Note", L"file move inbox", {}, modern | quickOnly, nullptr},
    {openInPaperly, Menu::none, L"&Open in Paperly", L"Open this note in Paperly", L"library window full", {}, modern | quickOnly, nullptr},
    {keepOnTopCommand, Menu::none, L"&Keep on top", L"Keep Quick Note on top", L"pin always above windows", {}, modern | quickOnly, nullptr},
    {noteInfoCommand, Menu::none, L"Note &info", L"Note info", L"source url reference created words versions details",
     {}, modern, nullptr},
    {reviewCommand, Menu::none, L"Review", L"Review due questions", L"spaced study quiz cards remember", {}, modern, nullptr},
    // chrome=new U6.
    {linkCommand, Menu::none, L"&Link to note...", L"Link to note", L"wiki backlink connect reference [[", {}, modern | normalOnly, nullptr},
    {unlinkCommand, Menu::none, L"Remove lin&k", L"Remove link", L"unlink note", {}, modern | normalOnly, whenInLink},
    {openLinkCommand, Menu::none, L"&Open linked note", L"Open linked note", L"follow link go", {}, modern | normalOnly, whenInLink},
    {pinCommand, Menu::none, L"&Pin or unpin note", L"Pin or unpin note", L"top keep favourite favorite star", {{FCONTROL | FALT, 'P'}},
     modern | normalOnly, nullptr},
    {todayCommand, Menu::none, L"&Today", L"Open today's note", L"journal diary daily date", {ctrl('D')}, modern | normalOnly, nullptr},
    {sortCommand, Menu::none, L"&Sort Inbox", L"Sort Inbox", L"file quick notes organize move triage empty", {}, modern | normalOnly,
     nullptr},
    {backCommand, Menu::none, L"Go &back", L"Go back", L"previous earlier last note history", {{FALT, VK_LEFT}}, modern | normalOnly, nullptr},
    {forwardCommand, Menu::none, L"Go &forward", L"Go forward", L"next later note history", {{FALT, VK_RIGHT}}, modern | normalOnly,
     nullptr},
    {switchCommand, Menu::none, L"S&witch note", L"Switch note", L"recent open last tab jump", {ctrl(VK_TAB)}, modern | normalOnly,
     nullptr},
    {rowPin, Menu::none, L"&Pin to top", L"Pin or unpin this note", L"", {}, row, nullptr},
    {copyForAi, Menu::none, L"Copy for &AI", L"Copy for AI", L"md markdown clipboard chat claude chatgpt notebook source",
     {}, modern, nullptr},
    {rowCopyMarkdown, Menu::none, L"Copy as Mar&kdown", L"Copy note as Markdown", L"", {}, row, nullptr},
    {rowCopyForAi, Menu::none, L"Copy for &AI", L"Copy note for AI", L"", {}, row, nullptr},
    {pastePlain, Menu::none, L"Paste p&lain text", L"Paste plain text", L"clipboard raw markdown unformatted",
     {{FCONTROL | FSHIFT | FALT, 'V'}}, modern, nullptr},
    {exportShowCommand, Menu::none, L"Show in folder", L"Show the exported file", L"", {}, contextual | modern, nullptr},
    {backupSettingsCommand, Menu::none, L"Daily backup", L"Open the daily backup settings", L"automatic backups folder onedrive copy", {}, modern, nullptr},
};

// {id, none}: command. {0, none}: separator. {0, submenu}: submenu.
struct Entry {
    UINT id;
    Menu submenu;
};
constexpr Entry separator{0, Menu::none};
constexpr Entry popup(Menu menu) { return {0, menu}; }
constexpr Entry item(UINT id) { return {id, Menu::none}; }

constexpr Entry barLayout[] = {popup(Menu::file), popup(Menu::edit), popup(Menu::library), popup(Menu::view), popup(Menu::format)};
constexpr Entry fileLayout[] = {item(quickCommand), item(inboxCommand), item(saveCommand), item(copyFileCommand),
    item(recoverCommand), item(exportCommand), separator, item(backupCommand), item(restoreLibraryCommand), separator,
    popup(Menu::hotkey), item(exitCommand)};
constexpr Entry hotkeyLayout[] = {item(hotkeyDefault), item(hotkeyAlternate), item(hotkeyOff)};
constexpr Entry editLayout[] = {item(undoCommand), item(redoCommand), separator, item(cutCommand), item(copyCommand),
    item(pasteCommand), item(pasteCode), item(sourceCommand), separator, item(findCommand), item(nextCommand),
    item(previousCommand)};
constexpr Entry libraryLayout[] = {item(historyCommand), item(trashCommand), item(trashListCommand), item(emptyTrashCommand)};
constexpr Entry organizeLayout[] = {item(searchLibrary), item(toggleSidebar), item(newPage), item(renamePage),
    item(movePage), item(pageUp), item(pageDown), separator, item(createBook), item(renameBook), item(bookUp),
    item(bookDown), item(removeBook)};
constexpr Entry studyLayout[] = {item(outline), item(ribbon), item(question), item(studyPanel), item(revisionMode)};
constexpr Entry viewLayout[] = {item(systemTheme), item(lightTheme), item(darkTheme), separator, item(readingFont),
    item(writingFont), item(codeFont), item(personalFont), item(cursiveTitle), separator, item(ruledPaper),
    item(wordWrap), item(inheritCommand), item(defaultsCommand), separator, item(zoomIn), item(zoomOut),
    item(zoomReset), item(focusCommand), item(leaveCommand), popup(Menu::motion)};
constexpr Entry motionLayout[] = {item(motionBase), item(motionBase + 1), item(motionBase + 2), item(motionBase + 3)};
constexpr Entry formatLayout[] = {item(roleBase), item(roleBase + 1), item(roleBase + 2), item(roleBase + 3),
    item(roleBase + 4), item(roleBase + 5), item(roleBase + 6), item(nestCommand), item(unnestCommand), separator,
    item(alignBase), item(alignBase + 1), item(alignBase + 2), item(alignBase + 3), separator, item(boldCommand),
    item(italicCommand), item(highlightCommand), popup(Menu::ink)};
constexpr Entry inkLayout[] = {item(inkBase), item(inkBase + 1), item(inkBase + 2), item(inkBase + 3)};

std::span<const Entry> layout(Menu menu) {
    switch (menu) {
    case Menu::bar: return barLayout;
    case Menu::file: return fileLayout;
    case Menu::hotkey: return hotkeyLayout;
    case Menu::edit: return editLayout;
    case Menu::library: return libraryLayout;
    case Menu::organize: return organizeLayout;
    case Menu::study: return studyLayout;
    case Menu::view: return viewLayout;
    case Menu::motion: return motionLayout;
    case Menu::format: return formatLayout;
    case Menu::ink: return inkLayout;
    case Menu::none: break;
    }
    return {};
}

HMENU& handle(MenuSet& set, Menu menu) {
    switch (menu) {
    case Menu::bar: return set.bar;
    case Menu::file: return set.file;
    case Menu::hotkey: return set.hotkey;
    case Menu::edit: return set.edit;
    case Menu::library: return set.library;
    case Menu::organize: return set.organize;
    case Menu::study: return set.study;
    case Menu::view: return set.view;
    case Menu::motion: return set.motion;
    case Menu::format: return set.format;
    case Menu::ink: return set.ink;
    case Menu::none: break;
    }
    throw std::logic_error("No menu handle");
}
}

std::span<const CommandInfo> commandTable() { return table; }

const CommandInfo* lookupCommand(UINT id) {
    const auto found = std::ranges::find(table, id, &CommandInfo::id);
    return found == std::end(table) ? nullptr : &*found;
}

std::wstring commandTitle(const CommandInfo& command) {
    if (command.title) return command.title;
    std::wstring title;
    for (const wchar_t* c = command.label; *c; ++c) {
        if (*c == L'&') {
            if (c[1] != L'&') continue;
            ++c;
        }
        title += *c;
    }
    if (title.ends_with(L"...")) title.resize(title.size() - 3);
    return title;
}

std::wstring shortcutText(Key key) {
    if (!key) return {};
    std::wstring text;
    if (key.modifiers & FCONTROL) text += L"Ctrl+";
    if (key.modifiers & FALT) text += L"Alt+";
    if (key.modifiers & FSHIFT) text += L"Shift+";
    const auto k = key.key;
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) text += static_cast<wchar_t>(k);
    else if (k >= VK_F1 && k <= VK_F24) text += L"F" + std::to_wstring(k - VK_F1 + 1);
    else switch (k) {
    case VK_OEM_PLUS: text += L"+"; break;
    case VK_OEM_MINUS: text += L"-"; break;
    case VK_OEM_2: text += L"/"; break;
    case VK_OEM_PERIOD: text += L"."; break;
    case VK_OEM_COMMA: text += L","; break;
    case VK_ADD: text += L"Num +"; break;
    case VK_SUBTRACT: text += L"Num -"; break;
    case VK_RETURN: text += L"Enter"; break;
    case VK_INSERT: text += L"Ins"; break;
    case VK_DELETE: text += L"Del"; break;
    case VK_ESCAPE: text += L"Esc"; break;
    case VK_TAB: text += L"Tab"; break;
    case VK_SPACE: text += L"Space"; break;
    case VK_LEFT: text += L"Left"; break;
    case VK_RIGHT: text += L"Right"; break;
    case VK_UP: text += L"Up"; break;
    case VK_DOWN: text += L"Down"; break;
    default: text += L"Key " + std::to_wstring(k); break;
    }
    return text;
}

std::wstring menuText(const CommandInfo& command) {
    std::wstring text = command.label;
    if (command.keys[0]) text += L"\t" + shortcutText(command.keys[0]);
    return text;
}

bool commandAvailable(const CommandInfo& command, const CommandState& state) {
    if ((command.flags & normalOnly) && state.quick) return false;
    if ((command.flags & modernOnly) && !state.modern) return false;
    if ((command.flags & quickOnly) && !state.quick) return false;
    return !command.enabled || command.enabled(state);
}

const wchar_t* menuTitle(Menu menu) {
    switch (menu) {
    case Menu::file: return L"&File";
    case Menu::hotkey: return L"Quick Note s&hortcut";
    case Menu::edit: return L"&Edit";
    case Menu::library: return L"&Library";
    case Menu::organize: return L"&Organize";
    case Menu::study: return L"&Study";
    case Menu::view: return L"&View";
    case Menu::motion: return L"Mo&tion";
    case Menu::format: return L"F&ormat";
    case Menu::ink: return L"Note i&nk";
    case Menu::bar:
    case Menu::none: break;
    }
    return L"";
}

MenuSet buildClassicMenus() {
    MenuSet set;
    constexpr Menu all[]{Menu::file, Menu::hotkey, Menu::edit, Menu::library, Menu::organize, Menu::study,
                         Menu::view, Menu::motion, Menu::format, Menu::ink};
    set.bar = CreateMenu();
    if (!set.bar) throw std::runtime_error("Could not create the menu bar");
    for (const auto menu : all) {
        handle(set, menu) = CreatePopupMenu();
        if (!handle(set, menu)) throw std::runtime_error("Could not create a menu");
    }
    const auto fill = [&](Menu menu) {
        const auto target = handle(set, menu);
        for (const auto& entry : layout(menu)) {
            if (entry.submenu != Menu::none) {
                AppendMenuW(target, MF_POPUP, reinterpret_cast<UINT_PTR>(handle(set, entry.submenu)), menuTitle(entry.submenu));
            } else if (!entry.id) {
                AppendMenuW(target, MF_SEPARATOR, 0, nullptr);
            } else {
                const auto* command = lookupCommand(entry.id);
                if (!command) throw std::logic_error("Menu item without a command");
                const UINT state = (command->flags & grayedAtStart ? MF_GRAYED : 0u) |
                                   (command->flags & checkedAtStart ? MF_CHECKED : 0u);
                AppendMenuW(target, MF_STRING | state, command->id, menuText(*command).c_str());
            }
        }
    };
    fill(Menu::bar);
    for (const auto menu : all) fill(menu);
    return set;
}

void enableCommands(HMENU menu, const CommandState& state) {
    if (!menu) return;
    for (const auto& command : table) {
        if (!command.enabled) continue;
        EnableMenuItem(menu, command.id, MF_BYCOMMAND | (command.enabled(state) ? MF_ENABLED : MF_GRAYED));
    }
}

std::vector<ACCEL> acceleratorKeys(bool modern) {
    std::vector<ACCEL> keys;
    for (const auto& command : table) {
        if ((command.flags & modernOnly) && !modern) continue;
        for (const auto key : command.keys)
            if (key) keys.push_back(ACCEL{static_cast<BYTE>(FVIRTKEY | key.modifiers), key.key, static_cast<WORD>(command.id)});
    }
    return keys;
}

HACCEL createAccelerators(bool modern) {
    auto keys = acceleratorKeys(modern);
    return CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()));
}

namespace {
std::wstring folded(std::wstring_view text) {
    std::wstring value(text);
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

bool wordStart(const std::wstring& text, std::size_t at) {
    return at == 0 || !IsCharAlphaNumericW(text[at - 1]);
}

// 3: starts a title word. 2: inside the title. 1: in the keywords or shortcut. 0: absent.
int score(const std::wstring& title, const std::wstring& extra, const std::wstring& word) {
    int best = 0;
    for (auto at = title.find(word); at != std::wstring::npos; at = title.find(word, at + 1)) {
        best = std::max(best, wordStart(title, at) ? 3 : 2);
        if (best == 3) break;
    }
    if (!best && extra.find(word) != std::wstring::npos) best = 1;
    return best;
}
}

std::vector<const CommandInfo*> matchCommands(std::wstring_view query, const CommandState& state) {
    const auto needle = folded(query);
    std::vector<std::wstring> words;
    for (std::size_t i = needle.find_first_not_of(L" \t"); i != std::wstring::npos;) {
        const auto end = needle.find_first_of(L" \t", i);
        words.push_back(needle.substr(i, end == std::wstring::npos ? std::wstring::npos : end - i));
        i = needle.find_first_not_of(L" \t", end);
    }
    std::vector<std::pair<int, const CommandInfo*>> ranked;
    for (const auto& command : table) {
        if ((command.flags & contextual) || !commandAvailable(command, state)) continue;
        const auto title = folded(commandTitle(command));
        auto extra = folded(command.keywords ? command.keywords : L"");
        for (const auto key : command.keys) if (key) extra += L" " + folded(shortcutText(key));
        int total = 0;
        for (const auto& word : words) {
            const int found = score(title, extra, word);
            if (!found) { total = -1; break; }
            total += found;
        }
        if (total < 0) continue;
        if (!words.empty() && title == needle) total += 100;
        else if (!words.empty() && title.starts_with(needle)) total += 10;
        ranked.push_back({total, &command});
    }
    std::ranges::stable_sort(ranked, [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<const CommandInfo*> result;
    result.reserve(ranked.size());
    for (const auto& [rank, command] : ranked) result.push_back(command);
    return result;
}

namespace {
constexpr const wchar_t* groupFind = L"Find and go";
constexpr const wchar_t* groupNotes = L"Notes";
constexpr const wchar_t* groupWriting = L"Writing";
constexpr const wchar_t* groupView = L"View";
constexpr const wchar_t* groupList = L"In the note list";

const wchar_t* shortcutGroup(const CommandInfo& command) {
    switch (command.id) {
    case quickCommand: case newPage: case saveCommand: case doneCommand: case exportCommand: case pinCommand: case todayCommand:
        return groupNotes;
    case zoomIn: case zoomOut: case zoomReset: case focusCommand: case leaveCommand: case settingsCommand: case keyboardCommand:
        return groupView;
    case paletteCommand: case commandPalette: case inboxCommand: case searchLibrary: case findCommand: case nextCommand:
    case previousCommand: case backCommand: case forwardCommand: case switchCommand:
        return groupFind;
    default: return groupWriting;
    }
}

// Keys that a page or a list handles itself, so they are not accelerators.
struct PlaceKey {
    const wchar_t *group, *title, *keys, *keywords;
    bool library;  // Not in Quick Note.
};
constexpr PlaceKey placeKeys[]{
    {groupWriting, L"Insert menu, on an empty line", L"/", L"slash heading list code quote date", false},
    {groupWriting, L"Link to a note", L"[[", L"wiki backlink", true},
    {groupWriting, L"Indent code", L"Tab", L"code block", false},
    {groupWriting, L"Outdent code", L"Shift+Tab", L"unindent code block", false},
    {groupList, L"Open the note", L"Enter", L"", true},
    {groupList, L"Rename a note or notebook", L"F2", L"title", true},
    {groupList, L"Move a note to Trash", L"Del", L"delete remove", true},
    {groupList, L"Move a note or notebook up", L"Ctrl+Shift+Up", L"order reorder", true},
    {groupList, L"Move a note or notebook down", L"Ctrl+Shift+Down", L"order reorder", true},
    {groupList, L"Every action for the row", L"Shift+F10", L"menu context right click", true},
};
}

std::vector<KeyHelp> matchShortcuts(std::wstring_view query, bool quick, std::wstring_view quickKeys) {
    const auto needle = folded(query);
    std::vector<KeyHelp> result;
    const auto add = [&](const wchar_t* group, std::wstring title, std::wstring keys, std::wstring_view keywords) {
        const auto all = folded(title + L" " + keys + L" " + group + L" " + std::wstring(keywords));
        for (std::size_t i = needle.find_first_not_of(L" \t"); i != std::wstring::npos;) {
            const auto end = std::min(needle.find_first_of(L" \t", i), needle.size());
            if (all.find(needle.substr(i, end - i)) == std::wstring::npos) return;
            i = needle.find_first_not_of(L" \t", end);
        }
        result.push_back({group, std::move(title), std::move(keys)});
    };
    for (const auto* group : {groupNotes, groupFind, groupWriting, groupView, groupList}) {
        if (group == groupNotes && !quickKeys.empty())
            add(group, L"Quick Note from any program", std::wstring(quickKeys), L"global hotkey capture");
        for (const auto& command : table) {
            if (!command.keys[0] || shortcutGroup(command) != group || (quick && (command.flags & normalOnly))) continue;
            std::wstring keys;
            for (const auto key : command.keys) {
                if (!key) continue;
                // One key on the keyboard types both + and =, and the numeric pad repeats it: the first says enough.
                if (!keys.empty() && (command.id == zoomIn || command.id == zoomOut)) break;
                keys += (keys.empty() ? L"" : L" or ") + shortcutText(key);
            }
            add(group, commandTitle(command), std::move(keys), command.keywords ? command.keywords : L"");
        }
        for (const auto& key : placeKeys)
            if (key.group == group && !(quick && key.library)) add(group, key.title, key.keys, key.keywords);
    }
    return result;
}
}
