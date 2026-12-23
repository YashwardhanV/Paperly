#include "palette.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <oleacc.h>

#include <algorithm>
#include <cstdio>
#include <unordered_map>
#include <utility>

namespace paperly {
namespace {
constexpr wchar_t panelClass[] = L"Paperly.Palette";
constexpr wchar_t scrimClass[] = L"Paperly.Scrim";
constexpr int rowHeight = 44, queryHeight = 56, chipsHeight = 42, footerHeight = 36, panelWidth = 640;
constexpr const wchar_t* modeNames[]{L"Everything", L"Titles", L"Note text", L"Exact characters"};
constexpr DWORD cornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11.

std::wstring wide(const std::u16string& value) { return {value.begin(), value.end()}; }

std::wstring folded(std::wstring value) {
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

std::wstring trimmed(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t");
    if (first == std::wstring_view::npos) return {};
    const auto last = value.find_last_not_of(L" \t");
    return std::wstring(value.substr(first, last - first + 1));
}

std::wstring grouped(int value) {
    auto digits = std::to_wstring(value);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), 1, L',');
    return digits;
}

Icon commandIcon(UINT id) {
    switch (id) {
    case quickCommand: case newPage: case createBook: return Icon::plus;
    case inboxCommand: case toggleSidebar: return Icon::sidebar;
    case findCommand: case nextCommand: case previousCommand: case searchLibrary: case paletteCommand: return Icon::search;
    case trashCommand: case trashListCommand: case emptyTrashCommand: return Icon::trash;
    case exportCommand: case copyFileCommand: case backupCommand: return Icon::exportFile;
    case historyCommand: case restoreLibraryCommand: return Icon::history;
    case undoCommand: return Icon::undo;
    case redoCommand: return Icon::redo;
    case copyCommand: case cutCommand: case pasteCommand: case pasteCode: return Icon::copy;
    case boldCommand: return Icon::bold;
    case italicCommand: return Icon::italic;
    case highlightCommand: return Icon::highlight;
    case ribbon: return Icon::ribbon;
    case question: case revisionMode: return Icon::question;
    case studyPanel: case outline: return Icon::list;
    case lightTheme: return Icon::sun;
    case darkTheme: return Icon::moon;
    case saveCommand: return Icon::check;
    case checklistCommand:
    case toggleTaskCommand: return Icon::checklist;
    case linkCommand:
    case unlinkCommand:
    case openLinkCommand:
    case sourceCommand: return Icon::link;
    case pinCommand: return Icon::pin;
    case todayCommand: case dateCommand: return Icon::calendar;
    case sortCommand: return Icon::inbox;
    case backCommand: return Icon::chevronLeft;
    case forwardCommand: return Icon::chevronRight;
    case switchCommand: return Icon::note;
    case settingsCommand: return Icon::settings;
    case noteInfoCommand: return Icon::info;
    case commandPalette: return Icon::keyboard;
    default: break;
    }
    if (id >= roleBase && id <= roleBase + 6) return id == roleBase + 6 ? Icon::code : id == roleBase + 5 ? Icon::quote :
                                                     id == roleBase + 4 ? Icon::list : Icon::menu;
    if (id >= motionBase && id <= motionBase + 3) return Icon::settings;
    return Icon::chevronRight;
}

Palette* from(HWND window) { return reinterpret_cast<Palette*>(GetWindowLongPtrW(window, GWLP_USERDATA)); }

void registerClass(const wchar_t* name, WNDPROC proc, UINT style) {
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof(kind);
    kind.style = style;
    kind.lpfnWndProc = proc;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.lpszClassName = name;
    RegisterClassExW(&kind);
}

int textWidth(HFONT font, std::wstring_view value) {
    static HDC measure = CreateCompatibleDC(nullptr);
    if (!measure || value.empty()) return 0;
    const auto old = SelectObject(measure, font);
    SIZE size{};
    GetTextExtentPoint32W(measure, value.data(), static_cast<int>(value.size()), &size);
    SelectObject(measure, old);
    return size.cx;
}
}

Palette::~Palette() {
    if (rows_) ImageList_Destroy(rows_);
    if (paper_) DeleteObject(paper_);
    if (panel_ && IsWindow(panel_)) DestroyWindow(panel_);
    if (scrim_ && IsWindow(scrim_)) DestroyWindow(scrim_);
}

int Palette::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(owner_)); }

