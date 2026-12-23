#include "versions_view.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>
#include <richedit.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Versions";

std::wstring dayName(const SYSTEMTIME& day) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const auto date = [](SYSTEMTIME value) {
        value.wHour = value.wMinute = value.wSecond = value.wMilliseconds = 0;
        FILETIME file{};
        SystemTimeToFileTime(&value, &file);
        return static_cast<long long>((static_cast<unsigned long long>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / 864000000000ULL);
    };
    const auto age = date(now) - date(day);
    if (age == 0) return L"Today";
    if (age == 1) return L"Yesterday";
    wchar_t text[80]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &day, day.wYear == now.wYear ? L"ddd d MMM" : L"ddd d MMM yyyy", text, 80, nullptr);
    return text;
}

std::wstring sizeText(std::int64_t characters, std::int64_t now) {
    const auto change = characters - now;
    if (!change) return L"Same length as now";
    const auto count = change < 0 ? -change : change;
    return std::to_wstring(count) + (count == 1 ? L" character " : L" characters ") + (change < 0 ? L"shorter than now" : L"longer than now");
}

std::wstring summary(const Comparison& c) {
    if (c.same()) return L"No differences from the note now";
    std::wstring text;
    const auto add = [&](const std::wstring& part) { text += (text.empty() ? L"" : L"  \u00B7  ") + part; };
    const auto count = [&](int n, const wchar_t* one, const wchar_t* many) { if (n) add(std::to_wstring(n) + (n == 1 ? one : many)); };
    count(c.edited, L" paragraph edited", L" paragraphs edited");
    count(c.added, L" added since", L" added since");
    count(c.removed, L" removed since", L" removed since");
    count(c.restyled, L" with other formatting", L" with other formatting");
    count(c.coarse, L" long paragraph changed", L" long paragraphs changed");
    if (c.title) add(L"another title");
    if (c.details) add(L"other paper, source or marks");
    return text;
}
}

VersionsView::~VersionsView() {
    for (const auto brush : {back_, cardBrush_}) if (brush) DeleteObject(brush);
}

void VersionsView::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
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
    fonts_->create(GetDpiForWindow(parent));
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, frameClass, L"Version history", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                              parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create Version history");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Version history", ROLE_SYSTEM_PANE, 0);
    const auto child = [&](const wchar_t* kind, DWORD style, int id) {
        const auto made = CreateWindowExW(0, kind, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (!made) throw std::runtime_error("Could not create Version history");
        return made;
    };
    // Tab order follows creation order.
    list_ = child(L"LISTBOX", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWVARIABLE | LBS_HASSTRINGS, versionsListId);
    nameControl(list_, L"Versions, newest first");
    title_ = child(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, versionsTitleId);
    summary_ = child(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, versionsSummaryId);
    text_ = child(MSFTEDIT_CLASS, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL, versionsTextId);
    SendMessageW(text_, EM_EXLIMITTEXT, 0, 2 * editorLimit);
    SetWindowSubclass(text_, textProc, 1, reinterpret_cast<DWORD_PTR>(this));
    restore_.create(window_, versionsRestoreId, ButtonLook::primary, L"Restore this version. The text it replaces is kept as a version.", {},
                    L"Restore this version");
    next_.create(window_, versionsNextId, ButtonLook::secondary, L"Next change, F3", {}, L"Next change");
    next_.badge(L"F3");
    close_.create(window_, versionsCloseId, ButtonLook::secondary, L"Close version history, Escape", {}, L"Done");
    close_.badge(L"Esc");
    for (auto* b : {&restore_, &next_, &close_}) ShowWindow(b->handle(), SW_SHOWNA);
    restyle();
}

