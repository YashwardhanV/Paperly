#pragma once
// One table of every command. Menus and accelerators are generated from it, and
// the U1 palette and U3 toolbar will read it too. Command ids are part of the
// test-harness contract: tests send WM_COMMAND and read menu states by number,
// so never renumber an existing command.

#include <windows.h>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace paperly {
constexpr UINT saveCommand = 200, quickCommand = 201, doneCommand = 202, inboxCommand = 203;
constexpr UINT retryCommand = 204, copyFileCommand = 205, exitCommand = 206, copyCommand = 207;
constexpr UINT pasteCommand = 208, cutCommand = 209;
constexpr UINT hotkeyDefault = 210, hotkeyAlternate = 211, hotkeyOff = 212;
constexpr UINT undoCommand = 213, redoCommand = 214, historyCommand = 215, trashCommand = 216;
constexpr UINT trashListCommand = 217, emptyTrashCommand = 218, backupCommand = 219, restoreLibraryCommand = 220;
constexpr UINT exportCommand = 221, recoverCommand = 222;
constexpr UINT findCommand = 223, nextCommand = 224, previousCommand = 225;
constexpr UINT systemTheme = 226, lightTheme = 227, darkTheme = 228;
constexpr UINT readingFont = 229, writingFont = 230, codeFont = 231;
constexpr UINT ruledPaper = 232, wordWrap = 233;
constexpr UINT personalFont = 234, cursiveTitle = 235, defaultsCommand = 236, inheritCommand = 237;
constexpr UINT zoomIn = 238, zoomOut = 239, zoomReset = 240, focusCommand = 241, leaveCommand = 242;
constexpr UINT pasteCode = 243, sourceCommand = 244, moreCommand = 245;
// chrome=new only (U1, U2): the palette, the find bar and the note list actions.
constexpr UINT paletteCommand = 246, commandPalette = 247, closeFind = 248, matchCase = 249;
constexpr UINT roleBase = 250, checklistCommand = 257, alignBase = 260, nestCommand = 264, unnestCommand = 265;
constexpr UINT inkBase = 270, italicCommand = 280, boldCommand = 281, highlightCommand = 282;
constexpr UINT motionBase = 290;
// chrome=new U3: the format toolbar, paper styles, writing settings and the selection bubble.
// paperBase + 0..3 are Notebook, Clean, Study and Night.
constexpr UINT toolbarCommand = 300, hideToolbarCommand = 301, autoformatCommand = 302, paperBase = 303;
constexpr UINT paperMenu = 307, styleMenu = 308, alignMenu = 309, bubbleCommand = 310, copyMarkdown = 311;
constexpr UINT copyCodeCommand = 312, dateCommand = 313, toolbarOverflow = 314;
// chrome=new U4: the Settings page and Note info.
constexpr UINT settingsCommand = 315, noteInfoCommand = 316, exportShowCommand = 317, reviewCommand = 318;
// chrome=new U6.
constexpr UINT pastePlain = 319, copyForAi = 320, toggleTaskCommand = 321;
constexpr UINT linkCommand = 322, unlinkCommand = 323, openLinkCommand = 324;
constexpr UINT pinCommand = 325, todayCommand = 326, sortCommand = 327;
constexpr UINT backCommand = 328, forwardCommand = 329, switchCommand = 330;  // U6: the notes of this session.
constexpr UINT backupSettingsCommand = 331;  // U6: Settings, at the daily backup.
constexpr UINT keyboardCommand = 332;        // U7: every shortcut, on one sheet.
// U7: Quick Note's title bar and footer.
constexpr UINT quickBookCommand = 333, openInPaperly = 334, keepOnTopCommand = 335;

// Library and study panel commands and control ids, in their Phase 4 order.
enum PanelCommand : UINT {
    searchLibrary = 400, booksBox, searchBox, modeBox, scopeBox, resultsList, previousHits, nextHits,
    matchInfo, openHit, newPage, createBook, renameBook, removeBook, renamePage, movePage, pageUp,
    pageDown, bookUp, bookDown, toggleSidebar, studyPanel, ribbon, question, outline, revisionMode,
    marksList, gotoMark, reattach, removeMark, panelClose, studyInfo, bookMenu, hideLibrary
};

