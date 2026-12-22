#include "sort_view.h"
#include "surface.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.SortInbox";

HFONT face(const wchar_t* name, int pixels, int weight) {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
}
std::wstring named(const std::string& title) { return title.empty() ? std::wstring(L"Untitled") : fromUtf8(title); }
}

SortView::~SortView() {
    for (const auto font : {large_, writing_}) if (font) DeleteObject(font);
    for (const auto brush : {surface_, cardBrush_}) if (brush) DeleteObject(brush);
}

void SortView::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
    if (window_) return;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    const auto instance = GetModuleHandleW(nullptr);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = instance;
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = frameClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, frameClass, L"Sort Inbox", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                              parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create Sort Inbox");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Sort Inbox", ROLE_SYSTEM_PANE, 0);
    const auto child = [&](const wchar_t* kind, DWORD style, int id) {
        const auto made = CreateWindowExW(0, kind, L"", WS_CHILD | style, 0, 0, 0, 0, window_,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (!made) throw std::runtime_error("Could not create Sort Inbox");
        return made;
    };
    // Tab order follows creation order.
    title_ = child(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, sortTitleId);
    detail_ = child(L"STATIC", SS_NOPREFIX | SS_EDITCONTROL, sortDetailId);
    text_ = child(L"EDIT", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, sortTextId);
    SendMessageW(text_, EM_SETLIMITTEXT, editorLimit, 0);
    SetWindowSubclass(text_, textProc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (std::size_t i = 0; i < sortTiles; ++i)
        buttons_[i].create(window_, static_cast<UINT>(sortTileBase + i), ButtonLook::tile, L"");
    pin_.create(window_, sortPinId, ButtonLook::secondary, L"Pin it, key P", {}, L"Pin it");
    pin_.badge(L"P");
    trash_.create(window_, sortTrashId, ButtonLook::secondary, L"Move to Trash, Delete", {}, L"Move to Trash");
    trash_.badge(L"Del");
    skip_.create(window_, sortSkipId, ButtonLook::secondary, L"Skip for now, Right arrow", {}, L"Skip for now");
    skip_.badge(L"\u2192");
    again_.create(window_, sortAgainId, ButtonLook::primary, L"Go through the skipped notes", {}, L"Go through them again");
    undo_.create(window_, sortUndoId, ButtonLook::secondary, L"Undo last, Ctrl+Z", {}, L"Undo last");
    undo_.badge(L"Ctrl Z");
    close_.create(window_, sortCloseId, ButtonLook::secondary, L"Done sorting, Escape", {}, L"Done");
    close_.badge(L"Esc");
    restyle();
}

void SortView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(GetParent(window_)));
    for (const auto brush : {surface_, cardBrush_}) if (brush) DeleteObject(brush);
    surface_ = CreateSolidBrush((*theme_)[Token::surface]);
    paper_ = theme_->paper;
    cardBrush_ = CreateSolidBrush(paper_);
    SendMessageW(detail_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    themeScrollbars(text_, *theme_);
    showCard();
    tiles();
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void SortView::show(bool shown) {
    if (!window_) return;
    if (shown) {
        SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        return;
    }
    if (hasFocus()) SetFocus(GetParent(window_));
    ShowWindow(window_, SW_HIDE);
    SetWindowTextW(text_, L"");
    queue_ = {};
    filed_.clear();
    history_.clear();
    card_ = {};
    message_.clear();
    busy_ = false;
    finished_ = true;
    canvas_.release();
}

void SortView::place(int x, int y, int width, int height) {
    if (!window_) return;
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    layout();
}

bool SortView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && (focus == window_ || IsChild(window_, focus));
}

void SortView::focus() {
    if (!window_) return;
    SetFocus(!finished_ ? text_ : left() ? again_.handle() : close_.handle());
}

std::size_t SortView::left() const { return static_cast<std::size_t>(std::ranges::count(filed_, char{0})); }

void SortView::start() {
    queue_ = host_.queue();
    filed_.assign(queue_.notes.size(), 0);
    history_.clear();
    message_.clear();
    busy_ = false;
    open(0);
}