void Palette::create(HWND owner, Reader& reader, const Theme& theme, ChromeFonts& fonts, Host host) {
    owner_ = owner;
    reader_ = &reader;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    static bool registered{};
    if (!registered) {
        registerClass(panelClass, panelProc, CS_DROPSHADOW);
        registerClass(scrimClass, scrimProc, 0);
        registered = true;
    }
    const auto instance = GetModuleHandleW(nullptr);
    scrim_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, scrimClass, L"", WS_POPUP,
                             0, 0, 0, 0, owner, nullptr, instance, nullptr);
    panel_ = CreateWindowExW(WS_EX_TOOLWINDOW, panelClass, L"Search", WS_POPUP | WS_CLIPCHILDREN,
                             0, 0, 0, 0, owner, nullptr, instance, nullptr);
    if (!scrim_ || !panel_) throw std::runtime_error("Could not create the palette");
    SetWindowLongPtrW(scrim_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(panel_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetLayeredWindowAttributes(scrim_, 0, 72, LWA_ALPHA);
    const DWORD round = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(panel_, cornerPreference, &round, sizeof(round));
    describeControl(panel_, L"Search notes, notebooks and commands", ROLE_SYSTEM_DIALOG, STATE_SYSTEM_FOCUSABLE);

    query_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, panel_,
                             reinterpret_cast<HMENU>(static_cast<UINT_PTR>(paletteQueryId)), instance, nullptr);
    SendMessageW(query_, EM_SETLIMITTEXT, 512, 0);
    SendMessageW(query_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search notes, notebooks and commands"));
    nameControl(query_, L"Search notes, notebooks and commands");
    SetWindowSubclass(query_, queryProc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (int i = 0; i < 4; ++i) {
        chips_[i].create(panel_, static_cast<UINT>(paletteChipBase + i), ButtonLook::chip, modeNames[i], {}, modeNames[i]);
        ShowWindow(chips_[i].handle(), SW_SHOWNA);
    }
    chips_[0].on(true);
    bookChip_.create(panel_, paletteBookChip, ButtonLook::chip, L"Notebook filter: All notebooks", {},
                     L"All notebooks \u25BE");
    ShowWindow(bookChip_.handle(), SW_SHOWNA);
    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_OWNERDATA |
                            LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0, 0, 0, 0, panel_,
                            reinterpret_cast<HMENU>(static_cast<UINT_PTR>(paletteListId)), instance, nullptr);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx = 100;
    ListView_InsertColumn(list_, 0, &column);
    nameControl(list_, L"Results");
    footer_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_NOPREFIX | SS_ENDELLIPSIS,
                              0, 0, 0, 0, panel_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(paletteFooterId)),
                              instance, nullptr);
    restyle();
}

void Palette::restyle() {
    if (!panel_) return;
    fonts_->create(GetDpiForWindow(owner_));
    if (paper_) DeleteObject(paper_);
    paper_ = CreateSolidBrush((*theme_)[Token::paper]);
    SendMessageW(query_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->input), FALSE);
    SendMessageW(footer_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->meta), FALSE);
    ListView_SetBkColor(list_, (*theme_)[Token::paper]);
    themeScrollbars(list_, *theme_);
    if (rows_) ImageList_Destroy(rows_);
    rows_ = ImageList_Create(1, d(rowHeight), ILC_COLOR32, 1, 0);
    ListView_SetImageList(list_, rows_, LVSIL_SMALL);
    if (open_) layout();
    InvalidateRect(panel_, nullptr, TRUE);
    InvalidateRect(scrim_, nullptr, TRUE);
}

void Palette::notebooks(const std::vector<Notebook>& books) { books_ = books; }

void Palette::open(std::wstring_view text) {
    if (!panel_) return;
    if (open_) {
        if (!text.empty()) {
            SetWindowTextW(query_, std::wstring(text).c_str());
            SendMessageW(query_, EM_SETSEL, text.size(), text.size());
        }
        SetFocus(query_);
        return;
    }
    open_ = true;
    total_ = -1;
    mode_ = Mode::everything;
    for (int i = 0; i < 4; ++i) chips_[i].on(i == 0);
    restyle();
    layout();
    host_.trace("PaletteOpen");
    ShowWindow(scrim_, SW_SHOWNOACTIVATE);
    SetWindowPos(panel_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(panel_);
    SetWindowTextW(query_, std::wstring(text).c_str());  // EN_CHANGE runs the first search.
    if (text.empty()) search();
    SendMessageW(query_, EM_SETSEL, text.size(), text.size());
    SetFocus(query_);
}

void Palette::close() {
    if (!open_ || closing_) return;
    closing_ = true;
    open_ = false;
    enterPending_ = waiting_ = false;
    reader_->cancel(Channel::palette);
    ShowWindow(panel_, SW_HIDE);
    ShowWindow(scrim_, SW_HIDE);
    canvas_.release();
    rowCanvas_.release();
    hits_.clear();
    results_.clear();
    ListView_SetItemCountEx(list_, 0, 0);
    closing_ = false;
    host_.trace("PaletteClosed");
    if (host_.closed) host_.closed();
}

bool Palette::owns(const MSG& message) const {
    return open_ && message.hwnd && (message.hwnd == panel_ || message.hwnd == scrim_ || IsChild(panel_, message.hwnd));
}

bool Palette::keyboard(const MSG& message) {
    if (!owns(message)) return false;
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN) return false;
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool alt = message.message == WM_SYSKEYDOWN;
    switch (message.wParam) {
    case VK_ESCAPE: close(); return true;
    case VK_UP: if (alt) return false; move(-1); return true;
    case VK_DOWN:
        if (alt) chooseBook();
        else move(1);
        return true;
    case VK_PRIOR: move(-std::max(1, ListView_GetCountPerPage(list_) - 1)); return true;
    case VK_NEXT: move(std::max(1, ListView_GetCountPerPage(list_) - 1)); return true;
    case VK_RETURN: if (alt) return false; activate(); return true;
    case VK_TAB:
        if (control || alt) return false;
        if (!commandsOnly_) chooseMode(static_cast<Mode>((static_cast<int>(mode_) + (GetKeyState(VK_SHIFT) < 0 ? 3 : 1)) % 4));
        return true;
    case 'K':
        if (!control) return false;
        close();
        return true;
    case 'A':
        if (!control) return false;
        SendMessageW(query_, EM_SETSEL, 0, -1);
        return true;
    default: return false;
    }
}

