#include "links_view.h"
#include "text.h"
#include "uia.h"

#include <dwmapi.h>
#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t stripClass[] = L"Paperly.Backlinks";
constexpr int rowHeight = 34, padding = 4;
constexpr DWORD cornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11.
constexpr UINT restId = 100;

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

std::wstring bookName(const Hit& hit) { return hit.notebook == 1 ? std::wstring(L"Inbox") : fromUtf8(hit.book); }

std::wstring withoutMnemonics(std::wstring text) {
    for (std::size_t i = 0; (i = text.find(L'&', i)) != std::wstring::npos; i += 2) text.insert(i, 1, L'&');
    return text;
}
}

std::wstring shownTitle(const std::string& title) {
    auto text = fromUtf8(title);
    std::ranges::replace_if(text, [](wchar_t c) { return c < L' '; }, L' ');
    return text.empty() ? L"Untitled" : text;
}

// ---- The [[ menu ---------------------------------------------------------------------------
LinkMenu::~LinkMenu() {
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
}

int LinkMenu::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(owner_)); }

void LinkMenu::create(HWND owner, const Theme& theme, ChromeFonts& fonts, std::function<void()> choose, const Kind& kind) {
    owner_ = owner;
    kind_ = kind;
    theme_ = &theme;
    fonts_ = &fonts;
    choose_ = std::move(choose);
    registerClass(kind_.className, proc, CS_DROPSHADOW);  // Once per kind.
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kind_.className, kind_.name, WS_POPUP,
                              0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the link menu");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    const DWORD round = 3;  // DWMWCP_ROUNDSMALL
    DwmSetWindowAttribute(window_, cornerPreference, &round, sizeof(round));
    describeControl(window_, kind_.name, ROLE_SYSTEM_LIST, 0);
}

void LinkMenu::restyle() {
    if (!window_) return;
    canvas_.release();
    if (visible_ && loaded_) resize();
    InvalidateRect(window_, nullptr, FALSE);
}