void SortView::open(std::size_t index) {
    const bool focused = hasFocus();
    for (at_ = index; at_ < queue_.notes.size(); ++at_) {
        if (filed_[at_]) continue;
        try {
            card_ = host_.card(queue_.notes[at_].note);
        } catch (...) {
            return host_.broken();
        }
        if (card_.found) break;
        filed_[at_] = 1;  // It left Inbox some other way.
    }
    suggested_ = 0;
    finished_ = at_ >= queue_.notes.size();
    if (finished_) return finish();
    next_.clear();
    std::size_t more{};
    for (std::size_t i = at_ + 1, shown = 0; i < queue_.notes.size(); ++i) {
        if (filed_[i]) continue;
        if (shown++ < 2) next_ += (next_.empty() ? L"" : L"  \u00B7  ") + named(queue_.notes[i].title);
        else ++more;
    }
    if (more) next_ += L"  \u00B7  " + std::to_wstring(more) + L" more";
    showCard();
    tiles();
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (focused) focus();
    say((std::to_wstring(at_ + 1) + L" of " + std::to_wstring(queue_.notes.size()) + L", " + named(card_.title) +
         (card_.pinned ? L", pinned" : L"")).c_str());
    host_.trace("SortCard");
    host_.suggest(queue_.notes[at_].note);
}

void SortView::finish() {
    const bool focused = hasFocus();
    const auto skipped = left();
    card_ = {};
    SetWindowTextW(text_, L"");
    const std::wstring headline = skipped ? L"That was the last note" : L"Inbox is empty";
    const auto detail = skipped ? std::to_wstring(skipped) + (skipped == 1 ? L" note is still in Inbox." : L" notes are still in Inbox.") :
        std::wstring(L"Quick Notes arrive here. Sort them again when a few have gathered.");
    SetWindowTextW(title_, headline.c_str());
    SetWindowTextW(detail_, detail.c_str());
    again_.label(skipped == 1 ? L"Go through it again" : L"Go through them again");
    showCard();
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (focused) focus();
    say((headline + L". " + detail).c_str());
    host_.trace("SortFinished");
}

void SortView::say(const wchar_t* text) {
    if (shownStyle(window_)) announce(window_, text);
}

// The note in its own face and ink.
void SortView::showCard() {
    for (const auto font : {large_, writing_}) if (font) DeleteObject(font);
    Surface look;
    look.resolve(card_.look, *theme_);
    const auto kind = look.substituted ? Face::reading : card_.look.face;
    writing_ = face(look.body.c_str(), d(kind == Face::mono ? 15 : kind == Face::reading ? 17 : 20), FW_NORMAL);
    LOGFONTW base{};
    GetObjectW(fonts_->strong, sizeof(base), &base);
    large_ = finished_ ? face(base.lfFaceName, d(21), FW_SEMIBOLD) : face(look.body.c_str(), d(kind == Face::personal ? 29 : 25), FW_SEMIBOLD);
    ink_ = finished_ ? (*theme_)[Token::ink] : look.ink;
    rule_ = look.rule;
    ruled_ = card_.look.ruled && !theme_->contrast();
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(large_), FALSE);
    SendMessageW(text_, WM_SETFONT, reinterpret_cast<WPARAM>(writing_), FALSE);
    // A new font brings margins of its own; the text lines up with the title.
    SendMessageW(text_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    const auto dc = GetDC(text_);
    const auto old = SelectObject(dc, writing_);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(text_, dc);
    line_ = std::max<int>(1, metrics.tmHeight);
    if (finished_) return;
    const auto title = named(card_.title);
    SetWindowTextW(title_, title.c_str());
    nameControl(text_, title.c_str());
    auto text = windowsLines(std::wstring(card_.text.begin(), card_.text.end()));
    if (card_.more) text += L"\r\n\u2026";
    SetWindowTextW(text_, text.c_str());
    SendMessageW(text_, EM_SETSEL, 0, 0);
    pin_.label(card_.pinned ? L"Unpin" : L"Pin it");
    SetWindowTextW(pin_.handle(), card_.pinned ? L"Unpin, key P" : L"Pin it, key P");
}

