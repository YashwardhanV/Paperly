#include "library_view.h"
#include "text.h"
#include "uia.h"

#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace paperly {
namespace {
constexpr wchar_t libraryClass[] = L"Paperly.Library";
constexpr int sideRow = 32, noteRow = 88, headerHeight = 64, sideTop = 60;
constexpr int fullSide = 232, railSide = 56, listColumn = 300;
constexpr int fullWidth = 1180, railWidth = 860;
constexpr int settingsRow = 44;
constexpr UINT commitMessage = WM_APP + 1;

constexpr NoteId reviewPlace = -2;  // Not a notebook: the row opens the Review page.
constexpr NoteId todayPlace = -4;   // Not a notebook either: the row opens today's note.
std::wstring wide(const std::u16string& value) { return {value.begin(), value.end()}; }

std::wstring plural(int count, const wchar_t* one, const wchar_t* many) {
    return std::to_wstring(count) + L" " + (count == 1 ? one : many);
}

void setRowHeight(HWND list, HIMAGELIST& images, int height) {
    if (images) ImageList_Destroy(images);
    images = ImageList_Create(1, height, ILC_COLOR32, 1, 0);
    ListView_SetImageList(list, images, LVSIL_SMALL);
}

HWND makeList(HWND parent, int id, const wchar_t* name) {
    const auto list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | LVS_REPORT |
                                      LVS_OWNERDATA | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                      0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
                                      GetModuleHandleW(nullptr), nullptr);
    if (!list) throw std::runtime_error("Could not create the library");
    ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx = 100;
    ListView_InsertColumn(list, 0, &column);
    nameControl(list, name);
    return list;
}
}

LibraryView::~LibraryView() {
    if (sideRows_) ImageList_Destroy(sideRows_);
    if (noteRows_) ImageList_Destroy(noteRows_);
    if (mica_) DeleteObject(mica_);
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
}

int LibraryView::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(parent_)); }

void LibraryView::create(HWND parent, Panels& model, const Theme& theme, ChromeFonts& fonts, Host host) {
    parent_ = parent;
    model_ = &model;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = libraryClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, libraryClass, L"Library", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the library");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Library", ROLE_SYSTEM_PANE, 0);
    newNote_.create(window_, newPage, ButtonLook::primary, L"New note", Icon::plus, L"New note", L"Ctrl+Shift+N");
    ShowWindow(newNote_.handle(), SW_SHOWNA);
    sidebar_ = makeList(window_, librarySidebarId, L"Places and notebooks");
    notes_ = makeList(window_, libraryNotesId, L"Notes");
    more_.create(window_, rowBookMenu, ButtonLook::icon, L"Notebook actions", Icon::more);
    ShowWindow(more_.handle(), SW_SHOWNA);
    sort_.create(window_, sortCommand, ButtonLook::quiet, L"Sort Inbox", {}, L"Sort");
    empty_.create(window_, theme, fonts);
    settings_.create(window_, settingsCommand, ButtonLook::quiet, L"Settings", Icon::settings, L"Settings", L"Ctrl+,");
    ShowWindow(settings_.handle(), SW_SHOWNA);
    SetWindowSubclass(sidebar_, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(notes_, listProc, 2, reinterpret_cast<DWORD_PTR>(this));
    restyle();
}

void LibraryView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(parent_));
    const auto& t = *theme_;
    if (mica_) DeleteObject(mica_);
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
    mica_ = CreateSolidBrush(t[Token::mica]);
    surface_ = CreateSolidBrush(t[Token::surface]);
    field_ = CreateSolidBrush(t.field);
    if (edit_) SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(editList_ == notes_ ? fonts_->title : fonts_->body), TRUE);
    ListView_SetBkColor(sidebar_, t[Token::mica]);
    themeScrollbars(sidebar_, t);
    themeScrollbars(notes_, t);
    ListView_SetBkColor(notes_, t[Token::surface]);
    ListView_SetTextBkColor(notes_, t[Token::surface]);
    ListView_SetTextColor(notes_, t[Token::inkSecondary]);
    SendMessageW(notes_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    setRowHeight(sidebar_, sideRows_, d(sideRow));
    setRowHeight(notes_, noteRows_, d(noteRow));
    layout();
    empty_.restyle();
    showEmpty();
    InvalidateRect(window_, nullptr, TRUE);
    InvalidateRect(sidebar_, nullptr, TRUE);
    InvalidateRect(notes_, nullptr, TRUE);
}

LibraryMode LibraryView::mode(int clientWidth) const {
    if (clientWidth >= d(fullWidth)) return LibraryMode::full;
    if (clientWidth >= d(railWidth)) return LibraryMode::rail;
    return LibraryMode::drawer;
}

int LibraryView::width(int clientWidth) const {
    switch (mode(clientWidth)) {
    case LibraryMode::full: return d(fullSide + listColumn);
    case LibraryMode::rail: return d(railSide + listColumn);
    default: return 0;
    }
}

void LibraryView::place(int x, int y, int width, int height, LibraryMode mode) {
    if (!window_) return;
    const bool changed = mode != mode_;
    mode_ = mode;
    const bool visible = width > 0 && height > 0 && (mode != LibraryMode::drawer || drawerOpen);
    if (!visible || (changed && mode != LibraryMode::full && editing_ != Editing::note)) endEdit(false);
    if (!visible) {
        if (hasFocus()) SetFocus(parent_);
        ShowWindow(window_, SW_HIDE);
        canvas_.release();
        return;
    }
    SetWindowPos(window_, mode == LibraryMode::drawer ? HWND_TOP : nullptr, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | (mode == LibraryMode::drawer ? 0u : SWP_NOZORDER));
    if (changed) {
        const bool rail = mode != LibraryMode::full;
        newNote_.label(rail ? std::wstring{} : std::wstring(L"New note"));
        settings_.label(rail ? std::wstring{} : std::wstring(L"Settings"));
        settings_.hint(rail ? std::wstring{} : std::wstring(L"Ctrl+,"));
        InvalidateRect(sidebar_, nullptr, TRUE);
    }
    layout();
}

