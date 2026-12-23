#include "toast.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t toastClass[] = L"Paperly.Toast";
constexpr UINT_PTR hideTimer = 1;
constexpr UINT visibleMs = 6000;
}

Toast::~Toast() {
    if (back_) DeleteObject(back_);
}

int Toast::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(parent_)); }

void Toast::create(HWND parent, const Theme& theme, ChromeFonts& fonts) {
    parent_ = parent;
    theme_ = &theme;
    fonts_ = &fonts;
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = toastClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    const auto instance = GetModuleHandleW(nullptr);
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, toastClass, L"Notification", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create the toast");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Notification", ROLE_SYSTEM_ALERT, 0);
    text_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS,
                            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(toastTextId)), instance, nullptr);
    action_.create(window_, toastActionId, ButtonLook::caption, L"Undo", {}, L"Undo", L"Ctrl+Z");
    close_.create(window_, toastCloseId, ButtonLook::icon, L"Dismiss", Icon::close);
    ShowWindow(action_.handle(), SW_SHOWNA);
    ShowWindow(close_.handle(), SW_SHOWNA);
    restyle();
}

void Toast::restyle() {
    if (!window_) return;
    if (back_) DeleteObject(back_);
    back_ = CreateSolidBrush(theme_->card);
    SendMessageW(text_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    if (visible_) place(area_);
    InvalidateRect(window_, nullptr, TRUE);
}

int Toast::width() const {
    HDC dc = GetDC(window_);
    const auto old = SelectObject(dc, fonts_->body);
    SIZE size{};
    GetTextExtentPoint32W(dc, message_.c_str(), static_cast<int>(message_.size()), &size);
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    return d(20) + size.cx + d(16) + action_.preferredWidth(*fonts_) + d(8) + d(30) + d(10);
}

void Toast::place(const RECT& area) {
    area_ = area;
    if (!window_ || !visible_) return;
    const int available = std::max(0, static_cast<int>(area.right - area.left) - d(32));
    const int w = std::min(width(), std::min(available, d(560)));
    const int h = d(44);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.bottom - h - d(20);
    SetWindowPos(window_, HWND_TOP, x, y, w, h, SWP_NOACTIVATE);
    const int actionWidth = action_.preferredWidth(*fonts_);
    MoveWindow(close_.handle(), w - d(8) - d(30), (h - d(30)) / 2, d(30), d(30), TRUE);
    MoveWindow(action_.handle(), w - d(8) - d(30) - d(4) - actionWidth, (h - d(30)) / 2, actionWidth, d(30), TRUE);
    MoveWindow(text_, d(20), 0, std::max(0, w - d(20) - d(16) - actionWidth - d(42)), h, TRUE);
}

void Toast::show(std::wstring text, std::wstring action, UINT command) {
    if (!window_) return;
    message_ = std::move(text);
    command_ = command;
    SetWindowTextW(text_, message_.c_str());
    // Only an Undo has a key: Ctrl+Z in the library, or on the page right after a paste.
    const bool undo = action == L"Undo";
    undo_ = undo;
    action_.hint(undo ? L"Ctrl+Z" : L"");
    action_.label(action);
    SetWindowTextW(action_.handle(), action.c_str());
    visible_ = true;
    place(area_);
    ShowWindow(window_, SW_SHOWNA);
    InvalidateRect(window_, nullptr, TRUE);
    SetTimer(window_, hideTimer, visibleMs, nullptr);
    announce(window_, (message_ + (undo ? L". Undo with Ctrl+Z." : L"")).c_str(), Urgency::important);
}

void Toast::hide() {
    if (!visible_) return;
    visible_ = false;
    command_ = 0;
    KillTimer(window_, hideTimer);
    // Keyboard focus must not vanish with the toast.
    if (GetFocus() && IsChild(window_, GetFocus())) SetFocus(parent_);
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

LRESULT Toast::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t[Token::paper], [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            c.fillRound(client, static_cast<float>(d(8)), t.card);
            c.strokeRound(client, static_cast<float>(d(8)), t.cardRing, 1.f);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, theme_->card);
        SetTextColor(dc, (*theme_)[Token::ink]);
        return reinterpret_cast<LRESULT>(back_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(back_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (!action_.draw(item, *theme_, *fonts_)) close_.draw(item, *theme_, *fonts_);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == toastActionId) {
            const auto command = command_;
            hide();
            if (command) PostMessageW(parent_, WM_COMMAND, command, 0);
        } else if (LOWORD(wParam) == toastCloseId) hide();
        return 0;
    case WM_TIMER:
        if (wParam == hideTimer) {
            // Keep it while the pointer or focus is on it.
            POINT cursor{};
            GetCursorPos(&cursor);
            RECT bounds{};
            GetWindowRect(window_, &bounds);
            if (PtInRect(&bounds, cursor) || (GetFocus() && IsChild(window_, GetFocus()))) return 0;
            hide();
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Toast::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Toast*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