void Palette::layout() {
    RECT client{};
    GetClientRect(owner_, &client);
    MapWindowPoints(owner_, nullptr, reinterpret_cast<POINT*>(&client), 2);
    RECT frame{};
    GetWindowRect(owner_, &frame);
    const int width = std::min(d(panelWidth), static_cast<int>(client.right - client.left) - d(32));
    const int height = client.bottom - client.top;
    const int fixed = d(queryHeight + chipsHeight + footerHeight) + 2;
    const int rows = std::clamp((height - d(64) - d(24) - fixed) / std::max(1, d(rowHeight)), 3, 8);
    const int total = fixed + rows * d(rowHeight);
    const int x = client.left + ((client.right - client.left) - width) / 2;
    const int y = client.top + std::min(d(64), std::max(0, (height - total) / 2));
    SetWindowPos(scrim_, nullptr, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(panel_, nullptr, x, y, std::max(width, d(320)), total, SWP_NOZORDER | SWP_NOACTIVATE);
    MoveWindow(query_, d(52), d(15), std::max(0, width - d(52) - d(76)), d(26), TRUE);
    int chipX = d(16);
    const int chipY = d(queryHeight) + 1 + d(8);
    for (auto& chip : chips_) {
        const int w = chip.preferredWidth(*fonts_);
        MoveWindow(chip.handle(), chipX, chipY, w, d(26), TRUE);
        chipX += w + d(6);
    }
    const int bookWidth = std::min(bookChip_.preferredWidth(*fonts_), std::max(d(80), width - chipX - d(16)));
    MoveWindow(bookChip_.handle(), width - d(16) - bookWidth, chipY, bookWidth, d(26), TRUE);
    const int listTop = d(queryHeight + chipsHeight) + 2;
    MoveWindow(list_, 0, listTop, width, rows * d(rowHeight), TRUE);
    ListView_SetColumnWidth(list_, 0, width - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(panel_)));
    MoveWindow(footer_, width / 2, listTop + rows * d(rowHeight) + d(10), width / 2 - d(16), d(18), TRUE);
}

void Palette::paint(HDC dc) {
    const auto& t = *theme_;
    canvas_.paint(panel_, dc, t[Token::paper], [&](Canvas& c) {
        RECT client{};
        GetClientRect(panel_, &client);
        c.icon(Icon::search, d(20), d(18), d(20), t[Token::inkSecondary]);
        const RECT esc{client.right - d(56), d(17), client.right - d(20), d(39)};
        c.strokeRound(esc, static_cast<float>(d(4)), t.fieldRing, 1.f);
        c.text(L"Esc", esc, fonts_->meta, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        const auto rule = [&](int y) { c.fillRound({0, y, client.right, y + 1}, 0.f, t[Token::rule]); };
        rule(d(queryHeight));
        rule(d(queryHeight + chipsHeight) + 1);
        const int footerTop = client.bottom - d(footerHeight);
        rule(footerTop);
        const wchar_t* hint = commandsOnly_ ? L"\u2191 \u2193 move \u00B7 Enter run \u00B7 Esc close"
                                            : L"\u2191 \u2193 move \u00B7 Enter open at match \u00B7 Tab filters";
        c.text(hint, {d(16), footerTop, client.right / 2, client.bottom}, fonts_->meta, t[Token::inkSecondary],
               DT_SINGLELINE | DT_VCENTER);
    });
}

void Palette::chooseMode(Mode mode) {
    mode_ = mode;
    for (int i = 0; i < 4; ++i) chips_[i].on(i == static_cast<int>(mode));
    announce(query_, (std::wstring(L"Search ") + modeNames[static_cast<int>(mode)]).c_str());
    search();
}

void Palette::chooseBook() {
    const auto menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (book_ == 0 ? MF_CHECKED : 0u), 1, L"All notebooks");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (std::size_t i = 0; i < books_.size() && i < 200; ++i) {
        auto title = fromUtf8(books_[i].title);
        for (std::size_t at = 0; (at = title.find(L'&', at)) != title.npos; at += 2) title.insert(at, 1, L'&');
        AppendMenuW(menu, MF_STRING | (books_[i].id == book_ ? MF_CHECKED : 0u), 2 + i, title.c_str());
    }
    RECT anchor{};
    GetWindowRect(bookChip_.handle(), &anchor);
    const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, anchor.left, anchor.bottom,
                                                         0, panel_, nullptr));
    DestroyMenu(menu);
    SetFocus(query_);
    if (!chosen) return;
    filterBook(chosen == 1 ? 0 : books_[chosen - 2].id);
}

