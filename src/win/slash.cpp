#include "slash.h"
#include "commands.h"
#include "uia.h"

#include <dwmapi.h>
#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t slashClass[] = L"Paperly.Slash";
constexpr int rowHeight = 34, menuWidth = 248, padding = 4;
constexpr DWORD cornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11.

const SlashItem slashItems[]{
    {roleBase + 1, std::nullopt, L"H1", L"Heading 1", L"#", L"title h1 heading", false},
    {roleBase + 2, std::nullopt, L"H2", L"Heading 2", L"##", L"h2 heading subtitle", false},
    {roleBase + 3, std::nullopt, L"H3", L"Heading 3", L"###", L"h3 heading", false},
    {roleBase + 4, Icon::list, nullptr, L"List", L"-", L"bullet ul points", false},
    {checklistCommand, Icon::checklist, nullptr, L"Checklist", L"[ ]", L"task todo to-do checkbox tick", false},
    {roleBase + 5, Icon::quote, nullptr, L"Quote", L">", L"blockquote citation", false},
    {roleBase + 6, Icon::code, nullptr, L"Code", L"```", L"code block snippet monospace", false},
    {ribbon, Icon::ribbon, nullptr, L"Ribbon", L"", L"bookmark mark", true},
    {question, Icon::question, nullptr, L"Question", L"", L"ask study margin quiz", true},
    {linkCommand, Icon::link, nullptr, L"Link to note", L"[[", L"wiki reference connect", true},
    {dateCommand, Icon::calendar, nullptr, L"Today's date", L"", L"date today now", false},
};

std::vector<std::wstring> words(std::wstring_view text) {
    std::wstring value(text);
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    std::vector<std::wstring> found;
    std::size_t at = 0;
    while (at < value.size()) {
        const auto start = value.find_first_not_of(L" \t", at);
        if (start == std::wstring::npos) break;
        const auto end = value.find_first_of(L" \t", start);
        found.push_back(value.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start));
        at = end == std::wstring::npos ? value.size() : end;
    }
    return found;
}
}

std::vector<const SlashItem*> matchSlash(std::wstring_view query, bool quick) {
    const auto wanted = words(query);
    std::vector<const SlashItem*> rows;
    for (const auto& item : slashItems) {
        if (quick && item.library) continue;
        const auto have = words(std::wstring(item.title) + L" " + item.keywords + L" " + item.hint);
        const bool all = std::ranges::all_of(wanted, [&](const std::wstring& w) {
            return std::ranges::any_of(have, [&](const std::wstring& h) { return h.starts_with(w); });
        });
        if (all) rows.push_back(&item);
    }
    return rows;
}

SlashMenu::~SlashMenu() {
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
}

int SlashMenu::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(owner_)); }

void SlashMenu::create(HWND owner, const Theme& theme, ChromeFonts& fonts, Host host) {
    owner_ = owner;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.style = CS_DROPSHADOW;
        kind.lpfnWndProc = proc;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = slashClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, slashClass, L"Formatting menu", WS_POPUP,
                              0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the slash menu");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    const DWORD round = 3;  // DWMWCP_ROUNDSMALL
    DwmSetWindowAttribute(window_, cornerPreference, &round, sizeof(round));
    describeControl(window_, L"Formatting menu", ROLE_SYSTEM_LIST, 0);
}

void SlashMenu::restyle() {
    if (!window_) return;
    canvas_.release();
    if (visible_) resize();
    InvalidateRect(window_, nullptr, FALSE);
}

void SlashMenu::resize() {
    const int width = d(menuWidth);
    const int height = static_cast<int>(rows_.size()) * d(rowHeight) + 2 * d(padding);
    int x = top_.x - d(10), y = bottom_ + d(4);
    above_ = false;
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(top_, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const auto& work = monitor.rcWork;
        if (y + height > work.bottom && top_.y - height - d(4) >= work.top) {
            y = top_.y - height - d(4);
            above_ = true;
        }
        x = std::clamp(x, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - width));
    }
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | (visible_ ? SWP_SHOWWINDOW : 0));
}