void SortView::tiles() {
    choices_.clear();
    if (finished_) return;
    std::size_t books{};
    bool near9{};
    for (const auto& book : queue_.books) {
        if (book.id <= 1 || books++ >= 9) continue;
        choices_.push_back({Tile::book, book.id, static_cast<wchar_t>(L'0' + books)});
        near9 = near9 || book.id == suggested_;
    }
    if (suggested_ && !near9) choices_.push_back({Tile::book, suggested_, L'0'});
    choices_.push_back({Tile::create, 0, L'N'});
    if (books > 9) choices_.push_back({Tile::other, 0, L'M'});
    for (std::size_t i = 0; i < choices_.size(); ++i) {
        const auto& choice = choices_[i];
        auto& button = buttons_[i];
        std::wstring label = choice.kind == Tile::create ? L"New notebook\u2026" : L"Other notebook\u2026";
        std::optional<COLORREF> cover;
        if (choice.kind == Tile::book) {
            const auto book = std::ranges::find(queue_.books, choice.book, &Notebook::id);
            if (book == queue_.books.end()) continue;
            label = fromUtf8(book->title);
            const auto ink = static_cast<std::size_t>(book->defaults.ink);
            cover = ink > 0 && ink < theme_->inks.size() ? theme_->inks[ink] : (*theme_)[Token::inkSecondary];
        }
        const bool best = choice.book && choice.book == suggested_;
        button.label(label);
        button.hint(best ? L"suggested \u00B7 similar notes" : L"");
        button.badge(std::wstring(1, choice.key));
        button.swatch(cover);
        button.on(best);
        SetWindowTextW(button.handle(), ((choice.kind == Tile::book ? L"Move to " : L"") + label + L", key " + choice.key +
                                         (best ? L", suggested" : L"")).c_str());
    }
}

void SortView::suggested(NoteId note, NoteId book) {
    if (finished_ || at_ >= queue_.notes.size() || queue_.notes[at_].note != note || book == suggested_) return;
    if (std::ranges::find(queue_.books, book, &Notebook::id) == queue_.books.end()) return;
    suggested_ = book;
    tiles();
    layout();
    for (const auto& choice : choices_) if (choice.book == book)
        say((L"Suggested: " + fromUtf8(std::ranges::find(queue_.books, book, &Notebook::id)->title) + L", key " + choice.key).c_str());
    host_.trace("SortSuggested");
}

void SortView::begin(Step step, bool started, bool undoing) {
    if (!started) return;
    message_.clear();
    busy_ = true;
    undoing_ = undoing;
    if (!undoing) working_ = {step, at_, card_.pinned};
}

void SortView::moveTo(NoteId book) {
    if (busy_ || finished_ || book <= 1) return;
    LibraryChange change{Mutation::move, book};
    begin(Step::move, host_.organize(queue_.notes[at_].note, change));
}

void SortView::done() {
    if (!std::exchange(busy_, false)) return;
    const auto entry = working_;
    if (std::exchange(undoing_, false)) {
        history_.pop_back();
        filed_[entry.index] = 0;
        host_.trace("SortUndone");
        return open(entry.index);
    }
    history_.push_back(entry);
    host_.trace("SortDone");
    if (entry.step == Step::pin) {
        card_.pinned = !entry.pinned;
        pin_.label(card_.pinned ? L"Unpin" : L"Pin it");
        SetWindowTextW(pin_.handle(), card_.pinned ? L"Unpin, key P" : L"Pin it, key P");
        say(card_.pinned ? L"Pinned" : L"Unpinned");
        layout();
        return;
    }
    filed_[entry.index] = 1;
    // A notebook made for this note is new here too.
    try {
        queue_.books = host_.queue().books;
    } catch (...) {
        // The tiles stay as they were; reading the next note says what is wrong.
    }
    open(entry.index + 1);
}

void SortView::failed(const wchar_t* reason) {
    if (!std::exchange(busy_, false)) return;
    undoing_ = false;
    message_ = reason;
    if (shownStyle(window_)) announce(window_, reason, Urgency::important);
    layout();
}