void LibraryView::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    sideWidth_ = d(mode_ == LibraryMode::full ? fullSide : railSide);
    listWidth_ = std::max(0, static_cast<int>(client.right) - sideWidth_);
    const int h = client.bottom;
    if (mode_ == LibraryMode::full) MoveWindow(newNote_.handle(), d(12), d(12), sideWidth_ - d(24), d(36), TRUE);
    else MoveWindow(newNote_.handle(), d(8), d(12), d(40), d(36), TRUE);
    MoveWindow(sidebar_, 0, d(sideTop), sideWidth_ - 1, std::max(0, h - d(sideTop) - d(settingsRow)), TRUE);
    if (mode_ == LibraryMode::full) MoveWindow(settings_.handle(), d(8), h - d(settingsRow) + d(4), sideWidth_ - d(17), d(34), TRUE);
    else MoveWindow(settings_.handle(), (sideWidth_ - d(36)) / 2, h - d(settingsRow) + d(4), d(36), d(34), TRUE);
    ListView_SetColumnWidth(sidebar_, 0, sideWidth_ - 1);
    MoveWindow(more_.handle(), sideWidth_ + listWidth_ - d(12) - d(30), d(17), d(30), d(30), TRUE);
    const int sort = sort_.preferredWidth(*fonts_);
    MoveWindow(sort_.handle(), sideWidth_ + listWidth_ - d(46) - sort, d(17), sort, d(30), TRUE);
    MoveWindow(notes_, sideWidth_, d(headerHeight), listWidth_ - 1, std::max(0, h - d(headerHeight)), TRUE);
    empty_.place(sideWidth_, d(headerHeight), listWidth_ - 1, std::max(0, h - d(headerHeight)));
    RECT list{};
    GetClientRect(notes_, &list);
    ListView_SetColumnWidth(notes_, 0, std::max<int>(d(100), list.right));
    placeEdit();
}

// Sort is offered in Inbox while it holds something.
void LibraryView::showSort() {
    const bool shown = !aside_ && model_->place() == 1 && count(1) > 0;
    if (shown != shownStyle(sort_.handle())) ShowWindow(sort_.handle(), shown ? SW_SHOWNA : SW_HIDE);
}

// An empty place says what goes there and has one button (U7).
void LibraryView::showEmpty() {
    if (!aside_ && !model_->valid()) return;  // The rows are on their way; keep what is shown.
    const bool focused = listHasFocus();
    if (aside_ || !model_->page.hits.empty()) {
        const bool button = focused && GetFocus() != notes_;
        empty_.hide();
        if (button) SetFocus(aside_ ? sidebar_ : notes_);
        return;
    }
    EmptyState::Content content;
    content.action = L"New note";
    content.command = newPage;
    const auto place = model_->place();
    if (place == ribbonsPlace) {
        content.icon = Icon::ribbon;
        content.title = L"No ribbons yet";
        content.text = L"Ctrl+Shift+B marks a line you want to find again.";
        content.command = 0;
    } else if (place < 0) {
        content.icon = Icon::trash;
        content.title = L"Trash is empty";
        content.text = L"Notes you delete wait here until you empty it.";
        content.action = L"Open Inbox";
        content.command = inboxCommand;
    } else if (place == 0) {
        content.icon = Icon::note;
        content.title = L"No notes yet";
        content.text = L"Start one here. It saves as you type.";
    } else if (place == 1) {
        content.icon = Icon::inbox;
        content.title = L"Inbox is empty";
        content.text = L"Quick Note puts new notes here, from any app.";
    } else {
        content.cover = cover(place);
        content.title = placeName(place) + L" is empty";
        content.text = L"Start a note here, or drag notes in from another notebook. Ctrl+K finds any note.";
    }
    empty_.show(std::move(content));
    if (focused) SetFocus(list());
}

void LibraryView::runEmpty() {
    if (empty_.command() != inboxCommand) return host_.command(empty_.command());
    chooseSide(0);
    focusList();
}