void SlashMenu::open(POINT top, int bottom, bool quick) {
    if (!window_) return;
    quick_ = quick;
    top_ = top;
    bottom_ = bottom;
    rows_ = matchSlash(L"", quick);
    selected_ = 0;
    visible_ = true;
    resize();
    InvalidateRect(window_, nullptr, FALSE);
    caption();
    const auto text = L"Formatting menu, " + std::to_wstring(rows_.size()) + L" items. " + rows_.front()->title;
    announce(window_, text.c_str());
}

bool SlashMenu::filter(std::wstring_view query) {
    if (!visible_) return false;
    const auto* previous = selected_ < static_cast<int>(rows_.size()) ? rows_[selected_] : nullptr;
    rows_ = matchSlash(query, quick_);
    if (rows_.empty()) return false;
    const auto kept = std::ranges::find(rows_, previous);
    selected_ = kept == rows_.end() ? 0 : static_cast<int>(kept - rows_.begin());
    resize();
    InvalidateRect(window_, nullptr, FALSE);
    caption();
    if (kept == rows_.end()) announceRow();
    return true;
}

void SlashMenu::move(int delta) {
    if (!visible_ || rows_.empty()) return;
    const int count = static_cast<int>(rows_.size());
    selected_ = ((selected_ + delta) % count + count) % count;
    InvalidateRect(window_, nullptr, FALSE);
    caption();
    announceRow();
}

UINT SlashMenu::chosen() const {
    return visible_ && selected_ < static_cast<int>(rows_.size()) ? rows_[selected_]->id : 0;
}

void SlashMenu::close() {
    if (!visible_) return;
    visible_ = false;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

void SlashMenu::announceRow() const {
    if (selected_ >= static_cast<int>(rows_.size())) return;
    const auto text = std::wstring(rows_[selected_]->title) + L", " + std::to_wstring(selected_ + 1) + L" of " +
                      std::to_wstring(rows_.size());
    announce(window_, text.c_str());
}

void SlashMenu::caption() const {
    if (selected_ >= static_cast<int>(rows_.size())) return;
    const auto text = std::wstring(rows_[selected_]->title) + L" (" + std::to_wstring(selected_ + 1) + L" of " +
                      std::to_wstring(rows_.size()) + L")";
    SetWindowTextW(window_, text.c_str());
}

int SlashMenu::rowAt(int y) const {
    const int row = (y - d(padding)) / d(rowHeight);
    return y < d(padding) || row >= static_cast<int>(rows_.size()) ? -1 : row;
}

LRESULT SlashMenu::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
        const int row = rowAt(GET_Y_LPARAM(lParam));
        if (row >= 0 && row != selected_) {
            selected_ = row;
            InvalidateRect(window_, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const int row = rowAt(GET_Y_LPARAM(lParam));
        if (row >= 0 && host_.choose) {
            selected_ = row;
            host_.choose(rows_[row]->id);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t.card, [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            c.strokeRound(client, 0.f, t.cardRing, 1.f);
            const int icon = d(16);
            for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
                const auto& item = *rows_[i];
                const RECT row{d(padding), d(padding) + i * d(rowHeight), client.right - d(padding),
                               d(padding) + (i + 1) * d(rowHeight)};
                const bool on = i == selected_;
                COLORREF ink = t[Token::ink], secondary = t[Token::inkSecondary];
                if (on) {
                    c.fillRound(row, static_cast<float>(d(6)), t.selected);
                    if (t.contrast()) ink = secondary = t.selectedInk;
                }
                const RECT slot{row.left + d(8), row.top, row.left + d(8) + d(22), row.bottom};
                if (item.icon) c.icon(*item.icon, slot.left + (d(22) - icon) / 2, (row.top + row.bottom - icon) / 2, icon, ink);
                else c.text(item.glyph, slot, fonts_->caps, ink, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
                c.text(item.title, {slot.right + d(10), row.top, row.right - d(48), row.bottom}, fonts_->body, ink,
                       DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
                if (*item.hint)
                    c.text(item.hint, {row.right - d(56), row.top, row.right - d(10), row.bottom}, fonts_->meta, secondary,
                           DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
            }
        });
        EndPaint(window_, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK SlashMenu::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SlashMenu*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