void VersionsView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(GetParent(window_)));
    for (const auto brush : {back_, cardBrush_}) if (brush) DeleteObject(brush);
    back_ = CreateSolidBrush((*theme_)[Token::surface]);
    cardBrush_ = CreateSolidBrush(theme_->paper);
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->heading), FALSE);
    SendMessageW(summary_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->meta), FALSE);
    for (std::size_t i = 0; i < rows_.size(); ++i) SendMessageW(list_, LB_SETITEMHEIGHT, i, rowHeight(i));
    themeScrollbars(list_, *theme_);
    themeScrollbars(text_, *theme_);
    project();
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void VersionsView::open(std::vector<RevisionInfo> versions, std::int64_t characters) {
    rows_.clear();
    page_.reset();
    std::wstring day;
    for (const auto& version : versions) {
        Row row{version.id, L"Earlier", fromUtf8(version.created), sizeText(version.characters, characters), false};
        if (const auto local = localTime(version.created)) {
            row.day = dayName(*local);
            wchar_t time[32]{};
            GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &*local, nullptr, time, 32);
            row.time = time;
        }
        row.first = row.day != day;
        day = row.day;
        rows_.push_back(std::move(row));
    }
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    for (const auto& row : rows_)
        SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>((row.day + L" " + row.time + L", " + row.size).c_str()));
    SendMessageW(list_, LB_SETCURSEL, 0, 0);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    choose();
}

void VersionsView::hide() {
    if (!window_) return;
    if (hasFocus()) SetFocus(GetParent(window_));
    ShowWindow(window_, SW_HIDE);
    rows_.clear();
    page_.reset();
    waiting_ = false;
    project();
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    canvas_.release();
    rowCanvas_.release();
}

void VersionsView::place(int x, int y, int width, int height) {
    if (!window_) return;
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    layout();
}

bool VersionsView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && (focus == window_ || IsChild(window_, focus));
}

void VersionsView::focus() { if (window_) SetFocus(list_); }
void VersionsView::copy() { SendMessageW(text_, WM_COPY, 0, 0); }

void VersionsView::choose() {
    const auto at = static_cast<std::size_t>(selected());
    if (at >= rows_.size()) return;
    // The page before stays until the next one is read, so arrowing through the list does not flash.
    waiting_ = true;
    EnableWindow(restore_.handle(), FALSE);
    host_.compare(rows_[at].id);
}

void VersionsView::show(std::optional<VersionPage> page) {
    waiting_ = false;
    page_ = std::move(page);
    project();
    const auto at = static_cast<std::size_t>(selected());
    const auto line = page_ ? summary(page_->comparison) : std::wstring(L"This version could not be read. Close the page and open it again.");
    SetWindowTextW(title_, page_ ? page_->title.empty() ? L"Untitled" : fromUtf8(page_->title).c_str() : L"Version not available");
    SetWindowTextW(summary_, line.c_str());
    EnableWindow(restore_.handle(), page_.has_value());
    EnableWindow(next_.handle(), !stops_.empty());
    if (at < rows_.size()) nameControl(text_, (L"Version of " + rows_[at].day + L" " + rows_[at].time + L". " + line).c_str());
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    // The first change is in view, a little below the top.
    if (!stops_.empty()) {
        const auto row = SendMessageW(text_, EM_EXLINEFROMCHAR, 0, stops_[0]);
        SendMessageW(text_, EM_LINESCROLL, 0, std::max<LRESULT>(0, row - 2) - SendMessageW(text_, EM_GETFIRSTVISIBLELINE, 0, 0));
    }
    if (shownStyle(window_)) announce(window_, line.c_str());
    host_.trace("VersionShown");
}