void SortView::undo() {
    if (busy_ || history_.empty()) return;
    const auto entry = history_.back();
    const auto& item = queue_.notes[entry.index];
    working_ = entry;
    switch (entry.step) {
    case Step::skip:
        history_.pop_back();
        message_.clear();
        open(entry.index);
        return;
    case Step::move: {
        LibraryChange change{Mutation::move, 1};
        change.position = item.position;
        begin(entry.step, host_.organize(item.note, change), true);
        return;
    }
    case Step::trash: begin(entry.step, host_.trash(item.note, false), true); return;
    case Step::pin:
        begin(entry.step, host_.organize(item.note, {entry.pinned ? Mutation::pin : Mutation::unpin, 1}), true);
        return;
    }
}

void SortView::run(int id) {
    if (id == sortCloseId) return host_.close();
    if (busy_) return;
    if (id == sortUndoId) return undo();
    if (id == sortAgainId) {
        if (finished_ && left()) {
            try {
                start();
            } catch (...) {
                return host_.broken();
            }
            focus();
        }
        return;
    }
    if (finished_) return;
    const auto note = queue_.notes[at_].note;
    if (id == sortPinId) begin(Step::pin, host_.organize(note, {card_.pinned ? Mutation::unpin : Mutation::pin, 1}));
    else if (id == sortTrashId) begin(Step::trash, host_.trash(note, true));
    else if (id == sortSkipId) {
        history_.push_back({Step::skip, at_, false});
        message_.clear();
        open(at_ + 1);
    } else if (id >= sortTileBase && id < sortTileBase + static_cast<int>(choices_.size())) {
        const auto choice = choices_[static_cast<std::size_t>(id - sortTileBase)];
        if (choice.kind == Tile::book) moveTo(choice.book);
        else if (choice.kind == Tile::create) begin(Step::move, host_.newBook(note));
        else moveTo(host_.pickBook(queue_.books));
    }
}

void SortView::pressKey(wchar_t key) {
    for (std::size_t i = 0; i < choices_.size(); ++i) if (choices_[i].key == key) return run(sortTileBase + static_cast<int>(i));
}

bool SortView::keyboard(const MSG& message) {
    if (!hasFocus() || message.message != WM_KEYDOWN || GetKeyState(VK_MENU) < 0) return false;
    // A held key files one note, not the rest of Inbox.
    const bool repeated = (message.lParam & (1 << 30)) != 0;
    const auto key = message.wParam;
    if (GetKeyState(VK_CONTROL) < 0) {
        if (key != 'Z' || GetKeyState(VK_SHIFT) < 0) return false;
        if (!repeated) run(sortUndoId);
        return true;
    }
    if (GetKeyState(VK_SHIFT) < 0) return false;
    int id{};
    if (key == VK_ESCAPE) id = sortCloseId;
    else if (key == 'P') id = sortPinId;
    else if (key == VK_DELETE) id = sortTrashId;
    else if (key == VK_RIGHT) id = sortSkipId;
    if (id) {
        if (!repeated) run(id);
        return true;
    }
    const wchar_t choice = key >= '0' && key <= '9' ? static_cast<wchar_t>(key) :
        key >= VK_NUMPAD0 && key <= VK_NUMPAD9 ? static_cast<wchar_t>(L'0' + (key - VK_NUMPAD0)) :
        key == 'N' || key == 'M' ? static_cast<wchar_t>(key) : L'\0';
    if (!choice) return false;
    if (!repeated) pressKey(choice);
    return true;
}