void Palette::filterBook(NoteId book) {
    book_ = book;
    const auto name = book_ ? bookName(book_) : std::wstring(L"All notebooks");
    bookChip_.label(name + L" \u25BE");
    SetWindowTextW(bookChip_.handle(), (L"Notebook filter: " + name).c_str());
    bookChip_.on(book_ != 0);
    layout();
    search();
}

void Palette::search() {
    if (!open_) return;
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(query_)), L'\0');
    if (!text.empty()) GetWindowTextW(query_, text.data(), static_cast<int>(text.size()) + 1);
    text_ = text;
    const bool wasCommands = commandsOnly_;
    commandsOnly_ = !text.empty() && text.front() == L'>';
    if (wasCommands != commandsOnly_) InvalidateRect(panel_, nullptr, FALSE);
    for (auto& chip : chips_) EnableWindow(chip.handle(), !commandsOnly_);
    EnableWindow(bookChip_.handle(), !commandsOnly_);
    if (commandsOnly_) {
        reader_->cancel(Channel::palette);
        waiting_ = more_ = false;
        hits_.clear();
        noteQuery_ = trimmed(std::wstring_view(text).substr(1));
        SetWindowTextW(footer_, L"");
        rebuild(false);
        return;
    }
    std::wstring rest = text;
    if (!rest.empty() && rest.front() == L'#') {
        const auto space = rest.find(L' ');
        const auto token = folded(rest.substr(1, space == std::wstring::npos ? std::wstring::npos : space - 1));
        if (space == std::wstring::npos) {
            // Still typing the notebook name: list notebooks that start with it.
            reader_->cancel(Channel::palette);
            waiting_ = more_ = false;
            hits_.clear();
            noteQuery_ = L"#" + token;
            SetWindowTextW(footer_, L"");
            rebuild(false);
            return;
        }
        NoteId found{};
        for (const auto& book : books_) {
            if (!token.empty() && folded(fromUtf8(book.title)).starts_with(token)) { found = book.id; break; }
        }
        if (found && found != book_) {
            book_ = found;
            bookChip_.label(bookName(found) + L" \u25BE");
            bookChip_.on(true);
            layout();
        }
        rest = rest.substr(space + 1);
    }
    noteQuery_ = trimmed(rest);
    requestNotes(false);
    rebuild(false);
}

void Palette::requestNotes(bool append) {
    LibraryQuery query;
    query.notebook = book_;
    query.text = toUtf8(noteQuery_);
    switch (mode_) {
    case Mode::everything: query.mode = SearchMode::typing; query.scope = Scope::both; break;
    case Mode::titles: query.mode = SearchMode::typing; query.scope = Scope::titles; break;
    case Mode::body: query.mode = SearchMode::typing; query.scope = Scope::body; break;
    case Mode::exact: query.mode = SearchMode::literal; query.scope = Scope::both; break;
    }
    if (noteQuery_.empty()) query.limit = 8;
    query.details = true;
    query.counts = total_ < 0;
    if (append && !hits_.empty()) query.after = hits_.back().cursor;
    requested_ = std::chrono::steady_clock::now();
    waiting_ = true;
    serial_ = reader_->request(Channel::palette, query, append);
    char mark[48]{};
    std::snprintf(mark, sizeof(mark), "PaletteQuery.%llu", static_cast<unsigned long long>(serial_));
    host_.trace(mark);
}

void Palette::receive(std::uint64_t serial) {
    auto result = reader_->take(Channel::palette, serial);
    if (!result || !open_) return;
    waiting_ = false;
    if (!result->page) {
        hits_.clear();
        more_ = false;
        SetWindowTextW(footer_, L"Search failed. Change the query to retry.");
        rebuild(false);
        return;
    }
    auto& page = *result->page;
    if (!page.books.empty()) books_ = page.books;
    if (!page.counts.empty() || page.total) total_ = page.total;
    if (result->append) hits_.insert(hits_.end(), page.hits.begin(), page.hits.end());
    else hits_ = std::move(page.hits);
    more_ = page.more;
    const auto latency = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - requested_);
    char mark[64]{};
    // Serial last: a journey checks that every applied result answers the latest query.
    std::snprintf(mark, sizeof(mark), "PaletteResults.%lld.%llu", static_cast<long long>(latency.count()),
                  static_cast<unsigned long long>(serial));
    host_.trace(mark);
    if (noteQuery_.empty()) SetWindowTextW(footer_, L"");
    else {
        const auto ms = std::max<long long>(1, (result->elapsed.count() + 500) / 1000);
        const auto text = L"Searched " + (total_ >= 0 ? grouped(total_) + L" notes" : std::wstring(L"notes")) +
                          L" in " + std::to_wstring(ms) + L" ms";
        SetWindowTextW(footer_, text.c_str());
    }
    rebuild(result->append);
    if (!result->append) {
        int notes{}, commands{}, books{};
        for (const auto& row : results_) {
            notes += row.kind == Kind::note;
            commands += row.kind == Kind::command;
            books += row.kind == Kind::notebook;
        }
        const auto summary = std::to_wstring(notes) + (more_ ? L"+" : L"") + (notes == 1 ? L" note, " : L" notes, ") +
                             std::to_wstring(commands) + (commands == 1 ? L" command, " : L" commands, ") +
                             std::to_wstring(books) + (books == 1 ? L" notebook" : L" notebooks");
        announce(query_, summary.c_str());
    }
    if (std::exchange(enterPending_, false)) activate();
}