// Puts the version on the paper it had, with its marks.
void VersionsView::project() {
    projecting_ = true;
    stops_.clear();
    const auto& c = page_ ? page_->comparison : Comparison{};
    // Underlines and strikes mean one thing here, so links are plain, and so are highlights where
    // high contrast would underline them.
    auto spans = c.page.spans;
    std::erase_if(spans, [&](const InlineSpan& span) {
        return span.kind == SpanKind::link || (theme_->contrast() && span.kind == SpanKind::highlight);
    });
    document_.reset(c.page.text, {}, std::move(spans), c.page.styles);
    surface_.resolve(page_ ? page_->look : Appearance{}, *theme_);
    SendMessageW(text_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(surface_.paper));
    const int dpi = static_cast<int>(GetDpiForWindow(text_));
    surface_.zoom = 100;
    SendMessageW(text_, EM_SETZOOM, 100, 100);
    SendMessageW(text_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(MulDiv(8, dpi, 96), MulDiv(12, dpi, 96)));
    surface_.prepare(text_);
    if (!page_) {
        projecting_ = false;
        return;
    }
    SetWindowTextW(text_, editorLines({c.page.text.begin(), c.page.text.end()}).c_str());
    surface_.project(text_, document_, 0, document_.styles().size(), true);
    SendMessageW(text_, WM_SETREDRAW, FALSE, 0);
    const auto format = [&](int start, int end, DWORD mask, DWORD effects, std::optional<COLORREF> color, BYTE line = 0) {
        CHARFORMAT2W value{};
        value.cbSize = sizeof(value);
        value.dwMask = mask | (color ? CFM_COLOR : 0) | (line ? CFM_UNDERLINETYPE : 0);
        value.dwEffects = effects;
        value.crTextColor = color.value_or(0);
        value.bUnderlineType = line;
        SendMessageW(text_, EM_SETSEL, start, end);
        SendMessageW(text_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&value));
    };
    // A done item shows its ticked box, and is not struck through.
    for (std::size_t i = 0; i < document_.styles().size(); ++i)
        if (document_.styles()[i].done) format(document_.start(i), i + 1 < document_.styles().size() ? document_.start(i + 1) : -1, CFM_STRIKEOUT, 0, {});
    int last = -2;
    for (const auto& mark : c.marks) {
        if (mark.kind == Mark::added) format(mark.start, mark.end, CFM_UNDERLINE, CFE_UNDERLINE, (*theme_)[Token::success], CFU_UNDERLINE);
        else if (mark.kind == Mark::removed) format(mark.start, mark.end, CFM_STRIKEOUT, CFE_STRIKEOUT, (*theme_)[Token::danger]);
        else format(mark.start, mark.end, CFM_UNDERLINE, CFE_UNDERLINE, {}, CFU_UNDERLINEDOTTED);
        if (mark.start > last + 1) stops_.push_back(mark.start);
        last = mark.end;
    }
    SendMessageW(text_, EM_SETSEL, 0, 0);
    SendMessageW(text_, EM_SCROLLCARET, 0, 0);
    SendMessageW(text_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(text_, nullptr, TRUE);
    projecting_ = false;
}

// Selects the next change after the selection, going round the ends.
void VersionsView::next(bool backward) {
    if (stops_.empty() || !page_) return;
    CHARRANGE at{};
    SendMessageW(text_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&at));
    std::size_t i{};
    if (backward) {
        i = static_cast<std::size_t>(std::ranges::lower_bound(stops_, static_cast<int>(at.cpMin)) - stops_.begin());
        i = i ? i - 1 : stops_.size() - 1;
    } else {
        // Nothing selected yet: a change right at the start counts as the next one.
        const auto found = at.cpMin == at.cpMax ? std::ranges::lower_bound(stops_, static_cast<int>(at.cpMin)) :
                                                  std::ranges::upper_bound(stops_, static_cast<int>(at.cpMin));
        i = found == stops_.end() ? 0 : static_cast<std::size_t>(found - stops_.begin());
    }
    const auto& marks = page_->comparison.marks;
    auto mark = std::ranges::lower_bound(marks, stops_[i], {}, &MarkedRange::start);
    std::wstring words;
    CHARRANGE range{mark->start, mark->end};
    for (; mark != marks.end() && mark->start <= range.cpMax + 1; ++mark) {
        range.cpMax = mark->end;
        auto text = readEditorRange(text_, mark->start, std::min(mark->end, mark->start + 200));
        words += (words.empty() ? L"" : L". ") + std::wstring(mark->kind == Mark::added ? L"Added: " : mark->kind == Mark::removed ? L"Removed: " :
                                                               L"Changed: ") + text;
    }
    SendMessageW(text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
    SendMessageW(text_, EM_SCROLLCARET, 0, 0);
    announce(window_, (std::to_wstring(i + 1) + L" of " + std::to_wstring(stops_.size()) + L". " + words).c_str());
    host_.trace("VersionChange");
}