void LibraryView::paint(HDC dc) {
    const auto& t = *theme_;
    canvas_.paint(window_, dc, t[Token::mica], [&](Canvas& c) {
        RECT client{};
        GetClientRect(window_, &client);
        c.fillRound({sideWidth_, 0, client.right, client.bottom}, 0.f, t[Token::surface]);
        if (aside_) return;
        if (t.rules) {
            c.fillRound({sideWidth_ - 1, 0, sideWidth_, client.bottom}, 0.f, t[Token::rule]);
            c.fillRound({client.right - 1, 0, client.right, client.bottom}, 0.f, t[Token::rule]);
        }
        const auto book = model_->place();
        const int x = sideWidth_ + d(16);
        const int right = sideWidth_ + listWidth_ - d(48);
        c.text(placeName(book), {x, d(10), right, d(36)}, fonts_->heading, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
        std::wstring sub = plural(count(book), L"note", L"notes");
        sub += book > 0 ? L" \u00B7 your order" : L" \u00B7 recent first";
        if (model_->extending()) sub += L" \u00B7 loading";
        c.text(sub, {x, d(36), right, d(54)}, fonts_->meta, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER);
    });
}

std::wstring LibraryView::placeName(NoteId id) const {
    if (id == 0) return L"Recent";
    if (id == ribbonsPlace) return L"Ribbons";
    if (id < 0) return L"Trash";
    if (const auto* book = model_->book(id)) return id == 1 ? std::wstring(L"Inbox") : fromUtf8(book->title);
    return id == 1 ? L"Inbox" : L"Notebook";
}

int LibraryView::count(NoteId id) const {
    const auto& page = model_->page;
    if (id == 0) return page.total;
    if (id == ribbonsPlace) return page.marked;
    if (id < 0) return page.trashed;
    for (const auto& [book, notes] : page.counts) if (book == id) return notes;
    return 0;
}

COLORREF LibraryView::cover(NoteId id) const {
    const auto& t = *theme_;
    if (const auto* book = model_->book(id)) {
        const auto ink = static_cast<std::size_t>(book->defaults.ink);
        if (ink > 0 && ink < t.inks.size()) return t.inks[ink];
    }
    return t[Token::inkSecondary];
}

void LibraryView::rebuildSidebar() {
    sides_.clear();
    sides_.push_back({Place::inbox, 1});
    sides_.push_back({Place::today, todayPlace});
    sides_.push_back({Place::recent, 0});
    sides_.push_back({Place::ribbons, ribbonsPlace});
    sides_.push_back({Place::review, reviewPlace});
    sides_.push_back({Place::trash, -1});
    sides_.push_back({Place::header, 0});
    for (const auto& book : model_->page.books) if (book.id > 1) sides_.push_back({Place::book, book.id});
    if (editing_ == Editing::draft) sides_.push_back({Place::draft, 0});
    updating_ = true;
    ListView_SetItemCountEx(sidebar_, static_cast<int>(sides_.size()), LVSICF_NOSCROLL);
    int selected = -1;
    for (int i = 0; i < static_cast<int>(sides_.size()); ++i) {
        if (aside_ == reviewCommand ? sides_[i].kind == Place::review : aside_ == sortCommand ? sides_[i].kind == Place::inbox :
            sides_[i].kind != Place::header && sides_[i].id == model_->place()) selected = i;
    }
    const int focused = ListView_GetNextItem(sidebar_, -1, LVNI_FOCUSED);
    ListView_SetItemState(sidebar_, -1, 0, LVIS_SELECTED);
    if (selected >= 0) {
        // These rows run a command and are never the chosen place, so the arrows' focus stays on them.
        const bool keepFocus = focused >= 0 && focused < static_cast<int>(sides_.size()) &&
                               (sides_[focused].kind == Place::header || sides_[focused].kind == Place::today);
        ListView_SetItemState(sidebar_, selected, LVIS_SELECTED | (keepFocus ? 0 : LVIS_FOCUSED),
                              LVIS_SELECTED | (keepFocus ? 0 : LVIS_FOCUSED));
    }
    updating_ = false;
    showSort();
    InvalidateRect(sidebar_, nullptr, FALSE);
}

void LibraryView::update() {
    if (!window_) return;
    rebuildSidebar();
    const auto& hits = model_->page.hits;
    const int total = static_cast<int>(hits.size());
    updating_ = true;
    const int oldCount = ListView_GetItemCount(notes_);
    ListView_SetItemCountEx(notes_, total, LVSICF_NOSCROLL | (total >= oldCount ? LVSICF_NOINVALIDATEALL : 0u));
    int selected = model_->chosen();
    if (keepNote_ && listHasFocus()) {
        // Keep the row the keyboard is on when a save refreshes the list.
        for (int i = 0; i < total; ++i) {
            if (hits[static_cast<std::size_t>(i)].note != keepNote_) continue;
            selected = i;
            model_->choose(i);
            break;
        }
    }
    ListView_SetItemState(notes_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (selected >= 0) ListView_SetItemState(notes_, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    if (model_->valid() && std::exchange(follow_, false) && selected >= 0) ListView_EnsureVisible(notes_, selected, FALSE);
    const auto book = model_->place();
    if (book != shownBook_ && model_->valid()) {
        shownBook_ = book;
        const auto memory = scroll_.find(book);
        const int top = memory == scroll_.end() ? 0 : std::min(memory->second, std::max(0, total - 1));
        if (total > 0) {
            ListView_EnsureVisible(notes_, std::min(total - 1, top + std::max(1, ListView_GetCountPerPage(notes_)) - 1), FALSE);
            ListView_EnsureVisible(notes_, top, FALSE);
        }
        if (selected >= 0 && memory == scroll_.end()) ListView_EnsureVisible(notes_, selected, FALSE);
    }
    updating_ = false;
    showEmpty();
    InvalidateRect(notes_, nullptr, FALSE);
    RECT header{sideWidth_, 0, sideWidth_ + listWidth_, d(headerHeight)};
    InvalidateRect(window_, &header, FALSE);
    keepDetails();
    if (host_.trace) host_.trace("LibraryViewUpdated");
}

// Snippets are the bulk of a row, so only rows near the view keep one: scrolling 10,000 notes
// then holds titles, dates and counts (what Narrator reads) and a few hundred snippets.
void LibraryView::keepDetails() {
    const int total = static_cast<int>(model_->page.hits.size());
    if (!notes_ || total == 0 || !model_->valid()) return;
    const int top = ListView_GetTopIndex(notes_);
    const int shown = std::max(1, ListView_GetCountPerPage(notes_));
    constexpr int kept = 300, ahead = 20;
    // A refill can hold back an extend; ask again once it lands if the view still reaches the end.
    if (top + shown >= total - 10 && model_->extend()) return;
    model_->trim(static_cast<std::size_t>(std::max(0, top - kept)), static_cast<std::size_t>(top + shown + kept));
    const auto& hits = model_->page.hits;
    for (int i = std::max(0, top - ahead); i < std::min(total, top + shown + ahead); ++i) {
        if (hits[static_cast<std::size_t>(i)].detailed) continue;
        // Start a page early, so the rows just above the view fill in the same read.
        if (model_->refill(static_cast<std::size_t>(std::max(0, i - ahead)))) {
            refilled_ = true;
            if (host_.trace) host_.trace("LibraryRefill");
        }
        return;
    }
    if (std::exchange(refilled_, false) && host_.trace) host_.trace("LibraryDetailsReady");
}

void LibraryView::rememberScroll() {
    if (shownBook_ == -2) return;
    scroll_[shownBook_] = ListView_GetTopIndex(notes_);
}

void LibraryView::chooseSide(int index) {
    if (index < 0 || index >= static_cast<int>(sides_.size())) return;
    const auto side = sides_[static_cast<std::size_t>(index)];  // A copy: the commands below rebuild the rows.
    if (side.kind == Place::review) {
        if (host_.review) host_.review(false);
        return;
    }
    // Passing Today with the arrows opens nothing: Enter or a click does.
    if (side.kind == Place::header || side.kind == Place::today) return;
    const bool moved = side.id != model_->place();
    if (moved) {
        rememberScroll();
        keepNote_ = 0;
        model_->selectBook(side.id);
    }
    // Choosing a place from Settings, Review or revision mode goes back to the notes. The place is
    // chosen first, so the rebuilt sidebar keeps the row the arrow keys are on.
    if (aside_ && host_.command) host_.command(aside_);
    if (!moved) return;
    InvalidateRect(window_, nullptr, FALSE);
    if (host_.trace) host_.trace("LibraryBookChosen");
}

bool LibraryView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && (focus == window_ || IsChild(window_, focus));
}
bool LibraryView::listHasFocus() const {
    const auto focus = GetFocus();
    return notes_ && focus && (focus == notes_ || IsChild(empty_.handle(), focus));
}
bool LibraryView::sidebarHasFocus() const { return sidebar_ && GetFocus() == sidebar_; }

void LibraryView::focusList() {
    if (!IsWindowVisible(window_)) return;
    SetFocus(list());
    if (ListView_GetNextItem(notes_, -1, LVNI_FOCUSED) < 0 && ListView_GetItemCount(notes_) > 0) {
        const int i = std::max(0, model_->chosen());
        ListView_SetItemState(notes_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
}

void LibraryView::focusSidebar() {
    if (IsWindowVisible(window_)) SetFocus(sidebar_);
}

bool LibraryView::keyboard(const MSG& message) {
    if (message.message != WM_KEYDOWN || !window_ || !IsWindowVisible(window_)) return false;
    const bool control = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    const auto send = [&](UINT command) {
        host_.command(command);
        return true;
    };
    if (empty_.button() && message.hwnd == empty_.button()) {
        switch (message.wParam) {
        case VK_RETURN: runEmpty(); return true;
        case VK_LEFT: focusSidebar(); return true;
        case VK_UP: case VK_DOWN: case VK_RIGHT: return true;
        default: return false;
        }
    }
    if (message.hwnd == notes_) {
        const bool trash = model_->query.notebook < 0;
        const bool any = model_->chosen() >= 0;
        switch (message.wParam) {
        case VK_RETURN: return any ? send(openHit) : true;
        case VK_F2: return !trash && any ? send(rowRename) : true;
        case VK_DELETE: return any ? send(trash ? rowPurge : rowTrash) : true;
        case VK_LEFT:
            if (control || shift) return false;
            focusSidebar();
            return true;
        case VK_UP:
        case VK_DOWN:
            if (!control || !shift) return false;
            if (ordered() && any) send(message.wParam == VK_UP ? rowUp : rowDown);
            return true;
        default: return false;
        }
    }
    if (message.hwnd == sidebar_) {
        const int i = ListView_GetNextItem(sidebar_, -1, LVNI_FOCUSED);
        const Side* side = i >= 0 && i < static_cast<int>(sides_.size()) ? &sides_[static_cast<std::size_t>(i)] : nullptr;
        const bool book = side && side->kind == Place::book;
        switch (message.wParam) {
        case VK_RETURN:
            if (side && side->kind == Place::header) return send(createBook);
            if (side && side->kind == Place::today) return send(todayCommand);
            if (side && side->kind == Place::review) {
                host_.review(true);
                return true;
            }
            focusList();
            return true;
        case VK_RIGHT:
            if (control || shift) return false;
            focusList();
            return true;
        case VK_F2: return book ? send(renameBook) : true;
        case VK_DELETE: return book ? send(removeBook) : true;
        case VK_UP:
        case VK_DOWN:
            if (!control || !shift) return false;
            if (book) send(message.wParam == VK_UP ? bookUp : bookDown);
            return true;
        default: return false;
        }
    }
    return false;
}

std::wstring LibraryView::sideName(const Side& side) const {
    switch (side.kind) {
    case Place::header: return {};
    case Place::today: return L"Today";
    case Place::review: return L"Review";
    default: return placeName(side.id);
    }
}

std::wstring LibraryView::sideText(const Side& side) const {
    switch (side.kind) {
    case Place::today: return L"Today, opens or starts today's note";
    case Place::header: return L"New notebook";
    case Place::draft: return L"New notebook name";
    case Place::review: return L"Review, " + plural(model_->page.due, L"question", L"questions") + L" due";
    case Place::book: return placeName(side.id) + L", notebook, " + plural(count(side.id), L"note", L"notes");
    default: return placeName(side.id) + L", " + plural(count(side.id), L"note", L"notes");
    }
}

std::wstring LibraryView::noteText(const Hit& hit) const {
    std::wstring text = hit.title.empty() ? L"Untitled" : fromUtf8(hit.title);
    text += L", " + (hit.notebook == 1 ? std::wstring(L"Inbox") : fromUtf8(hit.book));
    if (hit.pinned) text += L", pinned";
    const auto date = friendlyDate(hit.edited);
    if (!date.empty()) text += L", " + date;
    if (hit.ribbons) text += L", " + plural(hit.ribbons, L"ribbon", L"ribbons");
    if (hit.questions) text += L", " + plural(hit.questions, L"question", L"questions");
    if (hit.note == model_->active) text += L", open";
    return text;
}

void LibraryView::drawSide(Canvas& c, const Side& side, const RECT& area, bool selected, bool focused) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    const int w = area.right, h = area.bottom;
    const bool rail = mode_ != LibraryMode::full;
    if (side.kind == Place::header) {
        if (rail) {
            if (t.rules) c.fillRound({d(14), d(6), w - d(14), d(7)}, 0.f, t[Token::rule]);
            c.icon(Icon::plus, (w - d(16)) / 2, (h - d(16)) / 2 + d(3), d(16), t[Token::inkSecondary]);
        } else {
            c.text(capitals(L"Notebooks"), {d(20), d(8), w - d(44), h}, f.caps, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER);
            c.icon(Icon::plus, w - d(20) - d(14), (h - d(14)) / 2 + d(4), d(14), t[Token::inkSecondary]);
        }
        if (focused) c.focusRing({d(6), d(2), w - d(6), h - d(2)}, static_cast<float>(d(6)), t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
        return;
    }
    const RECT row{d(8), d(2), w - d(8), h - d(2)};
    if (side.kind == Place::today) selected = false;  // Its focus ring shows where the arrows are.
    if (selected) c.fillRound(row, static_cast<float>(d(6)), t.selected);
    const auto ink = selected ? t.selectedInk : t[Token::ink];
    const auto secondary = selected && t.contrast() ? t.selectedInk : t[Token::inkSecondary];
    const int iconX = rail ? (w - d(16)) / 2 : d(18);
    const int iconY = (h - d(16)) / 2;
    switch (side.kind) {
    case Place::draft: c.icon(Icon::notebook, iconX, iconY, d(16), secondary); break;
    case Place::inbox: c.icon(Icon::inbox, iconX, iconY, d(16), secondary); break;
    case Place::today: c.icon(Icon::calendar, iconX, iconY, d(16), secondary); break;
    case Place::ribbons: c.icon(Icon::ribbon, iconX, iconY, d(16), secondary); break;
    case Place::recent: c.icon(Icon::clock, iconX, iconY, d(16), secondary); break;
    case Place::review: c.icon(Icon::question, iconX, iconY, d(16), secondary); break;
    case Place::trash: c.icon(Icon::trash, iconX, iconY, d(16), secondary); break;
    default: {
        const int x = rail ? (w - d(12)) / 2 : d(20);
        c.fillRound({x, (h - d(14)) / 2, x + d(12), (h + d(14)) / 2}, static_cast<float>(d(2)), cover(side.id));
        break;
    }
    }
    if (side.kind == Place::review) {
        const int due = model_->page.due;
        const auto fill = selected && t.contrast() ? t.selectedInk : t[Token::accent];
        if (rail) {
            if (due) c.fillRound({iconX + d(12), iconY - d(3), iconX + d(19), iconY + d(4)}, static_cast<float>(d(3)), fill);
        } else {
            c.text(L"Review", {d(44), 0, w - d(84), h}, selected ? f.strong : f.body, ink, DT_SINGLELINE | DT_VCENTER);
            if (due) {
                const RECT pill{w - d(82), (h - d(20)) / 2, w - d(16), (h + d(20)) / 2};
                c.fillRound(pill, static_cast<float>(d(10)), fill);
                c.text((due > 999 ? std::wstring(L"999+") : std::to_wstring(due)) + L" due", pill, f.meta,
                       selected && t.contrast() ? t.selected : t[Token::onAccent], DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            }
        }
    } else if (side.kind == Place::today) {
        if (!rail) c.text(sideName(side), {d(44), 0, w - d(18), h}, f.body, ink, DT_SINGLELINE | DT_VCENTER);
    } else if (!rail && side.kind != Place::draft) {
        const auto number = std::to_wstring(count(side.id));
        c.text(number, {w - d(64), 0, w - d(18), h}, f.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        c.text(placeName(side.id), {d(44), 0, w - d(68), h}, selected ? f.strong : f.body, ink, DT_SINGLELINE | DT_VCENTER);
    }
    if (focused) c.focusRing(row, static_cast<float>(d(6)), t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
}

void LibraryView::drawNote(Canvas& c, const Hit& hit, const RECT& area, bool selected, bool focused, bool hot) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    const int w = area.right, h = area.bottom;
    const RECT card{d(8), d(3), w - d(8), h - d(3)};
    const bool contrast = t.contrast();
    if (selected) {
        c.fillRound(card, static_cast<float>(d(8)), contrast ? t.selected : t.card);
        c.strokeRound(card, static_cast<float>(d(8)), contrast ? t.selectedRing : t.cardRing, 1.f);
    } else if (hot) c.fillRound(card, static_cast<float>(d(8)), t.hover);
    const auto ink = selected && contrast ? t.selectedInk : t[Token::ink];
    const auto secondary = selected && contrast ? t.selectedInk : t[Token::inkSecondary];
    if (hit.note == model_->active) c.fillRound({d(8), d(16), d(11), h - d(16)}, static_cast<float>(d(1)), t[Token::accent]);
    const int left = d(20), right = w - d(20);
    const auto title = hit.title.empty() ? std::wstring(L"Untitled") : fromUtf8(hit.title);
    c.text(title, {left, d(10), right, d(30)}, f.title, ink, DT_SINGLELINE | DT_VCENTER);
    const auto snippet = wide(hit.snippet);
    if (!snippet.empty())
        c.text(snippet, {left, d(31), right, d(63)}, f.snippet, secondary, DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
    std::wstring meta;
    if (model_->query.notebook <= 0) meta = hit.notebook == 1 ? std::wstring(L"Inbox") : fromUtf8(hit.book);
    const auto date = friendlyDate(hit.edited);
    if (!date.empty()) meta += (meta.empty() ? L"" : L" \u00B7 ") + date;
    const RECT line{left, h - d(26), right, h - d(10)};
    int x = left;
    if (hit.pinned) {
        meta = meta.empty() ? std::wstring(L"Pinned") : L"Pinned \u00B7 " + meta;
        c.icon(Icon::pin, x, line.top + d(2), d(12), secondary);
        x += d(16);
    }
    if (!meta.empty()) {
        c.text(meta, {x, line.top, right, line.bottom}, f.meta, secondary, DT_SINGLELINE | DT_VCENTER);
        HDC measure = GetDC(nullptr);
        const auto old = SelectObject(measure, f.meta);
        SIZE size{};
        GetTextExtentPoint32W(measure, meta.c_str(), static_cast<int>(meta.size()), &size);
        SelectObject(measure, old);
        ReleaseDC(nullptr, measure);
        x += size.cx + d(10);
    }
    if (hit.ribbons && x < right - d(40)) {
        c.icon(Icon::ribbon, x, line.top + d(2), d(12), contrast ? secondary : t[Token::ribbon]);
        x += d(15);
        const auto number = std::to_wstring(hit.ribbons);
        c.text(number, {x, line.top, x + d(24), line.bottom}, f.meta, contrast ? secondary : t[Token::ribbon], DT_SINGLELINE | DT_VCENTER);
        x += d(8) * static_cast<int>(number.size()) + d(8);
    }
    if (hit.questions && x < right - d(60))
        c.text(plural(hit.questions, L"question", L"questions"), {x, line.top, right, line.bottom}, f.meta, secondary,
               DT_SINGLELINE | DT_VCENTER);
    if (focused) c.focusRing(card, static_cast<float>(d(8)), contrast ? t[Token::ink] : t[Token::accent], fonts_->dpi);
}

LRESULT LibraryView::sidebarDraw(NMLVCUSTOMDRAW& draw) {
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        const int i = static_cast<int>(draw.nmcd.dwItemSpec);
        if (i < 0 || i >= static_cast<int>(sides_.size())) return CDRF_SKIPDEFAULT;
        RECT area{};
        ListView_GetItemRect(sidebar_, i, &area, LVIR_BOUNDS);
        RECT client{};
        GetClientRect(sidebar_, &client);
        area.left = 0;
        area.right = client.right;
        if (area.bottom <= area.top || area.right <= 0) return CDRF_SKIPDEFAULT;
        const auto state = ListView_GetItemState(sidebar_, i, LVIS_SELECTED | LVIS_FOCUSED);
        if (sideCanvas_.begin({area.right, area.bottom - area.top}, (*theme_)[Token::mica])) {
            const RECT local{0, 0, area.right, area.bottom - area.top};
            drawSide(sideCanvas_, sides_[static_cast<std::size_t>(i)], local,
                     (state & LVIS_SELECTED) != 0, (state & LVIS_FOCUSED) && GetFocus() == sidebar_);
            const auto& t = *theme_;
            if (dragging_ && i == dropRow_) {
                const RECT row{d(8), d(2), local.right - d(8), local.bottom - d(2)};
                sideCanvas_.focusRing(row, static_cast<float>(d(6)), t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
            }
            if (edit_ && editList_ == sidebar_ && i == editRow_) {
                RECT field = editArea();
                OffsetRect(&field, 0, -area.top);
                InflateRect(&field, d(4), d(3));
                sideCanvas_.fillRound(field, static_cast<float>(d(5)), t.field);
                sideCanvas_.focusRing(field, static_cast<float>(d(5)), t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
            }
            sideCanvas_.end(draw.nmcd.hdc, {area.left, area.top});
        }
        return CDRF_SKIPDEFAULT;
    }
    default: return CDRF_DODEFAULT;
    }
}

LRESULT LibraryView::notesDraw(NMLVCUSTOMDRAW& draw) {
    switch (draw.nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        const int i = static_cast<int>(draw.nmcd.dwItemSpec);
        const auto& hits = model_->page.hits;
        if (i < 0 || i >= static_cast<int>(hits.size())) return CDRF_SKIPDEFAULT;
        RECT area{};
        ListView_GetItemRect(notes_, i, &area, LVIR_BOUNDS);
        RECT client{};
        GetClientRect(notes_, &client);
        area.left = 0;
        area.right = client.right;
        if (area.bottom <= area.top || area.right <= 0) return CDRF_SKIPDEFAULT;
        const auto state = ListView_GetItemState(notes_, i, LVIS_SELECTED | LVIS_FOCUSED);
        if (rowCanvas_.begin({area.right, area.bottom - area.top}, (*theme_)[Token::surface])) {
            drawNote(rowCanvas_, hits[static_cast<std::size_t>(i)], {0, 0, area.right, area.bottom - area.top},
                     (state & LVIS_SELECTED) != 0, (state & LVIS_FOCUSED) && GetFocus() == notes_, i == hot_);
            if (edit_ && editList_ == notes_ && i == editRow_) {
                const auto& t = *theme_;
                RECT field = editArea();
                OffsetRect(&field, 0, -area.top);
                InflateRect(&field, d(5), d(3));
                rowCanvas_.fillRound(field, static_cast<float>(d(5)), t.field);
                rowCanvas_.focusRing(field, static_cast<float>(d(5)), t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
            }
            rowCanvas_.end(draw.nmcd.hdc, {area.left, area.top});
        }
        return CDRF_SKIPDEFAULT;
    }
    default: return CDRF_DODEFAULT;
    }
}

void LibraryView::sideMenu(POINT at) {
    const int i = ListView_GetNextItem(sidebar_, -1, LVNI_FOCUSED);
    if (i < 0 || i >= static_cast<int>(sides_.size())) return;
    menuFor(sides_[static_cast<std::size_t>(i)], at);
}

void LibraryView::bookMenu() {
    const auto book = model_->place();
    const Side side{book == ribbonsPlace ? Place::ribbons : book > 1 ? Place::book : book == 1 ? Place::inbox : book == 0 ? Place::recent : Place::trash, book};
    RECT bounds{};
    GetWindowRect(more_.handle(), &bounds);
    menuFor(side, {bounds.left, bounds.bottom});
}

void LibraryView::menuFor(const Side& side, POINT at) {
    if (side.kind == Place::review || side.kind == Place::today) return;
    const auto menu = CreatePopupMenu();
    if (side.kind == Place::book) {
        AppendMenuW(menu, MF_STRING, renameBook, L"&Rename notebook\tF2");
        AppendMenuW(menu, MF_STRING, defaultsCommand, L"Use current look as notebook &default");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, bookUp, L"Move &up\tCtrl+Shift+Up");
        AppendMenuW(menu, MF_STRING, bookDown, L"Move &down\tCtrl+Shift+Down");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, removeBook, L"Re&move notebook…\tDel");
    } else if (side.kind == Place::trash) {
        AppendMenuW(menu, MF_STRING | (count(-1) ? 0u : MF_GRAYED), emptyTrashCommand, L"&Empty Trash…");
    } else if (side.kind == Place::header) {
        AppendMenuW(menu, MF_STRING, createBook, L"&New notebook…");
    } else {
        AppendMenuW(menu, MF_STRING, newPage, L"&New note here\tCtrl+Shift+N");
        if (side.kind == Place::inbox) AppendMenuW(menu, MF_STRING | (count(1) ? 0u : MF_GRAYED), sortCommand, L"&Sort Inbox");
    }
    const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, at.x, at.y, 0, parent_, nullptr));
    DestroyMenu(menu);
    if (chosen) host_.command(chosen);
}

void LibraryView::noteMenu(POINT at) {
    if (model_->chosen() < 0) return;
    const bool trash = model_->query.notebook < 0;
    const auto menu = CreatePopupMenu();
    if (trash) {
        AppendMenuW(menu, MF_STRING, openHit, L"&Restore\tEnter");
        AppendMenuW(menu, MF_STRING, rowPurge, L"&Delete forever…\tDel");
    } else {
        AppendMenuW(menu, MF_STRING, openHit, L"&Open\tEnter");
        AppendMenuW(menu, MF_STRING, rowRename, L"Re&name…\tF2");
        AppendMenuW(menu, MF_STRING, rowMove, L"&Move to…");
        const auto hit = model_->selected();
        AppendMenuW(menu, MF_STRING, rowPin, hit && hit->pinned ? L"Un&pin\tCtrl+Alt+P" : L"&Pin to top\tCtrl+Alt+P");
        AppendMenuW(menu, MF_STRING, rowCopyTitle, L"&Copy title");
        AppendMenuW(menu, MF_STRING, rowCopyMarkdown, L"Copy as Mar&kdown");
        AppendMenuW(menu, MF_STRING, rowCopyForAi, L"Copy for &AI");
        if (ordered()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, rowUp, L"Move &up\tCtrl+Shift+Up");
            AppendMenuW(menu, MF_STRING, rowDown, L"Move do&wn\tCtrl+Shift+Down");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, rowTrash, L"Move to &Trash\tDel");
    }
    const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, at.x, at.y, 0, parent_, nullptr));
    DestroyMenu(menu);
    if (chosen) host_.command(chosen);
}

