#include "bubble.h"
#include "commands.h"
#include "uia.h"

#include <dwmapi.h>
#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t bubbleClass[] = L"Paperly.Bubble";
constexpr DWORD cornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11.

constexpr ToolItem bubbleItems[]{
    {boldCommand, Icon::bold, L"Bold", true},
    {italicCommand, Icon::italic, L"Italic", true},
    {highlightCommand, Icon::highlight, L"Highlight", true},
    {linkCommand, Icon::link, L"Link to note", true},
    {},
    {ribbon, Icon::ribbon, L"Add ribbon"},
    {question, Icon::question, L"Ask a question"},
    {},
    {copyMarkdown, Icon::copy, L"Copy as Markdown"},
    {copyForAi, Icon::chat, L"Copy for AI"},
};
}

Bubble::~Bubble() {
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
}

int Bubble::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(owner_)); }

void Bubble::create(HWND owner, const Theme& theme, ChromeFonts& fonts, Host host) {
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
        kind.lpszClassName = bubbleClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, bubbleClass, L"Selection actions",
                              WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the selection bubble");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    const DWORD round = 3;  // DWMWCP_ROUNDSMALL
    DwmSetWindowAttribute(window_, cornerPreference, &round, sizeof(round));
    describeControl(window_, L"Selection actions", ROLE_SYSTEM_PANE, 0);
    strip_.create(window_, bubbleToolbarId, theme, fonts, bubbleItems,
                  ToolStrip::Host{[this](UINT id) { if (host_.command) host_.command(id); }, {}}, L"Selection actions");
    restyle();
}

void Bubble::restyle() {
    if (!window_) return;
    strip_.background(theme_->card);
    strip_.restyle();
    canvas_.release();
    if (visible_) layout();
    InvalidateRect(window_, nullptr, FALSE);
}

void Bubble::layout() {
    const int pad = d(4);
    SetWindowPos(strip_.handle(), nullptr, pad, pad, strip_.width(), strip_.height(), SWP_NOZORDER | SWP_NOACTIVATE);
}

void Bubble::quick(bool value) {
    if (quick_ == value || !window_) return;
    quick_ = value;
    strip_.hidden(linkCommand, value);
    strip_.hidden(ribbon, value);
    strip_.hidden(question, value);
    strip_.hiddenAt(7, value);
}

void Bubble::state(const FormatState& value) {
    if (!window_) return;
    strip_.checked(boldCommand, value.strong);
    strip_.checked(italicCommand, value.emphasis);
    strip_.checked(highlightCommand, value.highlight);
    strip_.checked(linkCommand, value.link);
}

void Bubble::show(POINT above, POINT below, const RECT& bounds, bool keyboard) {
    if (!window_) return;
    layout();
    const int pad = d(4);
    const int width = strip_.width() + 2 * pad, height = strip_.height() + 2 * pad;
    int x = std::clamp(static_cast<int>(above.x) - d(12), static_cast<int>(bounds.left),
                       std::max(static_cast<int>(bounds.left), static_cast<int>(bounds.right) - width));
    int y = above.y - height - d(6);
    if (y < bounds.top) y = below.y + d(6);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(above, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const auto& work = monitor.rcWork;
        x = std::clamp(x, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - width));
        y = std::clamp(y, static_cast<int>(work.top), std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - height));
    }
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    keyboard_ = keyboard;
    strip_.keyboardMode(keyboard);
    InvalidateRect(window_, nullptr, FALSE);
}

void Bubble::hide() {
    if (!window_ || !visible_) return;
    visible_ = keyboard_ = false;
    strip_.keyboardMode(false);
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

bool Bubble::keyboard(WPARAM key) {
    if (!keyboardMode()) return false;
    switch (key) {
    case VK_LEFT: strip_.step(-1); return true;
    case VK_RIGHT:
    case VK_TAB: strip_.step(1); return true;
    case VK_HOME: strip_.focusFirst(); return true;
    case VK_END:
        strip_.focusFirst();
        strip_.step(-1);
        return true;
    case VK_RETURN:
    case VK_SPACE: strip_.activate(); return true;
    case VK_ESCAPE: hide(); return true;
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: return true;
    default:
        hide();
        return false;
    }
}

LRESULT Bubble::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t.card, [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            c.fillRound(client, 0.f, t.card);
            RECT ring = client;
            c.strokeRound(ring, 0.f, t.cardRing, 1.f);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_NOTIFY: {
        LRESULT result{};
        if (strip_.notify(*reinterpret_cast<const NMHDR*>(lParam), result)) return result;
        break;
    }
    case WM_COMMAND:
        if (strip_.command(wParam, lParam)) return 0;
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Bubble::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Bubble*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