void Palette::rebuild(bool keepSelection) {
    Row previous;
    if (keepSelection && selected_ >= 0 && selected_ < static_cast<int>(results_.size())) previous = results_[selected_];
    results_.clear();
    const auto state = host_.state ? host_.state() : CommandState{};
    const auto header = [&](std::wstring text) { results_.push_back({Kind::header, 0, nullptr, capitals(std::move(text))}); };
    if (commandsOnly_) {
        const auto commands = matchCommands(noteQuery_, state);
        header(L"Commands \u00B7 " + std::to_wstring(commands.size()));
        for (const auto* command : commands) results_.push_back({Kind::command, 0, command});
        if (commands.empty()) results_.push_back({Kind::empty, 0, nullptr, L"No command matches \u201C" + noteQuery_ + L"\u201D"});
    } else if (noteQuery_.starts_with(L"#")) {
        const auto token = noteQuery_.substr(1);
        header(L"Notebooks");
        for (std::size_t i = 0; i < books_.size(); ++i)
            if (folded(fromUtf8(books_[i].title)).starts_with(token)) results_.push_back({Kind::notebook, i});
        if (results_.size() == 1) results_.push_back({Kind::empty, 0, nullptr, L"No notebook starts with \u201C" + token + L"\u201D"});
    } else {
        if (noteQuery_.empty()) {
            if (!hits_.empty()) header(book_ ? L"Recent in " + bookName(book_) : L"Recent notes");
        } else {
        }
        // Search returns one hit per matching block: show each note once, at its best match.
        std::vector<Row> notes;
        std::unordered_map<NoteId, std::size_t> seen;
        for (std::size_t i = 0; i < hits_.size(); ++i) {
            const auto [at, fresh] = seen.try_emplace(hits_[i].note, notes.size());
            if (fresh) notes.push_back({Kind::note, i});
            else ++notes[at->second].extra;
        }
        if (!noteQuery_.empty())
            header(L"Notes \u00B7 " + std::to_wstring(notes.size()) + (more_ ? L"+" : L""));
        results_.insert(results_.end(), notes.begin(), notes.end());
        if (more_) results_.push_back({Kind::more, 0, nullptr, L"Show more notes"});
        if (!noteQuery_.empty() && hits_.empty() && !waiting_)
            results_.push_back({Kind::empty, 0, nullptr, L"No notes match \u201C" + noteQuery_ + L"\u201D"});
        // One way on (U7): everywhere, then as exact characters, which finds word parts and symbols.
        if (!noteQuery_.empty() && hits_.empty() && !waiting_ && (book_ || mode_ != Mode::exact))
            results_.push_back({Kind::widen, 0, nullptr, book_ ? std::wstring(L"Search all notebooks") : std::wstring(L"Search for these exact characters")});
        if (!noteQuery_.empty() && !book_) {
            auto commands = matchCommands(noteQuery_, state);
            if (commands.size() > 6) commands.resize(6);
            if (!commands.empty()) header(L"Commands");
            for (const auto* command : commands) results_.push_back({Kind::command, 0, command});
        }
        if (!book_) {
            const auto needle = folded(noteQuery_);
            std::vector<std::size_t> matched;
            for (std::size_t i = 0; i < books_.size(); ++i)
                if (needle.empty() || folded(fromUtf8(books_[i].title)).find(needle) != std::wstring::npos) matched.push_back(i);
            if (!needle.empty() && matched.size() > 4) matched.resize(4);
            if (!matched.empty()) header(L"Notebooks");
            for (const auto i : matched) results_.push_back({Kind::notebook, i});
        }
    }
    for (auto& row : results_) if (row.kind != Kind::header && row.kind != Kind::empty && row.kind != Kind::more && row.kind != Kind::widen) row.text.clear();
    ListView_SetItemCountEx(list_, static_cast<int>(results_.size()), LVSICF_NOSCROLL);
    InvalidateRect(list_, nullptr, FALSE);
    int target = -1;
    if (keepSelection) {
        for (int i = 0; i < static_cast<int>(results_.size()); ++i) {
            const auto& row = results_[i];
            if (row.kind == previous.kind && row.index == previous.index && row.command == previous.command) { target = i; break; }
        }
    }
    // A command or notebook that matches comes before the offer to search wider.
    for (const bool widen : {false, true})
        if (target < 0) for (int i = 0; i < static_cast<int>(results_.size()); ++i)
            if (selectable(i) && (results_[i].kind == Kind::widen) == widen) { target = i; break; }
    if (target >= 0 && previous.kind == Kind::more && keepSelection && target < static_cast<int>(results_.size())) {
        // After loading more, select the first new note.
        for (int i = 0; i < static_cast<int>(results_.size()); ++i)
            if (results_[i].kind == Kind::note && results_[i].index == previous.index) { target = i; break; }
    }
    selected_ = -1;
    if (target >= 0) select(target, false);
    else ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (!keepSelection) ListView_EnsureVisible(list_, 0, FALSE);
}