LRESULT LibraryView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        this->paint(dc);
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_SIZE: layout(); return 0;
    case WM_CTLCOLORBTN:
        return reinterpret_cast<LRESULT>(reinterpret_cast<HWND>(lParam) == more_.handle() || reinterpret_cast<HWND>(lParam) == sort_.handle() ? surface_ : mica_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (!newNote_.draw(item, *theme_, *fonts_) && !sort_.draw(item, *theme_, *fonts_) && !settings_.draw(item, *theme_, *fonts_)) more_.draw(item, *theme_, *fonts_);
        return TRUE;
    }
    case WM_COMMAND:
        if (lParam && reinterpret_cast<HWND>(lParam) == empty_.handle()) runEmpty();
        else if (lParam && (LOWORD(wParam) == newPage || LOWORD(wParam) == sortCommand)) host_.command(LOWORD(wParam));
        else if (lParam && LOWORD(wParam) == rowBookMenu) bookMenu();
        else if (lParam && LOWORD(wParam) == settingsCommand) host_.command(settingsCommand);
        return 0;
    case commitMessage: endEdit(true); return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            POINT at{};
            GetCursorPos(&at);
            dragOver(at);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (dragging_) {
            endDrag(true);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (dragging_) endDrag(false);
        return 0;
    case WM_CONTEXTMENU: {
        const auto source = reinterpret_cast<HWND>(wParam);
        POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (at.x == -1 && at.y == -1) {
            // From the keyboard: open at the focused row.
            const auto list = source == sidebar_ ? sidebar_ : notes_;
            const int i = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
            RECT row{};
            if (i >= 0 && ListView_GetItemRect(list, i, &row, LVIR_BOUNDS)) at = {row.left + d(24), row.top + d(16)};
            ClientToScreen(list, &at);
        }
        if (source == sidebar_) sideMenu(at);
        else if (source == notes_) noteMenu(at);
        return 0;
    }
    case WM_NOTIFY: {
        auto& header = *reinterpret_cast<NMHDR*>(lParam);
        const bool side = header.hwndFrom == sidebar_;
        if (!side && header.hwndFrom != notes_) break;
        switch (header.code) {
        case NM_CUSTOMDRAW: return side ? sidebarDraw(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam))
                                        : notesDraw(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam));
        case LVN_GETDISPINFOW: {
            auto& info = *reinterpret_cast<NMLVDISPINFOW*>(lParam);
            const int i = info.item.iItem;
            if (!(info.item.mask & LVIF_TEXT) || info.item.cchTextMax <= 0 || i < 0) return 0;
            std::wstring text;
            if (side && i < static_cast<int>(sides_.size())) text = sideText(sides_[static_cast<std::size_t>(i)]);
            else if (!side && i < static_cast<int>(model_->page.hits.size())) text = noteText(model_->page.hits[static_cast<std::size_t>(i)]);
            wcsncpy_s(info.item.pszText, static_cast<std::size_t>(info.item.cchTextMax), text.c_str(), _TRUNCATE);
            return 0;
        }
        case LVN_ODFINDITEMW: {
            // Type-ahead: the next row whose title starts with the typed text.
            const auto& find = *reinterpret_cast<NMLVFINDITEMW*>(lParam);
            if (!(find.lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || !find.lvfi.psz) return -1;
            std::wstring needle = find.lvfi.psz;
            CharLowerBuffW(needle.data(), static_cast<DWORD>(needle.size()));
            const int total = side ? static_cast<int>(sides_.size()) : static_cast<int>(model_->page.hits.size());
            for (int step = 0; step < total; ++step) {
                const int i = (find.iStart + step) % total;
                std::wstring title = side ? sideName(sides_[static_cast<std::size_t>(i)])
                                          : fromUtf8(model_->page.hits[static_cast<std::size_t>(i)].title);
                CharLowerBuffW(title.data(), static_cast<DWORD>(title.size()));
                if (title.starts_with(needle)) return i;
            }
            return -1;
        }
        case LVN_ITEMCHANGED: {
            const auto& change = *reinterpret_cast<NMLISTVIEW*>(lParam);
            if (updating_ || change.iItem < 0 || !(change.uNewState & LVIS_SELECTED) || (change.uOldState & LVIS_SELECTED)) return 0;
            if (side) chooseSide(change.iItem);
            else {
                model_->choose(change.iItem);
                if (change.iItem < static_cast<int>(model_->page.hits.size()))
                    keepNote_ = model_->page.hits[static_cast<std::size_t>(change.iItem)].note;
            }
            return 0;
        }
        case LVN_ODCACHEHINT: {
            if (side) return 0;
            const auto& hint = *reinterpret_cast<NMLVCACHEHINT*>(lParam);
            if (hint.iTo >= static_cast<int>(model_->page.hits.size()) - 10 && model_->extend()) {
                RECT top{sideWidth_, 0, sideWidth_ + listWidth_, d(headerHeight)};
                InvalidateRect(window_, &top, FALSE);
                if (host_.trace) host_.trace("LibraryExtend");
                return 0;
            }
            keepDetails();
            return 0;
        }
        case NM_CLICK: {
            const auto& item = *reinterpret_cast<NMITEMACTIVATE*>(lParam);
            if (item.iItem < 0) return 0;
            if (side) {
                const auto kind = sides_[static_cast<std::size_t>(item.iItem)].kind;
                if (kind == Place::header) host_.command(createBook);
                else if (kind == Place::today) host_.command(todayCommand);
                else if (kind == Place::review) host_.review(true);
                // Inbox is the chosen row while it is being sorted: a click goes back to its list.
                else if (kind == Place::inbox && aside_ == sortCommand) host_.command(sortCommand);
            } else {
                model_->choose(item.iItem);
                host_.command(openHit);
            }
            return 0;
        }
        case LVN_BEGINDRAG: {
            // A note dragged onto a notebook in the sidebar moves there.
            const auto& drag = *reinterpret_cast<NMLISTVIEW*>(lParam);
            if (side || model_->query.notebook < 0 || drag.iItem < 0 ||
                drag.iItem >= static_cast<int>(model_->page.hits.size()) || mode_ != LibraryMode::full) return 0;
            endEdit(true);
            const auto& hit = model_->page.hits[static_cast<std::size_t>(drag.iItem)];
            dragNote_ = hit.note;
            dragFrom_ = hit.notebook;
            dropRow_ = -1;
            dragging_ = true;
            SetCapture(window_);
            if (host_.trace) host_.trace("LibraryDragStart");
            return 0;
        }
        case NM_SETFOCUS:
        case NM_KILLFOCUS: {
            // The focus ring follows keyboard focus.
            const auto list = side ? sidebar_ : notes_;
            const int i = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
            if (i >= 0) ListView_RedrawItems(list, i, i);
            return 0;
        }
        }
        break;
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK LibraryView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<LibraryView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT CALLBACK LibraryView::listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto* self = reinterpret_cast<LibraryView*>(data);
    if (window == self->notes_) {
        if (message == WM_MOUSEMOVE) {
            LVHITTESTINFO test{};
            test.pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int hot = ListView_HitTest(window, &test);
            if (hot != self->hot_) {
                const int old = std::exchange(self->hot_, hot);
                if (old >= 0) ListView_RedrawItems(window, old, old);
                if (hot >= 0) ListView_RedrawItems(window, hot, hot);
            }
            if (!self->tracking_) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
                self->tracking_ = TrackMouseEvent(&track) != FALSE;
            }
        } else if (message == WM_MOUSELEAVE) {
            self->tracking_ = false;
            if (const int old = std::exchange(self->hot_, -1); old >= 0) ListView_RedrawItems(window, old, old);
        }
    }
    if (message == WM_GETDLGCODE) return DefSubclassProc(window, message, wParam, lParam) | DLGC_WANTARROWS;
    if (self->edit_ && reinterpret_cast<HWND>(lParam) == self->edit_) {
        if (message == WM_CTLCOLOREDIT) {
            const auto dc = reinterpret_cast<HDC>(wParam);
            SetBkColor(dc, self->theme_->field);
            SetTextColor(dc, (*self->theme_)[Token::ink]);
            return reinterpret_cast<LRESULT>(self->field_);
        }
        // Leaving the field keeps the name, after the focus change finishes.
        if (message == WM_COMMAND && HIWORD(wParam) == EN_KILLFOCUS) PostMessageW(self->window_, commitMessage, 0, 0);
    }
    if (self->edit_ && self->editList_ == window && (message == WM_VSCROLL || message == WM_MOUSEWHEEL)) self->endEdit(true);
    return DefSubclassProc(window, message, wParam, lParam);
}

