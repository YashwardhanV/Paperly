// U0 exit gate: every command in the menus exists in Commands, and the menus and
// accelerators generated from the table match Phase 8 exactly (chrome=classic).
#include "commands.h"
#include "trail.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace paperly;

namespace {
int failures{};

void require(bool value, const std::string& message) {
    if (!value) {
        std::printf("FAIL %s\n", message.c_str());
        ++failures;
    }
}

std::string narrow(const std::wstring& text) {
    std::string out;
    for (const auto c : text) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

void shortcuts() {
    const auto all = matchShortcuts(L"", false, L"Ctrl+Alt+N");
    require(all.front().keys == L"Ctrl+Alt+N", "Quick Note from any program comes first");
    require(matchShortcuts(L"", false, L"").size() == all.size() - 1, "a shortcut that is off is not listed");
    // Every key the window answers to is there, once per command.
    std::size_t keyed = 0;
    for (const auto& command : commandTable()) {
        if (!command.keys[0]) continue;
        ++keyed;
        const auto first = shortcutText(command.keys[0]);
        require(std::ranges::any_of(all, [&](const KeyHelp& s) { return s.title == commandTitle(command) && s.keys.starts_with(first); }),
                "every command with a key is listed");
    }
    require(all.size() == keyed + 11, "and the keys of one place");
    for (std::size_t i = 1; i < all.size(); ++i)
        require(all[i].group == all[i - 1].group ||
                std::none_of(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(i), [&](const KeyHelp& s) { return s.group == all[i].group; }),
                "a group is in one piece");
    require(matchShortcuts(L"ctrl+/", false, L"").size() == 1 && matchShortcuts(L"HOTKEY trash", false, L"").empty(), "every word must match");
    require(matchShortcuts(L"reorder up", false, L"").front().keys == L"Ctrl+Shift+Up", "keywords match");
    require(matchShortcuts(L"cut", false, L"").front().keys == L"Ctrl+X or Shift+Del", "every key of a command");
    require(std::ranges::none_of(matchShortcuts(L"", true, L""), [](const KeyHelp& s) { return s.keys == L"Ctrl+D" || s.keys == L"F2"; }),
            "Quick Note leaves out library keys");
}

void trail() {
    using Ids = std::vector<NoteId>;
    Trail t;
    require(t.toward(true, 0).empty() && t.toward(false, 0).empty() && t.recent().empty(), "an empty trail");
    for (const NoteId id : {1, 2, 3, 3, 0, 1, 4}) t.visit(id);
    require(t.recent() == Ids{4, 1, 3, 2}, "recent: latest first, each once");
    require(t.toward(true, 4) == Ids{1, 3, 2} && t.toward(false, 4).empty(), "back from the end");
    require(t.toward(true, 0) == Ids{4, 1, 3, 2}, "back from a new page leads to the note before it");
    t.step(true, 1);
    require(t.toward(true, 4) == Ids{3, 2} && t.toward(false, 4) == Ids{4}, "a second step continues from the first");
    t.step(true, 3);
    t.visit(4);  // The open note was saved on the way.
    t.visit(3);
    require(t.toward(false, 3) == Ids{1, 4} && t.toward(true, 3) == Ids{2, 1}, "two steps back");
    t.step(false, 1);
    t.settle();
    require(t.toward(false, 3) == Ids{1, 4}, "a step that failed is forgotten");
    t.step(false, 4);  // 1 is in Trash: it is passed over.
    t.visit(4);
    require(t.toward(false, 4).empty(), "passed over");
    t.step(true, 2);
    t.visit(2);
    t.visit(9);
    require(t.toward(false, 9).empty() && t.toward(true, 9) == Ids{2, 1}, "a new note drops what was ahead");
    // Back from a new page with text: it is saved first, and is then one step ahead.
    t.step(true, 9);
    t.visit(10, true);
    t.visit(9);
    require(t.toward(false, 9) == Ids{10} && t.toward(true, 9) == Ids{2, 1}, "a note saved on the way out is ahead");
    for (NoteId id = 100; id < 350; ++id) t.visit(id);
    require(t.recent().size() == 100 && t.toward(true, 349).size() == 99, "a long session is bounded");
    t.clear();
    require(t.recent().empty() && t.toward(true, 1).empty(), "cleared");
}

constexpr UINT separator = 0, submenu = 0xFFFFFFFF;
struct Item {
    UINT id;
    const wchar_t* text;
    UINT state;
};

// Copied from the Phase 8 createControls() before the table existed.
const std::vector<Item> legacyBar{{submenu, L"&File", 0}, {submenu, L"&Edit", 0}, {submenu, L"&Library", 0},
                                  {submenu, L"&View", 0}, {submenu, L"F&ormat", 0}};
const std::vector<Item> legacyFile{
    {201, L"&Quick Note\tCtrl+N", 0}, {203, L"&Library\tCtrl+O", 0}, {200, L"&Save\tCtrl+S", 0},
    {205, L"Save &Copy...", 0}, {222, L"Recover as &New Note", MF_GRAYED}, {221, L"&Export...\tCtrl+Shift+E", 0},
    {separator, nullptr, 0}, {219, L"&Back Up Library...", 0}, {220, L"&Restore Library...", 0},
    {separator, nullptr, 0}, {submenu, L"Quick Note s&hortcut", 0}, {206, L"E&xit", 0}};
const std::vector<Item> legacyHotkey{{210, L"Ctrl+Alt+N", 0}, {211, L"Ctrl+Alt+Shift+N", 0}, {212, L"Off", 0}};
const std::vector<Item> legacyEdit{
    {213, L"&Undo\tCtrl+Z", 0}, {214, L"&Redo\tCtrl+Y", 0}, {separator, nullptr, 0}, {209, L"Cu&t\tCtrl+X", 0},
    {207, L"&Copy\tCtrl+C", 0}, {208, L"&Paste as text\tCtrl+V", 0}, {243, L"Paste as &code\tCtrl+Shift+V", 0},
    {244, L"Note &source...", 0}, {separator, nullptr, 0}, {223, L"&Find...\tCtrl+F", 0},
    {224, L"Find &Next\tF3", 0}, {225, L"Find &Previous\tShift+F3", 0}};
const std::vector<Item> legacyLibrary{{215, L"&Version History...", 0}, {216, L"&Move Note to Trash...", 0},
                                      {217, L"&Trash...", 0}, {218, L"&Empty Trash...", 0}};
const std::vector<Item> legacyOrganize{
    {400, L"&Search all notebooks\tCtrl+Shift+F", 0}, {420, L"Show or hide &sidebar", 0},
    {410, L"&New note in selected notebook\tCtrl+Shift+N", 0}, {414, L"Rename current &note...", 0},
    {415, L"&Move current note...", 0}, {416, L"Move current note &up", 0}, {417, L"Move current note &down", 0},
    {separator, nullptr, 0}, {411, L"&Create notebook...", 0}, {412, L"&Rename selected notebook...", 0},
    {418, L"Move notebook up", 0}, {419, L"Move notebook down", 0}, {413, L"Remo&ve selected notebook...", 0}};
const std::vector<Item> legacyStudy{{424, L"Heading &outline", 0}, {422, L"Add &ribbon...\tCtrl+Shift+B", 0},
                                    {423, L"Add &question...\tCtrl+Shift+Q", 0},
                                    {421, L"Show &ribbons and questions", 0}, {425, L"Re&vision mode...", 0}};
const std::vector<Item> legacyView{
    {226, L"Follow &system", 0}, {227, L"&Light", 0}, {228, L"&Dark", 0}, {separator, nullptr, 0},
    {229, L"Reading (&Segoe UI)", 0}, {230, L"&Handwriting (Segoe Print)", 0}, {231, L"&Monospace (Consolas)", 0},
    {234, L"&Personal font...", 0}, {235, L"&Cursive titles", 0}, {separator, nullptr, 0},
    {232, L"&Ruled paper", 0}, {233, L"&Word wrap", MF_CHECKED}, {237, L"Use &notebook defaults", 0},
    {236, L"Make this the notebook de&fault", 0}, {separator, nullptr, 0}, {238, L"Zoom &in\tCtrl++", 0},
    {239, L"Zoom &out\tCtrl+-", 0}, {240, L"Reset &zoom\tCtrl+0", 0}, {241, L"Focus &mode\tF11", 0},
    {242, L"Leave &editor\tF6", 0}, {submenu, L"Mo&tion", 0}};
const std::vector<Item> legacyMotion{{290, L"Follow &Windows", 0}, {291, L"&Full", 0}, {292, L"&Reduced", 0},
                                     {293, L"&Off", 0}};
const std::vector<Item> legacyFormat{
    {250, L"&Paragraph", 0}, {251, L"&Title / Heading 1", 0}, {252, L"Heading &2", 0}, {253, L"Heading &3", 0},
    {254, L"&List item", 0}, {255, L"&Quote", 0}, {256, L"&Code", 0}, {264, L"Increase list &depth", 0},
    {265, L"Decrease list d&epth", 0}, {separator, nullptr, 0}, {260, L"Align left", 0}, {261, L"Center", 0},
    {262, L"Align right", 0}, {263, L"Justify", 0}, {separator, nullptr, 0}, {281, L"&Bold\tCtrl+B", 0},
    {280, L"&Italic\tCtrl+I", 0}, {282, L"&Highlight", 0}, {submenu, L"Note i&nk", 0}};
const std::vector<Item> legacyInk{{270, L"&Automatic", 0}, {271, L"&Blue", 0}, {272, L"&Green", 0}, {273, L"&Plum", 0}};

const std::vector<ACCEL> legacyKeys{
    {FVIRTKEY | FCONTROL, 'S', 200}, {FVIRTKEY | FCONTROL, 'N', 201},
    {FVIRTKEY | FCONTROL | FSHIFT, 'F', 400}, {FVIRTKEY | FCONTROL | FSHIFT, 'E', 221},
    {FVIRTKEY | FCONTROL | FSHIFT, 'N', 410}, {FVIRTKEY | FCONTROL | FSHIFT, 'B', 422},
    {FVIRTKEY | FCONTROL | FSHIFT, 'Q', 423}, {FVIRTKEY | FCONTROL, 'O', 203}, {FVIRTKEY | FCONTROL, VK_RETURN, 202},
    {FVIRTKEY | FCONTROL, 'C', 207}, {FVIRTKEY | FCONTROL, 'X', 209}, {FVIRTKEY | FCONTROL, 'V', 208},
    {FVIRTKEY | FSHIFT, VK_INSERT, 208}, {FVIRTKEY | FCONTROL, VK_INSERT, 207}, {FVIRTKEY | FSHIFT, VK_DELETE, 209},
    {FVIRTKEY | FCONTROL, 'F', 223}, {FVIRTKEY, VK_F3, 224}, {FVIRTKEY | FSHIFT, VK_F3, 225},
    {FVIRTKEY | FCONTROL | FSHIFT, 'V', 243}, {FVIRTKEY | FCONTROL, 'B', 281}, {FVIRTKEY | FCONTROL, 'I', 280},
    {FVIRTKEY | FCONTROL, VK_OEM_PLUS, 238}, {FVIRTKEY | FCONTROL | FSHIFT, VK_OEM_PLUS, 238},
    {FVIRTKEY | FCONTROL, VK_OEM_MINUS, 239}, {FVIRTKEY | FCONTROL, '0', 240}, {FVIRTKEY | FCONTROL, VK_ADD, 238},
    {FVIRTKEY | FCONTROL, VK_SUBTRACT, 239}, {FVIRTKEY, VK_F11, 241}, {FVIRTKEY, VK_F6, 242},
    {FVIRTKEY | FSHIFT, VK_F6, 242}, {FVIRTKEY | FCONTROL, 'Z', 213}, {FVIRTKEY | FCONTROL, 'Y', 214}};

struct Found {
    UINT id;
    std::wstring text;
    bool popup, separator;
    UINT state;
    HMENU child;
};

std::vector<Found> items(HMENU menu) {
    std::vector<Found> found;
    const int count = GetMenuItemCount(menu);
    for (int i = 0; i < count; ++i) {
        wchar_t text[256]{};
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_SUBMENU;
        info.dwTypeData = text;
        info.cch = static_cast<UINT>(std::size(text));
        if (!GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &info)) {
            require(false, "GetMenuItemInfo failed");
            continue;
        }
        found.push_back({info.wID, text, info.hSubMenu != nullptr, (info.fType & MFT_SEPARATOR) != 0,
                         info.fState & (MFS_GRAYED | MFS_CHECKED), info.hSubMenu});
    }
    return found;
}

void compare(HMENU menu, const std::vector<Item>& expected, const char* name) {
    const auto actual = items(menu);
    require(actual.size() == expected.size(), std::string(name) + " item count " + std::to_string(actual.size()));
    for (std::size_t i = 0; i < std::min(actual.size(), expected.size()); ++i) {
        const auto& a = actual[i];
        const auto& e = expected[i];
        const auto where = std::string(name) + " item " + std::to_string(i);
        if (e.id == separator && !e.text) {
            require(a.separator, where + " should be a separator");
        } else if (e.id == submenu) {
            require(a.popup && a.text == e.text, where + " submenu " + narrow(a.text));
        } else {
            require(!a.popup && !a.separator && a.id == e.id && a.text == e.text && a.state == e.state,
                    where + ": " + narrow(a.text) + " id " + std::to_string(a.id));
        }
    }
}

// Every command item reachable from menu, recursively.
void walk(HMENU menu, std::multiset<UINT>& ids) {
    for (const auto& item : items(menu)) {
        if (item.popup) walk(item.child, ids);
        else if (!item.separator) ids.insert(item.id);
    }
}

void checkMenus() {
    auto set = buildClassicMenus();
    compare(set.bar, legacyBar, "bar");
    compare(set.file, legacyFile, "File");
    compare(set.hotkey, legacyHotkey, "Quick Note shortcut");
    compare(set.edit, legacyEdit, "Edit");
    compare(set.library, legacyLibrary, "Library");
    compare(set.organize, legacyOrganize, "Organize");
    compare(set.study, legacyStudy, "Study");
    compare(set.view, legacyView, "View");
    compare(set.motion, legacyMotion, "Motion");
    compare(set.format, legacyFormat, "Format");
    compare(set.ink, legacyInk, "Note ink");
    // The window attaches Organize to Library and Study to the bar outside Quick Note.
    require(InsertMenuW(set.library, 0, MF_BYPOSITION | MF_POPUP, reinterpret_cast<UINT_PTR>(set.organize), L"&Organize"),
            "attach Organize");
    require(AppendMenuW(set.bar, MF_POPUP, reinterpret_cast<UINT_PTR>(set.study), L"&Study"), "attach Study");
    std::multiset<UINT> ids;
    walk(set.bar, ids);
    std::size_t menuCommands{};
    for (const auto& command : commandTable()) {
        if (command.menu == Menu::none) continue;
        ++menuCommands;
        require(ids.count(command.id) == 1, "table command in menus once: " + std::to_string(command.id));
    }
    for (const auto id : ids) {
        const auto* command = lookupCommand(id);
        require(command != nullptr, "menu item " + std::to_string(id) + " is in Commands");
        if (command) {
            require(command->menu != Menu::none, "menu item " + std::to_string(id) + " names its menu");
            const auto* sub = command->menu == Menu::hotkey ? set.hotkey : command->menu == Menu::motion ? set.motion :
                              command->menu == Menu::ink ? set.ink : command->menu == Menu::organize ? set.organize :
                              command->menu == Menu::study ? set.study : command->menu == Menu::file ? set.file :
                              command->menu == Menu::edit ? set.edit : command->menu == Menu::library ? set.library :
                              command->menu == Menu::view ? set.view : set.format;
            std::multiset<UINT> local;
            for (const auto& item : items(const_cast<HMENU>(sub))) if (!item.popup && !item.separator) local.insert(item.id);
            require(local.count(id) == 1, "command " + std::to_string(id) + " sits in the menu it names");
        }
    }
    require(ids.size() == menuCommands, "menu command count " + std::to_string(ids.size()));
    std::printf("Menus: %zu commands across %d menus match Phase 8\n", ids.size(), 11);
    DestroyMenu(set.bar);  // Destroys every attached submenu too.
}

void checkTable() {
    std::set<UINT> seen;
    for (const auto& command : commandTable()) {
        require(seen.insert(command.id).second, "duplicate command id " + std::to_string(command.id));
        const auto title = commandTitle(command);
        require(!title.empty() && title.find(L'&') == std::wstring::npos && !title.ends_with(L"..."),
                "palette title of " + std::to_string(command.id) + ": " + narrow(title));
        require(command.keywords != nullptr, "keywords of " + std::to_string(command.id));
    }
    require(commandTitle(*lookupCommand(copyFileCommand)) == L"Save a copy to a file", "explicit title");
    require(commandTitle(*lookupCommand(historyCommand)) == L"Version History", "derived title");
    require(lookupCommand(9999) == nullptr, "unknown id");
    require(shortcutText({FCONTROL | FSHIFT, 'E'}) == L"Ctrl+Shift+E", "Ctrl+Shift+E");
    require(shortcutText({FCONTROL, VK_OEM_PLUS}) == L"Ctrl++", "Ctrl++");
    require(shortcutText({FSHIFT, VK_F3}) == L"Shift+F3", "Shift+F3");
    require(shortcutText({FCONTROL | FALT, 'N'}) == L"Ctrl+Alt+N", "Ctrl+Alt+N");
    std::printf("Commands: %zu entries, unique ids and palette titles\n", commandTable().size());
}

void checkAccelerators() {
    const auto key = [](const ACCEL& a) { return std::tuple(a.fVirt, a.key, a.cmd); };
    std::multiset<std::tuple<BYTE, WORD, WORD>> expected, actual;
    for (const auto& a : legacyKeys) expected.insert(key(a));
    for (const auto& a : acceleratorKeys()) actual.insert(key(a));
    require(expected == actual, "accelerators match Phase 8 (" + std::to_string(actual.size()) + " keys)");
    std::set<std::pair<BYTE, WORD>> chords;
    for (const auto& a : acceleratorKeys()) require(chords.insert({a.fVirt, a.key}).second, "duplicate key chord");
    const auto table = createAccelerators();
    require(table != nullptr && CopyAcceleratorTableW(table, nullptr, 0) == static_cast<int>(legacyKeys.size()),
            "accelerator table");
    if (table) DestroyAcceleratorTable(table);
    std::printf("Accelerators: %zu keys match Phase 8\n", actual.size());
}

void checkEnabled() {
    auto set = buildClassicMenus();
    const auto state = [&](UINT id) { return GetMenuState(set.bar, id, MF_BYCOMMAND); };
    enableCommands(set.bar, {});
    require(state(recoverCommand) & MF_GRAYED, "Recover greyed without a conflict");
    require(state(nestCommand) & MF_GRAYED, "Increase depth greyed outside a list");
    require(state(unnestCommand) & MF_GRAYED, "Decrease depth greyed at depth 0");
    require(!(state(saveCommand) & MF_GRAYED), "Save stays enabled");
    enableCommands(set.bar, {false, true, true, true});
    require(!(state(recoverCommand) & MF_GRAYED), "Recover enabled on a conflict");
    require(!(state(nestCommand) & MF_GRAYED) && !(state(unnestCommand) & MF_GRAYED), "list depth enabled");
    require(!commandAvailable(*lookupCommand(searchLibrary), {true}), "library commands hidden in Quick Note");
    require(commandAvailable(*lookupCommand(doneCommand), {true}) && !commandAvailable(*lookupCommand(doneCommand), {}),
            "Done only in Quick Note");
    DestroyMenu(set.organize);
    DestroyMenu(set.study);
    DestroyMenu(set.bar);
}
}