void VersionsView::run(int id) {
    const auto at = static_cast<std::size_t>(selected());
    if (id == versionsCloseId) host_.close();
    else if (id == versionsNextId) next(GetKeyState(VK_SHIFT) < 0);
    else if (id == versionsRestoreId && page_ && !waiting_ && at < rows_.size() && host_.restore(rows_[at].id))
        EnableWindow(restore_.handle(), FALSE);
}

bool VersionsView::keyboard(const MSG& message) {
    if (!hasFocus() || message.message != WM_KEYDOWN || GetKeyState(VK_MENU) < 0) return false;
    const auto key = message.wParam;
    if (GetKeyState(VK_CONTROL) < 0) {
        if (GetFocus() != text_ || key != 'A') return false;
        SendMessageW(text_, EM_SETSEL, 0, -1);
        return true;
    }
    if (key == VK_ESCAPE) run(versionsCloseId);
    else if (key == VK_F3) run(versionsNextId);
    else return false;
    return true;
}

void VersionsView::layout() {
    if (!window_) return;
    RECT client{};
    GetClientRect(window_, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    const auto put = [](HWND window, int x, int y, int w, int h) {
        SetWindowPos(window, nullptr, x, y, std::max(0, w), std::max(0, h), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const bool narrow = client.right < d(660), low = client.bottom < d(620);
    const int edge = d(narrow ? 12 : 24), gap = d(narrow ? 8 : 16);
    int y = d(low ? 8 : 20);
    const int closeWidth = close_.preferredWidth(*fonts_);
    put(close_.handle(), client.right - edge - closeWidth, y, closeWidth, d(32));
    heading_ = {edge, y, client.right - edge - closeWidth - d(8), y + d(32)};
    y += d(low ? 40 : 48);
    const int bottom = client.bottom - d(low ? 8 : 20);
    int left = edge;
    if (narrow) {
        // The list goes above the page, about two versions high.
        const int height = std::min(d(130), (bottom - y) / 3);
        put(list_, edge - d(4), y, client.right - 2 * edge + d(8), height);
        y += height + gap;
    } else {
        const int width = d(client.right < d(860) ? 210 : 250);
        put(list_, edge - d(4), y, width, bottom - y);
        left = edge - d(4) + width + gap;
    }
    // The chosen version stays in view, all of it.
    if (const auto at = selected(); at >= 0) {
        RECT row{}, view{};
        GetClientRect(list_, &view);
        SendMessageW(list_, LB_GETITEMRECT, static_cast<WPARAM>(at), reinterpret_cast<LPARAM>(&row));
        if (row.top < 0 || row.bottom > view.bottom) SendMessageW(list_, LB_SETTOPINDEX, static_cast<WPARAM>(at), 0);
    }
    const int right = client.right - edge;
    // The buttons sit under the page, with the key to the marks beside them or above.
    const int restoreWidth = restore_.preferredWidth(*fonts_) + d(8), nextWidth = next_.preferredWidth(*fonts_);
    const int row = bottom - d(34);
    put(restore_.handle(), left, row, restoreWidth, d(34));
    put(next_.handle(), left + restoreWidth + d(8), row, nextWidth, d(34));
    const int after = left + restoreWidth + nextWidth + d(24);
    const bool beside = right - after >= d(300);
    legend_ = beside ? RECT{after, row, right, row + d(34)} : RECT{left, row - d(26), right, row - d(4)};
    card_ = {left, y, right, (beside ? row : row - d(26)) - d(10)};
    const int pad = d(narrow ? 12 : 20);
    put(title_, left + pad, y + d(low ? 8 : 14), right - left - 2 * pad, d(26));
    put(summary_, left + pad, y + d(low ? 34 : 42), right - left - 2 * pad, d(18));
    const int top = y + d(low ? 58 : 70);
    put(text_, left + pad - d(8), top, right - left - 2 * pad + d(16), card_.bottom - top - d(10));
    InvalidateRect(window_, nullptr, FALSE);
}

void VersionsView::paint(Canvas& c) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    c.text(L"Version history", heading_, f.heading, t[Token::ink], line);
    const float r = static_cast<float>(d(12));
    c.fillRound(card_, r, t.paper);
    c.strokeRound(card_, r, t.cardRing, 1.f);
    if (!page_) return;
    // What the marks mean, only those on the page.
    int x = legend_.left;
    const auto key = [&](Mark kind, const wchar_t* label, COLORREF ink) {
        if (std::ranges::find(page_->comparison.marks, kind, &MarkedRange::kind) == page_->comparison.marks.end()) return;
        SIZE size{};
        const auto dc = GetDC(window_);
        const auto old = SelectObject(dc, f.meta);
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &size);
        SelectObject(dc, old);
        ReleaseDC(window_, dc);
        if (x + size.cx > legend_.right) return;
        c.text(label, {x, legend_.top, x + size.cx + d(2), legend_.bottom}, f.meta, ink, line);
        const int middle = (legend_.top + legend_.bottom) / 2, y = kind == Mark::removed ? middle + d(1) : middle + size.cy / 2 - d(1);
        if (kind == Mark::other) for (int dot = x; dot < x + size.cx; dot += d(4)) c.fillRound({dot, y, dot + d(2), y + d(1)}, 0.f, ink);
        else c.fillRound({x, y, x + size.cx, y + std::max(1, d(1))}, 0.f, ink);
        x += size.cx + d(16);
    };
    key(Mark::added, L"Added since", t[Token::success]);
    key(Mark::removed, L"Removed since", t[Token::danger]);
    key(Mark::other, L"Changed otherwise", t[Token::inkSecondary]);
}

void VersionsView::drawRow(const DRAWITEMSTRUCT& item) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    const auto i = static_cast<std::size_t>(item.itemID);
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (item.itemID == static_cast<UINT>(-1) || i >= rows_.size() || !rowCanvas_.begin({all.right, all.bottom}, t[Token::surface])) return;
    auto& c = rowCanvas_;
    constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const auto& entry = rows_[i];
    int top = 0;
    if (entry.first) {
        top = d(28);
        c.text(capitals(entry.day), {d(14), d(8), all.right - d(8), top}, f.caps, t[Token::inkSecondary], line);
    }
    const bool on = (item.itemState & ODS_SELECTED) != 0;
    const RECT row{d(4), top + d(1), all.right - d(4), all.bottom - d(1)};
    const float r = static_cast<float>(d(8));
    if (on) c.fillRound(row, r, t.selected);
    const auto ink = on ? t.selectedInk : t[Token::ink];
    const auto secondary = on && t.contrast() ? t.selectedInk : t[Token::inkSecondary];
    c.text(entry.time, {d(14), top + d(6), all.right - d(10), top + d(26)}, on ? f.strong : f.body, ink, line);
    c.text(entry.size, {d(14), top + d(26), all.right - d(10), top + d(44)}, f.meta, secondary, line);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT))
        c.focusRing(row, r, t.contrast() ? t[Token::ink] : t[Token::accent], f.dpi);
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
}