void SortView::layout() {
    if (!window_) return;
    RECT client{};
    GetClientRect(window_, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    const bool compact = client.bottom < d(620);
    const int width = std::min<int>(d(680), client.right - 2 * d(client.right < d(460) ? 12 : 28));
    const int left = (client.right - width) / 2, right = left + width;
    const auto put = [](HWND window, bool show, int x, int y, int w, int h) {
        if (show) SetWindowPos(window, nullptr, x, y, std::max(0, w), std::max(0, h), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else ShowWindow(window, SW_HIDE);
    };
    int y = d(compact ? 8 : 24);
    const int closeWidth = close_.preferredWidth(*fonts_);
    put(close_.handle(), true, right - closeWidth, y, closeWidth, d(32));
    heading_ = {left, y, left + d(92), y + d(32)};
    count_ = {heading_.right + d(8), y, heading_.right + d(92), y + d(32)};
    progress_ = {count_.right + d(8), y + d(13), right - closeWidth - d(14), y + d(19)};
    y += d(compact ? 40 : 52);
    const int pad = d(compact ? 14 : 24), inner = width - 2 * pad;
    meta_ = caption_ = nextArea_ = {};
    if (finished_) {
        put(title_, true, left + pad, y + pad, inner, d(30));
        put(detail_, true, left + pad, y + pad + d(38), inner, d(40));
        const int row = y + pad + d(38) + d(48);
        int x = left + pad;
        const bool more = this->left() > 0;
        const int againWidth = again_.preferredWidth(*fonts_) + d(12);
        put(again_.handle(), more, x, row, againWidth, d(36));
        if (more) x += againWidth + d(8);
        put(undo_.handle(), !history_.empty(), x, row, undo_.preferredWidth(*fonts_), d(36));
        cardArea_ = {left, y, right, row + d(36) + pad};
        if (!message_.empty()) nextArea_ = {left, cardArea_.bottom + d(8), right, cardArea_.bottom + d(30)};
        for (auto* b : {&pin_, &trash_, &skip_}) ShowWindow(b->handle(), SW_HIDE);
        for (auto& b : buttons_) ShowWindow(b.handle(), SW_HIDE);
        ShowWindow(text_, SW_HIDE);
        InvalidateRect(window_, nullptr, FALSE);
        return;
    }
    ShowWindow(detail_, SW_HIDE);
    ShowWindow(again_.handle(), SW_HIDE);
    // From the bottom up: what is next, the actions and the notebooks. The card gets the rest.
    const int columns = width >= d(520) ? 3 : 2, gap = d(compact ? 6 : 10);
    const int rows = (static_cast<int>(choices_.size()) + columns - 1) / columns;
    const int nextHeight = compact ? 0 : d(34);
    int chipRows = 1, x = 0;
    for (auto* b : {&pin_, &trash_, &skip_, &undo_}) {
        const int w = b->preferredWidth(*fonts_);
        if (x && x + w > width) {
            ++chipRows;
            x = 0;
        }
        x += w + d(8);
    }
    const int chip = d(compact ? 30 : 34);
    const auto below = [&](int tile) {
        return d(compact ? 24 : 42) + rows * (tile + gap) + d(4) + chipRows * (chip + d(6)) + nextHeight + d(8);
    };
    const int tile = client.bottom - y - below(d(56)) >= d(170) ? d(56) : d(40);
    const int room = std::max<int>(d(96), client.bottom - y - below(tile));
    const int top = y;
    y += d(compact ? 8 : 16);
    meta_ = {left + pad, y, right - pad, y + d(18)};
    y += d(22);
    TEXTMETRICW metrics{};
    const auto dc = GetDC(title_);
    const auto old = SelectObject(dc, large_);
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(title_, dc);
    put(title_, true, left + pad, y, inner, metrics.tmHeight + d(2));
    y += metrics.tmHeight + d(compact ? 4 : 10);
    const int foot = d(compact ? 8 : 16);
    const int most = std::max(line_, top + room - y - foot);
    ShowScrollBar(text_, SB_VERT, FALSE);
    put(text_, true, left + pad, y, inner, most);
    const int lines = static_cast<int>(SendMessageW(text_, EM_GETLINECOUNT, 0, 0));
    const int needed = std::max(lines, 3) * line_ + 2;
    if (needed < most) put(text_, true, left + pad, y, inner, needed);
    else ShowScrollBar(text_, SB_VERT, lines * line_ > most);
    y += std::min(needed, most) + foot;
    cardArea_ = {left, top, right, y};
    y += d(compact ? 4 : 18);
    caption_ = {left, y, right, y + d(18)};
    y += d(compact ? 20 : 24);
    const int each = (width - (columns - 1) * gap) / columns;
    for (std::size_t i = 0; i < sortTiles; ++i) {
        const int column = static_cast<int>(i) % columns, row = static_cast<int>(i) / columns;
        put(buttons_[i].handle(), i < choices_.size(), left + column * (each + gap), y + row * (tile + gap), each, tile);
    }
    y += rows * (tile + gap) + d(4);
    x = left;
    EnableWindow(undo_.handle(), !history_.empty());
    for (auto* b : {&pin_, &trash_, &skip_, &undo_}) {
        const int w = b->preferredWidth(*fonts_);
        if (x > left && x + w > right) {
            x = left;
            y += chip + d(6);
        }
        put(b->handle(), true, x, y, w, chip);
        x += w + d(8);
    }
    y += chip + d(8);
    // An error always has a line; what is next only when there is room.
    if (nextHeight || !message_.empty()) nextArea_ = {left, y, right, y + d(22)};
    InvalidateRect(window_, nullptr, FALSE);
}

void SortView::paint(Canvas& c) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    c.text(L"Sort Inbox", heading_, f.heading, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
    const auto total = static_cast<int>(queue_.notes.size());
    const int past = std::min(static_cast<int>(at_), total);
    if (total) c.text(std::to_wstring(std::min(past + 1, total)) + L" of " + std::to_wstring(total), count_, f.meta, t[Token::inkSecondary],
                      DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    if (progress_.right > progress_.left + d(20)) {
        const float round = static_cast<float>(d(3));
        c.fillRound(progress_, round, segmentTrack(t));
        if (total && past) {
            auto filled = progress_;
            filled.right = filled.left + std::max<LONG>(d(6), MulDiv(progress_.right - progress_.left, past, total));
            c.fillRound(filled, round, t.contrast() ? t.selected : t[Token::accent]);
        }
    }
    const float r = static_cast<float>(d(12));
    c.fillRound(cardArea_, r, paper_);
    c.strokeRound(cardArea_, r, t.cardRing, 1.f);
    constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    if (!finished_) {
        auto meta = friendlyDate(card_.edited);
        if (card_.pinned) meta = L"Pinned" + (meta.empty() ? L"" : L" \u00B7 " + meta);
        if (!card_.source.empty()) meta += (meta.empty() ? L"" : L" \u00B7 ") + fromUtf8(card_.source);
        c.text(meta, meta_, f.meta, t[Token::inkSecondary], line);
        c.text(L"MOVE TO", caption_, f.caps, t[Token::inkSecondary], line);
    }
    if (!nextArea_.bottom) return;
    if (!message_.empty()) c.text(message_, nextArea_, f.strong, t[Token::danger], line);
    else if (!next_.empty()) {
        c.text(L"Up next", {nextArea_.left, nextArea_.top, nextArea_.left + d(56), nextArea_.bottom}, f.strong, t[Token::inkSecondary], line);
        c.text(next_, {nextArea_.left + d(62), nextArea_.top, nextArea_.right, nextArea_.bottom}, f.meta, t[Token::inkSecondary], line);
    }
}

LRESULT SortView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const auto& t = *theme_;
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT area{};
        const auto dc = BeginPaint(window_, &area);
        canvas_.paint(window_, dc, t[Token::surface], [this](Canvas& c) { paint(c); });
        EndPaint(window_, &area);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, paper_);
        SetTextColor(dc, reinterpret_cast<HWND>(lParam) == detail_ ? t[Token::inkSecondary] : ink_);
        return reinterpret_cast<LRESULT>(cardBrush_);
    }
    case WM_CTLCOLORBTN: {
        const auto control = reinterpret_cast<HWND>(lParam);
        const bool inside = finished_ && (control == again_.handle() || control == undo_.handle());
        return reinterpret_cast<LRESULT>(inside ? cardBrush_ : surface_);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (auto& b : buttons_) if (b.draw(item, t, *fonts_)) return TRUE;
        for (auto* b : {&close_, &pin_, &trash_, &skip_, &undo_, &again_}) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && lParam) run(LOWORD(wParam));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK SortView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SortView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

LRESULT CALLBACK SortView::textProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    const auto& self = *reinterpret_cast<const SortView*>(data);
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, textProc, 1);
    if (message == WM_PAINT && self.ruled_) {
        // Notebook rules under each row; the control scrolls by whole rows, so they stay in step.
        RECT client{};
        GetClientRect(window, &client);
        const auto dc = GetDC(window);
        SetDCBrushColor(dc, self.rule_);
        for (int y = self.line_; y <= client.bottom; y += self.line_) {
            const RECT rule{0, y - 1, client.right, y};
            FillRect(dc, &rule, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        ReleaseDC(window, dc);
    }
    return result;
}
}