// ---- U4: inline names, drag to a notebook and the Settings row ---------------------------------

RECT LibraryView::editArea() const {
    RECT row{};
    if (!editList_ || editRow_ < 0 || !ListView_GetItemRect(editList_, editRow_, &row, LVIR_BOUNDS)) return {};
    RECT client{};
    GetClientRect(editList_, &client);
    if (editList_ == notes_) return {d(20), row.top + d(10), client.right - d(20), row.top + d(31)};
    const int line = d(22);
    const int top = row.top + (row.bottom - row.top - line) / 2;
    return {d(44), top, client.right - d(20), top + line};
}

void LibraryView::placeEdit() {
    if (!edit_) return;
    const auto area = editArea();
    MoveWindow(edit_, area.left, area.top, std::max<int>(0, area.right - area.left), std::max<int>(0, area.bottom - area.top), TRUE);
}

bool LibraryView::beginEdit(Editing kind, HWND list, int row, NoteId id, const std::wstring& text) {
    if (!window_ || !shownStyle(window_) || row < 0) return false;
    endEdit(true);
    ListView_EnsureVisible(list, row, FALSE);
    editing_ = kind;
    editList_ = list;
    editRow_ = row;
    editId_ = id;
    original_ = text;
    edit_ = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, list,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(libraryEditId)), GetModuleHandleW(nullptr), nullptr);
    if (!edit_) {
        editing_ = Editing::none;
        return false;
    }
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(list == notes_ ? fonts_->title : fonts_->body), FALSE);
    SendMessageW(edit_, EM_SETLIMITTEXT, 256, 0);
    SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    if (kind == Editing::draft) SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Notebook name"));
    nameControl(edit_, kind == Editing::note ? L"Note title. Enter keeps it, Esc cancels. Clear it to use the first line." :
                                               L"Notebook name. Enter keeps it, Esc cancels.");
    placeEdit();
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    ListView_RedrawItems(list, row, row);
    if (host_.trace) host_.trace("LibraryEditStart");
    return true;
}