LRESULT VersionsView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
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
        SetBkColor(dc, t.paper);
        SetTextColor(dc, t[reinterpret_cast<HWND>(lParam) == summary_ ? Token::inkSecondary : Token::ink]);
        return reinterpret_cast<LRESULT>(cardBrush_);
    }
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(back_);
    case WM_MEASUREITEM: {
        auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        item.itemHeight = static_cast<UINT>(rowHeight(item.itemID));
        return TRUE;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item.hwndItem == list_) drawRow(item);
        else for (auto* b : {&close_, &restore_, &next_}) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == versionsListId) {
            if (HIWORD(wParam) == LBN_SELCHANGE) choose();
        } else if (HIWORD(wParam) == BN_CLICKED && lParam) run(LOWORD(wParam));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK VersionsView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<VersionsView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        return 0;
    }
}

LRESULT CALLBACK VersionsView::textProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& self = *reinterpret_cast<VersionsView*>(data);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, textProc, 1);
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    // The paper's rules and the checklist boxes, as on the note's own page.
    if (message == WM_PAINT && self.page_ && !self.projecting_) self.surface_.draw(window, self.document_);
    if ((message == WM_VSCROLL || message == WM_MOUSEWHEEL) && self.page_) InvalidateRect(window, nullptr, FALSE);
    return result;
}
}