// U1 exit gate: every command the palette lists is findable by its own title,
// ranked first, and the modern keys only add chords without changing classic ones.
void checkPalette() {
    const CommandState normal{false, true, true, true, true, true, true, true, true};
    const CommandState quick{true, true, true, true, true, true, true, true, true};
    for (const auto id : {linkCommand, unlinkCommand, openLinkCommand}) {
        auto outside = normal;
        outside.inLink = false;
        require(commandAvailable(*lookupCommand(id), normal) && !commandAvailable(*lookupCommand(id), quick), "links outside Quick Note");
        require(commandAvailable(*lookupCommand(id), outside) == (id == linkCommand), "open and remove need a link");
    }
    std::set<std::wstring> titles;
    std::size_t listed{};
    for (const auto& command : commandTable()) {
        if (command.flags & contextual) {
            const auto found = matchCommands(commandTitle(command), normal);
            require(std::ranges::find(found, &command) == found.end(), "contextual command hidden: " + narrow(commandTitle(command)));
            continue;
        }
        const auto& state = (command.flags & quickOnly) ? quick : normal;
        const auto title = commandTitle(command);
        require(titles.insert(title).second, "unique palette title: " + narrow(title));
        const auto found = matchCommands(title, state);
        require(!found.empty() && found.front() == &command, "palette finds " + narrow(title) + " first");
        ++listed;
    }
    const auto quickCount = static_cast<std::size_t>(std::ranges::count_if(commandTable(), [](const CommandInfo& c) { return (c.flags & quickOnly) != 0; }));
    require(quickCount == 4, "Done and the three U7 commands are for Quick Note only");
    require(matchCommands(L"", normal).size() + quickCount == listed, "empty query lists every normal command");
    require(!matchCommands(L"zoom", normal).empty() && matchCommands(L"zoom", normal).front()->id == zoomIn, "word prefix");
    // "night" is a keyword of Theme: dark and, since U3, a title word of Paper: Night, which ranks first.
    const auto night = matchCommands(L"night", normal);
    require(std::ranges::find(night, lookupCommand(darkTheme)) != night.end() && night.front()->id == paperBase + 3,
            "keywords match, after title words");
    require(matchCommands(L"ctrl+k", normal).front()->id == paletteCommand, "shortcut text matches");
    require(matchCommands(L"zzz", normal).empty(), "no match");
    require(std::ranges::none_of(matchCommands(L"", {}), [](const CommandInfo* c) { return (c->flags & modernOnly) != 0; }),
            "classic state hides modern commands");
    require(std::ranges::none_of(matchCommands(L"", quick), [](const CommandInfo* c) { return (c->flags & normalOnly) != 0; }),
            "Quick Note hides library commands");
    // Modern keys: classic plus Ctrl+K, Ctrl+Shift+P, Ctrl+. (U3), Ctrl+, for Settings (U4) and
    // Ctrl+Alt+Shift+V to paste plain text, Ctrl+Shift+Enter to tick a task, Ctrl+Alt+P to pin and Ctrl+D
    // for Today, Alt+Left, Alt+Right and Ctrl+Tab (U6), Ctrl+/ for this list (U7), with no chord used twice.
    const auto modern = acceleratorKeys(true);
    require(modern.size() == acceleratorKeys().size() + 12, "modern adds twelve keys");
    shortcuts();
    require(shortcutText(lookupCommand(backCommand)->keys[0]) == L"Alt+Left" && shortcutText(lookupCommand(forwardCommand)->keys[0]) ==
            L"Alt+Right" && shortcutText(lookupCommand(switchCommand)->keys[0]) == L"Ctrl+Tab", "session note shortcuts");
    trail();
    require(shortcutText(lookupCommand(pinCommand)->keys[0]) == L"Ctrl+Alt+P", "Pin shortcut");
    require(matchCommands(L"triage", normal).front()->id == sortCommand && lookupCommand(sortCommand)->keys[0].key == 0, "Sort Inbox");
    require(shortcutText(lookupCommand(todayCommand)->keys[0]) == L"Ctrl+D", "Today shortcut");
    require(shortcutText(lookupCommand(commandPalette)->keys[0]) == L"Ctrl+Shift+P", "Ctrl+Shift+P still shows the commands");
    require(matchCommands(L"unpin", normal).front()->id == pinCommand && matchCommands(L"journal", normal).front()->id == todayCommand,
            "Pin and Today are found");
    require(shortcutText(lookupCommand(toggleTaskCommand)->keys[0]) == L"Ctrl+Shift+Enter", "Mark done shortcut");
    require(shortcutText(lookupCommand(pastePlain)->keys[0]) == L"Ctrl+Alt+Shift+V", "Paste plain text shortcut");
    require(std::ranges::any_of(modern, [](const ACCEL& a) { return a.key == VK_OEM_COMMA && a.cmd == settingsCommand; }),
            "Ctrl+, opens Settings");
    require(shortcutText(lookupCommand(settingsCommand)->keys[0]) == L"Ctrl+,", "Settings shortcut text");
    require(matchCommands(L"settings", normal).front()->id == settingsCommand, "Settings found by its title");
    std::set<std::pair<BYTE, WORD>> chords;
    for (const auto& a : modern) require(chords.insert({a.fVirt, a.key}).second, "duplicate modern chord");
    const auto table = createAccelerators(true);
    require(table && CopyAcceleratorTableW(table, nullptr, 0) == static_cast<int>(modern.size()), "modern table");
    if (table) DestroyAcceleratorTable(table);
    require(!commandAvailable(*lookupCommand(copyCodeCommand), {false, false, false, false, true}),
            "Copy code block needs the caret in code");
    std::printf("Palette: %zu commands findable by title, modern keys add Ctrl+K, Ctrl+Shift+P, Ctrl+., Ctrl+,, Ctrl+Alt+Shift+V, Ctrl+Shift+Enter, Ctrl+Alt+P and Ctrl+D\n", listed);
}

int main() {
    checkTable();
    checkPalette();
    checkMenus();
    checkAccelerators();
    checkEnabled();
    std::printf(failures ? "%d command checks failed\n" : "Command checks passed\n", failures);
    return failures ? 1 : 0;
}