// chrome=new note list and sidebar actions. They act on the focused row, so the
// palette does not list them.
enum RowCommand : UINT {
    rowOpen = 440, rowRename, rowMove, rowTrash, rowRestore, rowPurge, rowUp, rowDown, rowNewNote,
    rowNewBook, rowBookMenu, rowCopyTitle, undoTrash, listDrawer,
    rowCopyMarkdown, rowCopyForAi, rowPin,
    undoOrganize  // U7: the toast's Undo for a move or a removed notebook.
};

enum class Menu : unsigned char { none, bar, file, hotkey, edit, library, organize, study, view, motion, format, ink };

// An accelerator: ACCEL modifier flags (FCONTROL, FSHIFT, FALT) and a virtual key.
struct Key {
    BYTE modifiers{};
    WORD key{};
    constexpr explicit operator bool() const { return key != 0; }
};

enum CommandFlags : unsigned {
    normalOnly = 1u << 0,     // Needs the library: hidden in Quick Note.
    quickOnly = 1u << 1,      // Only meaningful in Quick Note.
    contextual = 1u << 2,     // Acts on a panel selection or opens a menu; not listed in the palette.
    grayedAtStart = 1u << 3,
    checkedAtStart = 1u << 4,
    modernOnly = 1u << 5,     // chrome=new only: no classic menu or accelerator.
};

// What the enabled checks need to know about the window.
struct CommandState {
    bool quick{}, conflict{}, canNest{}, canUnnest{}, modern{};
    // U3: the caret is in a code block; text is selected.
    bool inCode{}, selection{};
    bool inTask{};  // U6: the caret is in a checklist item.
    bool inLink{};  // U6: the caret is inside a link, or the selection touches one.
};

struct CommandInfo {
    UINT id;
    Menu menu;                  // Where the classic menu shows it, or none.
    const wchar_t* label;       // Menu text with its & mnemonic and without the shortcut.
    const wchar_t* title;       // Palette title; nullptr derives it from label.
    const wchar_t* keywords;    // Extra words the palette matches.
    std::array<Key, 3> keys;    // The first one is shown in menus.
    unsigned flags;
    bool (*enabled)(const CommandState&);
};

std::span<const CommandInfo> commandTable();
const CommandInfo* lookupCommand(UINT id);
// Plain title for search and the palette: no mnemonic, no trailing ellipsis.
std::wstring commandTitle(const CommandInfo& command);
std::wstring shortcutText(Key key);
// label, then a tab and the first shortcut, as classic menus show it.
std::wstring menuText(const CommandInfo& command);
bool commandAvailable(const CommandInfo& command, const CommandState& state);

// The classic menus, built from the table. bar holds File, Edit, Library, View
// and Format. organize and study are left detached: the window attaches them
// outside Quick Note. Call DestroyMenu on whatever is not attached to a window.
struct MenuSet {
    HMENU bar{}, file{}, hotkey{}, edit{}, library{}, organize{}, study{}, view{}, motion{}, format{}, ink{};
};
MenuSet buildClassicMenus();
const wchar_t* menuTitle(Menu menu);
// Applies every enabled check in the table to the items of menu and its submenus.
void enableCommands(HMENU menu, const CommandState& state);

// Classic keys by default. modern adds the chrome=new keys such as Ctrl+K.
std::vector<ACCEL> acceleratorKeys(bool modern = false);
HACCEL createAccelerators(bool modern = false);

// Commands the palette lists for query, best match first: every word of the
// query must start a word of the title, or appear in the title or keywords. An
// empty query lists every command in table order. Contextual commands and those
// unavailable in state are never listed.
std::vector<const CommandInfo*> matchCommands(std::wstring_view query, const CommandState& state);

// The keyboard sheet's rows (U7), group by group: every command that has a key, and the few keys
// that belong to one place, such as F2 in the note list. Every word of the query must appear in
// the title, the keywords, the group or the keys. quick leaves out what needs the library.
struct KeyHelp {
    const wchar_t* group;
    std::wstring title, keys;
};
std::vector<KeyHelp> matchShortcuts(std::wstring_view query, bool quick, std::wstring_view quickKeys);
}