bool Palette::selectable(int index) const {
    if (index < 0 || index >= static_cast<int>(results_.size())) return false;
    const auto kind = results_[index].kind;
    return kind != Kind::header && kind != Kind::empty;
}

void Palette::select(int index, bool announceRow) {
    if (!selectable(index)) return;
    const int old = selected_;
    selected_ = index;
    ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(list_, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    // Keep the group header in view above the first row.
    if (index > 0 && results_[index - 1].kind == Kind::header) ListView_EnsureVisible(list_, index - 1, FALSE);
    ListView_EnsureVisible(list_, index, FALSE);
    if (old >= 0) ListView_RedrawItems(list_, old, old);
    ListView_RedrawItems(list_, index, index);
    if (results_[index].kind == Kind::more && !waiting_) requestNotes(true);
    if (announceRow) announce(query_, describe(results_[index]).c_str());
}

void Palette::move(int delta) {
    if (results_.empty()) return;
    int index = selected_ < 0 ? (delta > 0 ? -1 : static_cast<int>(results_.size())) : selected_;
    const int step = delta > 0 ? 1 : -1;
    int remaining = std::abs(delta);
    int candidate = index;
    while (remaining > 0) {
        int next = candidate + step;
        while (next >= 0 && next < static_cast<int>(results_.size()) && !selectable(next)) next += step;
        if (next < 0 || next >= static_cast<int>(results_.size())) break;
        candidate = next;
        --remaining;
    }
    if (candidate != selected_ && selectable(candidate)) select(candidate);
}

void Palette::activate() {
    if (!selectable(selected_)) return;
    const auto row = results_[selected_];
    switch (row.kind) {
    case Kind::note: {
        if (waiting_) {
            enterPending_ = true;
            return;
        }
        const auto hit = hits_.at(row.index);
        host_.trace("PaletteOpenNote");
        close();
        host_.openNote(hit);
        return;
    }
    case Kind::command: {
        const auto id = row.command->id;
        close();
        host_.runCommand(id);
        return;
    }
    case Kind::notebook: {
        const auto& book = books_.at(row.index);
        if (noteQuery_.starts_with(L"#")) {
            const auto text = L"#" + fromUtf8(book.title) + L" ";
            SetWindowTextW(query_, text.c_str());
            SendMessageW(query_, EM_SETSEL, text.size(), text.size());
            return;
        }
        const auto id = book.id;
        close();
        host_.openNotebook(id);
        return;
    }
    case Kind::more:
        if (!waiting_) requestNotes(true);
        return;
    case Kind::widen:
        if (book_) {
            // The notebook may be named in the text, as in "#java loops": keep only the words.
            const auto words = noteQuery_;
            SetWindowTextW(query_, words.c_str());
            SendMessageW(query_, EM_SETSEL, words.size(), words.size());
            filterBook(0);
        }
        else chooseMode(Mode::exact);
        return;
    default: return;
    }
}

std::wstring Palette::bookName(NoteId id) const {
    for (const auto& book : books_) if (book.id == id) return fromUtf8(book.title);
    return {};
}

COLORREF Palette::cover(NoteId id) const {
    const auto& t = *theme_;
    for (const auto& book : books_) {
        if (book.id != id) continue;
        const auto ink = static_cast<std::size_t>(book.defaults.ink);
        return ink == 0 ? t[Token::inkSecondary] : t.inks[ink];
    }
    return t[Token::inkSecondary];
}

std::wstring Palette::describe(const Row& row) const {
    switch (row.kind) {
    case Kind::note: {
        const auto& h = hits_.at(row.index);
        std::wstring text = h.title.empty() ? L"Untitled" : fromUtf8(h.title);
        text += L", " + fromUtf8(h.book);
        const auto date = friendlyDate(h.edited);
        if (!date.empty()) text += L", " + date;
        if (!h.excerpt.empty()) text += L", " + wide(h.excerpt);
        else if (!h.snippet.empty()) text += L", " + wide(h.snippet);
        if (row.extra) text += L", " + std::to_wstring(row.extra) + (row.extra == 1 ? L" more match" : L" more matches");
        return text;
    }
    case Kind::command: {
        std::wstring text = commandTitle(*row.command) + L", command";
        if (row.command->keys[0]) text += L", " + shortcutText(row.command->keys[0]);
        return text;
    }
    case Kind::notebook: return fromUtf8(books_.at(row.index).title) + L", notebook";
    case Kind::header: {
        std::wstring text = row.text;
        if (text.size() > 1) CharLowerBuffW(text.data() + 1, static_cast<DWORD>(text.size() - 1));
        return text;
    }
    default: return row.text;
    }
}

LRESULT Palette::customDraw(NMLVCUSTOMDRAW& draw) {
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        const int i = static_cast<int>(draw.nmcd.dwItemSpec);
        if (i < 0 || i >= static_cast<int>(results_.size())) return CDRF_DODEFAULT;
        RECT area{};
        ListView_GetItemRect(list_, i, &area, LVIR_BOUNDS);
        RECT client{};
        GetClientRect(list_, &client);
        area.left = 0;
        area.right = client.right;
        if (area.bottom <= area.top || area.right <= 0) return CDRF_SKIPDEFAULT;
        if (rowCanvas_.begin({area.right, area.bottom - area.top}, (*theme_)[Token::paper])) {
            drawRow(rowCanvas_, results_[i], {0, 0, area.right, area.bottom - area.top}, i == selected_);
            rowCanvas_.end(draw.nmcd.hdc, {area.left, area.top});
        }
        return CDRF_SKIPDEFAULT;
    }
    default: return CDRF_DODEFAULT;
    }
}