void LibraryView::endEdit(bool commit) {
    if (!edit_) return;
    const auto field = std::exchange(edit_, nullptr);
    const int length = GetWindowTextLengthW(field);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(field, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    const bool focused = GetFocus() == field;
    const auto kind = std::exchange(editing_, Editing::none);
    const auto list = std::exchange(editList_, nullptr);
    const int row = std::exchange(editRow_, -1);
    DestroyWindow(field);
    if (focused && list) SetFocus(list);
    if (kind == Editing::draft) rebuildSidebar();
    else if (list && row >= 0) ListView_RedrawItems(list, row, row);
    if (host_.trace) host_.trace(commit ? "LibraryEditCommit" : "LibraryEditCancel");
    if (!commit) return;
    const auto trimmed = [](std::wstring value) {
        const auto first = value.find_first_not_of(L" \t");
        if (first == std::wstring::npos) return std::wstring{};
        return value.substr(first, value.find_last_not_of(L" \t") - first + 1);
    };
    const auto value = trimmed(text);
    if (kind == Editing::note) {
        if (value != trimmed(original_) && host_.renameNote) host_.renameNote(editId_, toUtf8(value));
    } else if (!value.empty() && value != original_ && host_.renameBook) {
        host_.renameBook(kind == Editing::draft ? 0 : editId_, toUtf8(value));
    }
}

bool LibraryView::editKey(MSG& message) {
    if (message.message != WM_KEYDOWN) return false;
    switch (message.wParam) {
    case VK_RETURN:
    case VK_TAB: endEdit(true); return true;
    case VK_ESCAPE: endEdit(false); return true;
    default:
        // Every other key edits the name: no accelerator may act on the note meanwhile.
        TranslateMessage(&message);
        DispatchMessageW(&message);
        return true;
    }
}

bool LibraryView::renameSelected() {
    const int row = model_->chosen();
    if (row < 0 || row >= static_cast<int>(model_->page.hits.size()) || model_->query.notebook < 0) return false;
    const auto& hit = model_->page.hits[static_cast<std::size_t>(row)];
    return beginEdit(Editing::note, notes_, row, hit.note, fromUtf8(hit.title));
}

bool LibraryView::renameNote(NoteId note) {
    const auto& hits = model_->page.hits;
    if (!window_ || !shownStyle(window_) || model_->query.notebook < 0) return false;
    for (int i = 0; i < static_cast<int>(hits.size()); ++i) {
        if (hits[static_cast<std::size_t>(i)].note != note) continue;
        model_->choose(i);
        ListView_SetItemState(notes_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(notes_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        return beginEdit(Editing::note, notes_, i, note, fromUtf8(hits[static_cast<std::size_t>(i)].title));
    }
    return false;
}

bool LibraryView::renameNotebook() {
    if (mode_ != LibraryMode::full) return false;
    const auto book = model_->query.notebook;
    for (int i = 0; i < static_cast<int>(sides_.size()); ++i) {
        if (sides_[static_cast<std::size_t>(i)].kind != Place::book || sides_[static_cast<std::size_t>(i)].id != book) continue;
        const auto* found = model_->book(book);
        return found && beginEdit(Editing::book, sidebar_, i, book, fromUtf8(found->title));
    }
    return false;
}

bool LibraryView::newBook() {
    if (mode_ != LibraryMode::full || !window_ || !shownStyle(window_)) return false;
    endEdit(true);
    editing_ = Editing::draft;
    rebuildSidebar();
    const int row = static_cast<int>(sides_.size()) - 1;
    editing_ = Editing::none;
    if (!beginEdit(Editing::draft, sidebar_, row, 0, {})) {
        rebuildSidebar();
        return false;
    }
    return true;
}

std::optional<RECT> LibraryView::selectedRow() const {
    if (!window_ || !shownStyle(window_)) return std::nullopt;
    const int row = ListView_GetNextItem(notes_, -1, LVNI_SELECTED);
    RECT area{};
    if (row < 0 || !ListView_GetItemRect(notes_, row, &area, LVIR_BOUNDS)) return std::nullopt;
    RECT client{};
    GetClientRect(notes_, &client);
    if (area.bottom <= 0 || area.top >= client.bottom) return std::nullopt;
    area.left = d(8);
    area.right = std::min<LONG>(client.right, d(8) + d(300));
    MapWindowPoints(notes_, nullptr, reinterpret_cast<POINT*>(&area), 2);
    return area;
}

void LibraryView::settingsShown(bool shown) {
    if (!settings_.handle() || settings_.on() == shown) return;
    settings_.on(shown);
    aside(shown ? settingsCommand : 0);
}

void LibraryView::aside(UINT command) {
    if (!window_ || aside_ == command) return;
    aside_ = command;
    const bool shown = command != 0;
    if (shown) endEdit(true);
    ShowWindow(notes_, shown ? SW_HIDE : SW_SHOWNA);
    ShowWindow(more_.handle(), shown ? SW_HIDE : SW_SHOWNA);
    if (shown && listHasFocus()) SetFocus(sidebar_);
    layout();
    showEmpty();
    rebuildSidebar();
    InvalidateRect(window_, nullptr, FALSE);
}

int LibraryView::sidebarWidth(int clientWidth) const {
    switch (mode(clientWidth)) {
    case LibraryMode::full: return d(fullSide);
    case LibraryMode::rail: return d(railSide);
    default: return 0;
    }
}

int LibraryView::sideAt(POINT screen) const {
    POINT at = screen;
    ScreenToClient(sidebar_, &at);
    RECT client{};
    GetClientRect(sidebar_, &client);
    if (!PtInRect(&client, at)) return -1;
    LVHITTESTINFO test{};
    test.pt = at;
    return ListView_HitTest(sidebar_, &test);
}

void LibraryView::dragOver(POINT screen) {
    int row = sideAt(screen);
    if (row >= 0 && row < static_cast<int>(sides_.size())) {
        const auto& side = sides_[static_cast<std::size_t>(row)];
        if (!(side.kind == Place::book || side.kind == Place::inbox) || side.id == dragFrom_) row = -1;
    } else row = -1;
    SetCursor(LoadCursorW(nullptr, row >= 0 ? IDC_ARROW : IDC_NO));
    if (row == dropRow_) return;
    const int old = std::exchange(dropRow_, row);
    if (old >= 0) ListView_RedrawItems(sidebar_, old, old);
    if (row >= 0) ListView_RedrawItems(sidebar_, row, row);
}

void LibraryView::endDrag(bool drop) {
    if (!dragging_) return;
    dragging_ = false;
    const int row = std::exchange(dropRow_, -1);
    if (GetCapture() == window_) ReleaseCapture();
    if (row >= 0) ListView_RedrawItems(sidebar_, row, row);
    if (drop && row >= 0 && row < static_cast<int>(sides_.size()) && host_.moveNote) {
        host_.moveNote(dragNote_, sides_[static_cast<std::size_t>(row)].id);
        if (host_.trace) host_.trace("LibraryDragDrop");
    }
}
}