void LinkMenu::resize() {
    int width = d(kind_.width);
    const int height = static_cast<int>(std::max<std::size_t>(rows_.size(), 1)) * d(rowHeight) + 2 * d(padding);
    if (centred_) {
        RECT owner{};
        GetWindowRect(owner_, &owner);
        width = std::min<int>(width, owner.right - owner.left - d(32));
        SetWindowPos(window_, HWND_TOP, (owner.left + owner.right - width) / 2,
                     std::max<int>(owner.top, (owner.top + owner.bottom - height) / 2), width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }
    int x = top_.x - d(10), y = bottom_ + d(4);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(top_, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const auto& work = monitor.rcWork;
        // Room for a full list, so that it does not change sides while typing filters it.
        const int full = static_cast<int>(linkRows) * d(rowHeight) + 2 * d(padding);
        if (y + full > work.bottom && top_.y - full - d(4) >= work.top) y = top_.y - height - d(4);
        x = std::clamp(x, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - width));
    }
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void LinkMenu::open(POINT top, int bottom) {
    if (!window_) return;
    top_ = top;
    bottom_ = bottom;
    rows_.clear();
    selected_ = 0;
    loaded_ = false;
    visible_ = true;
    SetWindowTextW(window_, kind_.name);
}

void LinkMenu::openCentred(std::vector<Hit> hits, std::size_t selected) {
    if (!window_ || hits.empty()) return;
    if (hits.size() > linkRows) hits.resize(linkRows);
    rows_ = std::move(hits);
    selected_ = std::min(selected, rows_.size() - 1);
    visible_ = loaded_ = centred_ = true;
    SetWindowTextW(window_, kind_.name);
    resize();
    InvalidateRect(window_, nullptr, FALSE);
    announceRow();
}

void LinkMenu::rows(std::vector<Hit> hits) {
    if (!visible_) return;
    if (hits.size() > linkRows) hits.resize(linkRows);
    const auto* previous = chosen();
    const auto kept = std::ranges::find(hits, previous ? previous->note : 0, &Hit::note);
    const bool same = loaded_ && kept != hits.end();
    selected_ = same ? static_cast<std::size_t>(kept - hits.begin()) : 0;
    rows_ = std::move(hits);
    loaded_ = true;
    resize();
    InvalidateRect(window_, nullptr, FALSE);
    announceRow();
}

void LinkMenu::move(int delta) {
    if (!visible_ || rows_.empty()) return;
    const int count = static_cast<int>(rows_.size());
    selected_ = static_cast<std::size_t>(((static_cast<int>(selected_) + delta) % count + count) % count);
    InvalidateRect(window_, nullptr, FALSE);
    announceRow();
}

void LinkMenu::select(std::size_t row) {
    if (row < rows_.size()) selected_ = row;
}

const Hit* LinkMenu::chosen() const { return visible_ && selected_ < rows_.size() ? &rows_[selected_] : nullptr; }

void LinkMenu::close() {
    if (!visible_) return;
    visible_ = loaded_ = false;
    rows_.clear();
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

void LinkMenu::announceRow() {
    const auto* row = chosen();
    const auto text = !row ? std::wstring(L"No matching notes") : shownTitle(row->title) + L", " + bookName(*row) + L", " +
                      std::to_wstring(selected_ + 1) + L" of " + std::to_wstring(rows_.size());
    wchar_t old[512]{};
    GetWindowTextW(window_, old, 512);
    if (text.compare(0, 511, old) == 0) return;
    SetWindowTextW(window_, text.c_str());
    announce(window_, text.c_str());
}

int LinkMenu::rowAt(int y) const {
    const int row = (y - d(padding)) / d(rowHeight);
    return y < d(padding) || row >= static_cast<int>(rows_.size()) ? -1 : row;
}

LRESULT LinkMenu::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE:
        if (const int row = rowAt(GET_Y_LPARAM(lParam)); row >= 0 && static_cast<std::size_t>(row) != selected_) {
            selected_ = static_cast<std::size_t>(row);
            InvalidateRect(window_, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (const int row = rowAt(GET_Y_LPARAM(lParam)); row >= 0 && choose_) {
            selected_ = static_cast<std::size_t>(row);
            choose_();
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t.card, [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            c.strokeRound(client, 0.f, t.cardRing, 1.f);
            constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
            if (rows_.empty()) {
                c.text(L"No matching notes", {d(16), 0, client.right - d(8), client.bottom}, fonts_->body,
                       t[Token::inkSecondary], line);
                return;
            }
            const int book = d(110);
            for (std::size_t i = 0; i < rows_.size(); ++i) {
                const int top = d(padding) + static_cast<int>(i) * d(rowHeight);
                const RECT row{d(padding), top, client.right - d(padding), top + d(rowHeight)};
                COLORREF ink = t[Token::ink], secondary = t[Token::inkSecondary];
                if (i == selected_) {
                    c.fillRound(row, static_cast<float>(d(6)), t.selected);
                    if (t.contrast()) ink = secondary = t.selectedInk;
                }
                c.text(shownTitle(rows_[i].title), {row.left + d(12), row.top, row.right - book - d(18), row.bottom},
                       fonts_->body, ink, line);
                c.text(bookName(rows_[i]), {row.right - book - d(10), row.top, row.right - d(10), row.bottom},
                       fonts_->meta, secondary, line | DT_RIGHT);
            }
        });
        EndPaint(window_, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK LinkMenu::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<LinkMenu*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}

// ---- Linked from ---------------------------------------------------------------------------
Backlinks::~Backlinks() { if (brush_) DeleteObject(brush_); }

void Backlinks::create(HWND parent, const Theme& theme, ChromeFonts& fonts, std::function<void(NoteId)> open) {
    if (window_) return;
    theme_ = &theme;
    fonts_ = &fonts;
    open_ = std::move(open);
    static const bool registered = (registerClass(stripClass, proc, 0), true);
    (void)registered;
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, stripClass, L"Linked from", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the Linked from strip");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Linked from", ROLE_SYSTEM_PANE, 0);
    for (std::size_t i = 0; i < most; ++i)
        buttons_[i].create(window_, static_cast<UINT>(i + 1), ButtonLook::quiet, L"", {}, L"");
    rest_.create(window_, restId, ButtonLook::quiet, L"", {}, L"");
}

bool Backlinks::show(std::vector<Hit> notes, bool more) {
    const bool was = any();
    notes_ = std::move(notes);
    more_ = more;
    return was != any();
}

void Backlinks::hide() {
    if (!window_) return;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

void Backlinks::restyle(COLORREF back) {
    if (!window_) return;
    back_ = back;
    if (brush_) DeleteObject(brush_);
    brush_ = CreateSolidBrush(back);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void Backlinks::place(int x, int y, int width) {
    if (!window_ || notes_.empty()) return hide();
    const auto focus = GetFocus();
    const bool focused = IsChild(window_, focus);
    label_ = d(90);
    const auto rest = [&](std::size_t count) {
        return std::to_wstring(notes_.size() - count) + (more_ ? L"+ more" : L" more");
    };
    // As many whole titles as fit, at most 200 DIP each, and a menu with the others.
    const int widest = d(200), gap = d(4), top = d(3), height = d(30);
    std::array<int, most> widths{};
    const auto count = std::min(notes_.size(), most);
    for (std::size_t i = 0; i < count; ++i) {
        const auto title = shownTitle(notes_[i].title);
        buttons_[i].label(title);
        SetWindowTextW(buttons_[i].handle(), (L"Linked from " + title).c_str());
        widths[i] = std::min(buttons_[i].preferredWidth(*fonts_), widest);
    }
    rest_.label(rest(0));
    const int restWidth = rest_.preferredWidth(*fonts_);
    int at = label_;
    shown_ = 0;
    for (; shown_ < count; ++shown_) {
        const bool last = shown_ + 1 == notes_.size() && !more_;
        const int room = width - at - (last ? 0 : gap + restWidth);
        if (widths[shown_] > room) {
            if (shown_) break;
            widths[0] = std::max(room, d(40));
        }
        MoveWindow(buttons_[shown_].handle(), at, top, widths[shown_], height, TRUE);
        at += widths[shown_] + gap;
    }
    for (std::size_t i = 0; i < most; ++i) ShowWindow(buttons_[i].handle(), i < shown_ ? SW_SHOWNA : SW_HIDE);
    const bool others = shown_ < notes_.size() || more_;
    if (others) {
        rest_.label(rest(shown_));
        SetWindowTextW(rest_.handle(), (rest(shown_) + L" notes link here").c_str());
        MoveWindow(rest_.handle(), at, top, restWidth, height, TRUE);
    }
    ShowWindow(rest_.handle(), others ? SW_SHOWNA : SW_HIDE);
    SetWindowPos(window_, HWND_TOP, x, y, width, d(backlinksHeight), SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (focused && !(GetWindowLongW(focus, GWL_STYLE) & WS_VISIBLE)) SetFocus(target());
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void Backlinks::press(std::size_t index) {
    if (index < shown_) {
        if (open_) open_(notes_[index].note);
        return;
    }
    const auto menu = CreatePopupMenu();
    for (std::size_t i = shown_; i < notes_.size(); ++i)
        AppendMenuW(menu, MF_STRING, i + 1, (withoutMnemonics(shownTitle(notes_[i].title)) + L"\t" +
                                             withoutMnemonics(bookName(notes_[i]))).c_str());
    if (more_) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, (L"The latest " + std::to_wstring(notes_.size()) + L" are listed").c_str());
    }
    RECT area{};
    GetWindowRect(rest_.handle(), &area);
    const auto chosen = static_cast<std::size_t>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                                                area.left, area.top, 0, window_, nullptr));
    DestroyMenu(menu);
    if (chosen && chosen <= notes_.size() && open_) open_(notes_[chosen - 1].note);
}

bool Backlinks::keyboard(const MSG& message) {
    if (message.message != WM_KEYDOWN || !hasFocus()) return false;
    std::vector<HWND> stops;
    for (std::size_t i = 0; i < shown_; ++i) stops.push_back(buttons_[i].handle());
    if (GetWindowLongW(rest_.handle(), GWL_STYLE) & WS_VISIBLE) stops.push_back(rest_.handle());
    const auto at = std::ranges::find(stops, message.hwnd);
    if (at == stops.end()) return false;
    const auto i = static_cast<std::size_t>(at - stops.begin());
    const bool back = message.wParam == VK_LEFT || (message.wParam == VK_TAB && GetKeyState(VK_SHIFT) < 0);
    switch (message.wParam) {
    case VK_LEFT: case VK_RIGHT: case VK_TAB:
        SetFocus(stops[(i + (back ? stops.size() - 1 : 1)) % stops.size()]);
        return true;
    case VK_HOME: SetFocus(stops.front()); return true;
    case VK_END: SetFocus(stops.back()); return true;
    case VK_RETURN: press(message.hwnd == rest_.handle() ? shown_ : i); return true;
    default: return false;
    }
}

LRESULT CALLBACK Backlinks::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Backlinks*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto& t = *self->theme_;
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(self->brush_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        auto& button = item.CtlID == restId ? self->rest_ : self->buttons_[std::min<std::size_t>(item.CtlID - 1, most - 1)];
        button.draw(item, t, *self->fonts_);
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) self->press(LOWORD(wParam) == restId ? self->shown_ : LOWORD(wParam) - 1u);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        self->canvas_.paint(window, dc, self->back_, [&](Canvas& c) {
            RECT client{};
            GetClientRect(window, &client);
            if (t.rules) c.fillRound({0, 0, client.right, 1}, 0.f, t[Token::rule]);
            c.text(L"Linked from", {0, self->d(3), self->label_, self->d(33)}, self->fonts_->meta, t[Token::inkSecondary],
                   DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        });
        EndPaint(window, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}