void Palette::drawRow(Canvas& c, const Row& row, const RECT& area, bool selected) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    const int w = area.right, h = area.bottom;
    const auto ink = selected ? t.selectedInk : t[Token::ink];
    const auto secondary = selected && t.contrast() ? t.selectedInk : t[Token::inkSecondary];
    if (selected && row.kind != Kind::header && row.kind != Kind::empty) {
        const RECT card{d(8), d(2), w - d(8), h - d(2)};
        c.fillRound(card, static_cast<float>(d(8)), t.selected);
        c.strokeRound(card, static_cast<float>(d(8)), t.selectedRing, 1.f);
    }
    const auto keycap = [&](const std::wstring& text, int right, int top, int bottom) {
        const int width = textWidth(f.meta, text) + d(12);
        const RECT cap{right - width, top, right, bottom};
        c.strokeRound(cap, static_cast<float>(d(4)), selected ? t.selectedRing : t.fieldRing, 1.f);
        c.text(text, cap, f.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        return cap.left;
    };
    switch (row.kind) {
    case Kind::header:
        c.text(row.text, {d(20), h - d(24), w - d(20), h - d(6)}, f.caps, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER);
        break;
    case Kind::empty:
        c.text(row.text, {d(20), 0, w - d(20), h}, f.body, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER);
        break;
    case Kind::widen:
    case Kind::more:
        c.icon(row.kind == Kind::widen ? Icon::search : Icon::chevronDown, d(20), (h - d(16)) / 2, d(16), t[Token::accent]);
        c.text(row.text, {d(46), 0, w - d(20), h}, f.strong, t.contrast() && selected ? ink : t[Token::accent],
               DT_SINGLELINE | DT_VCENTER);
        break;
    case Kind::note: {
        const auto& hit = hits_.at(row.index);
        c.fillRound({d(22), (h - d(14)) / 2, d(32), (h - d(14)) / 2 + d(14)}, static_cast<float>(d(2)), cover(hit.notebook));
        int right = w - d(20);
        if (selected) right = keycap(L"Enter \u21B5", right, d(6), d(22)) - d(8);
        const auto title = hit.title.empty() ? std::wstring(L"Untitled") : fromUtf8(hit.title);
        const int left = d(44);
        const int titleWidth = std::min(textWidth(f.strong, title), std::max(0, right - left - d(60)));
        c.text(title, {left, d(5), left + titleWidth + 1, d(23)}, f.strong, ink, DT_SINGLELINE | DT_VCENTER);
        std::wstring meta = fromUtf8(hit.book);
        const auto date = friendlyDate(hit.edited);
        if (!date.empty()) meta += L" \u00B7 " + date;
        if (row.extra) meta += L" \u00B7 +" + std::to_wstring(row.extra) + (row.extra == 1 ? L" more match" : L" more matches");
        c.text(L"  " + meta, {left + titleWidth, d(5), right, d(23)}, f.meta, secondary, DT_SINGLELINE | DT_VCENTER);
        const RECT line{left, d(24), w - d(20), d(40)};
        const auto excerpt = wide(hit.excerpt);
        const auto match = wide(hit.match);
        const auto at = match.empty() ? std::wstring::npos : excerpt.find(match);
        if (at != std::wstring::npos) {
            const auto before = excerpt.substr(0, at);
            const int x1 = line.left + textWidth(f.meta, before);
            const int x2 = x1 + textWidth(f.meta, match);
            if (x2 < line.right) {
                c.text(before, {line.left, line.top, x1 + 1, line.bottom}, f.meta, secondary, DT_SINGLELINE | DT_VCENTER);
                c.fillRound({x1 - 1, line.top + d(1), x2 + 1, line.bottom - d(1)}, static_cast<float>(d(2)),
                            t.contrast() ? t[Token::accent] : t.highlight);
                c.text(match, {x1, line.top, x2 + 1, line.bottom}, f.meta,
                       t.contrast() ? t[Token::onAccent] : t[Token::ink], DT_SINGLELINE | DT_VCENTER);
                c.text(excerpt.substr(at + match.size()), {x2, line.top, line.right, line.bottom}, f.meta, secondary,
                       DT_SINGLELINE | DT_VCENTER);
                break;
            }
        }
        const auto body = excerpt.empty() ? wide(hit.snippet) : excerpt;
        c.text(body, line, f.meta, secondary, DT_SINGLELINE | DT_VCENTER);
        break;
    }
    case Kind::command: {
        c.icon(commandIcon(row.command->id), d(20), (h - d(16)) / 2, d(16), secondary);
        int right = w - d(20);
        if (row.command->keys[0]) right = keycap(shortcutText(row.command->keys[0]), right, (h - d(20)) / 2, (h + d(20)) / 2) - d(8);
        c.text(commandTitle(*row.command), {d(46), 0, right, h}, f.body, ink, DT_SINGLELINE | DT_VCENTER);
        break;
    }
    case Kind::notebook: {
        const auto& book = books_.at(row.index);
        c.fillRound({d(22), (h - d(14)) / 2, d(32), (h - d(14)) / 2 + d(14)}, static_cast<float>(d(2)), cover(book.id));
        c.text(L"Notebook", {w - d(120), 0, w - d(20), h}, f.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        c.text(fromUtf8(book.title), {d(44), 0, w - d(128), h}, f.body, ink, DT_SINGLELINE | DT_VCENTER);
        break;
    }
    }
}

LRESULT Palette::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(panel_, &paint);
        this->paint(dc);
        EndPaint(panel_, &paint);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, (*theme_)[Token::paper]);
        SetTextColor(dc, reinterpret_cast<HWND>(lParam) == footer_ ? (*theme_)[Token::inkSecondary] : (*theme_)[Token::ink]);
        return reinterpret_cast<LRESULT>(paper_);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (auto& chip : chips_) if (chip.draw(item, *theme_, *fonts_)) return TRUE;
        bookChip_.draw(item, *theme_, *fonts_);
        return TRUE;
    }
    case WM_COMMAND: {
        const auto id = LOWORD(wParam);
        if (id == paletteQueryId && HIWORD(wParam) == EN_CHANGE) search();
        else if (id >= paletteChipBase && id < paletteChipBase + 4) {
            SetFocus(query_);
            chooseMode(static_cast<Mode>(id - paletteChipBase));
        } else if (id == paletteBookChip) chooseBook();
        return 0;
    }
    case WM_NOTIFY: {
        auto& header = *reinterpret_cast<NMHDR*>(lParam);
        if (header.hwndFrom != list_) break;
        switch (header.code) {
        case NM_CUSTOMDRAW: return customDraw(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam));
        case LVN_GETDISPINFOW: {
            auto& info = *reinterpret_cast<NMLVDISPINFOW*>(lParam);
            const int i = info.item.iItem;
            if ((info.item.mask & LVIF_TEXT) && i >= 0 && i < static_cast<int>(results_.size()) && info.item.cchTextMax > 0) {
                const auto text = describe(results_[i]);
                wcsncpy_s(info.item.pszText, static_cast<std::size_t>(info.item.cchTextMax), text.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case NM_CLICK: {
            const auto& item = *reinterpret_cast<NMITEMACTIVATE*>(lParam);
            SetFocus(query_);
            if (selectable(item.iItem)) {
                select(item.iItem, false);
                activate();
            }
            return 0;
        }
        case LVN_ODCACHEHINT: {
            const auto& hint = *reinterpret_cast<NMLVCACHEHINT*>(lParam);
            for (int i = hint.iFrom; i <= hint.iTo && i < static_cast<int>(results_.size()); ++i)
                if (results_[i].kind == Kind::more && !waiting_) { requestNotes(true); break; }
            return 0;
        }
        case LVN_ITEMCHANGED: {
            // A click or the list's own keys moved the selection: follow it.
            const auto& change = *reinterpret_cast<NMLISTVIEW*>(lParam);
            if ((change.uNewState & LVIS_SELECTED) && change.iItem >= 0 && change.iItem != selected_ && selectable(change.iItem))
                select(change.iItem, false);
            return 0;
        }
        }
        break;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && open_) {
            const auto next = reinterpret_cast<HWND>(lParam);
            if (next != scrim_ && next != panel_) close();
        }
        return 0;
    case WM_CLOSE: close(); return 0;
    case WM_DPICHANGED:
        restyle();
        return 0;
    }
    return DefWindowProcW(panel_, message, wParam, lParam);
}

LRESULT CALLBACK Palette::panelProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = from(window);
    if (!self || !self->panel_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        return 0;
    }
}

LRESULT CALLBACK Palette::scrimProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = from(window);
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (self) self->close();
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        if (self) {
            SetDCBrushColor(dc, (*self->theme_)[Token::ink]);
            FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        EndPaint(window, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK Palette::queryProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (message == WM_GETDLGCODE) return DefSubclassProc(window, message, wParam, lParam) | DLGC_WANTALLKEYS;
    // Keys reach here only when something other than the message loop sent them.
    if (message == WM_CHAR && (wParam == VK_TAB || wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == 0x0B)) return 0;
    return DefSubclassProc(window, message, wParam, lParam);
}
}
