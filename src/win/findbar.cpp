#include "findbar.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t barClass[] = L"Paperly.FindBar";
constexpr int barHeight = 44;
}

FindBar::~FindBar() {
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
}

int FindBar::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(window_)); }

int FindBar::height() const { return visible_ ? d(barHeight) : 0; }

void FindBar::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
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
        kind.lpszClassName = barClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    const auto instance = GetModuleHandleW(nullptr);
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, barClass, L"Find in note", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create the find bar");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Find in note", ROLE_SYSTEM_TOOLBAR, 0);
    query_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, window_,
                             reinterpret_cast<HMENU>(static_cast<UINT_PTR>(findQueryId)), instance, nullptr);
    SendMessageW(query_, EM_SETLIMITTEXT, 127, 0);
    SendMessageW(query_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Find in note"));
    nameControl(query_, L"Find in note");
    count_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_NOPREFIX | SS_CENTERIMAGE,
                             0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(findCountId)), instance, nullptr);
    previous_.create(window_, findPreviousId, ButtonLook::icon, L"Previous match", Icon::chevronUp, {}, L"Shift+Enter");
    next_.create(window_, findNextId, ButtonLook::icon, L"Next match", Icon::chevronDown, {}, L"Enter");
    case_.create(window_, findCaseId, ButtonLook::chip, L"Match case", {}, L"Aa");
    close_.create(window_, findCloseId, ButtonLook::icon, L"Close find", Icon::close, {}, L"Esc");
    for (auto* button : {&previous_, &next_, &case_, &close_}) ShowWindow(button->handle(), SW_SHOWNA);
    restyle();
}

void FindBar::restyle() {
    if (!window_) return;
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
    surface_ = CreateSolidBrush((*theme_)[Token::paper]);
    field_ = CreateSolidBrush(theme_->field);
    SendMessageW(query_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    SendMessageW(count_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->meta), FALSE);
    layout();
    InvalidateRect(window_, nullptr, TRUE);
}

void FindBar::place(int x, int y, int width) {
    if (!window_) return;
    SetWindowPos(window_, nullptr, x, y, width, d(barHeight), SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
}

void FindBar::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const int w = client.right;
    const int fieldWidth = std::min(d(360), std::max(d(160), w - d(220)));
    const int top = (d(barHeight) - d(30)) / 2;
    MoveWindow(query_, d(16) + d(30), top + d(6), fieldWidth - d(30) - d(80), d(18), TRUE);
    // Inside the field's ring, so the ring stays visible around the count.
    MoveWindow(count_, d(16) + fieldWidth - d(84), top + d(3), d(76), d(24), TRUE);
    int x = d(16) + fieldWidth + d(6);
    MoveWindow(previous_.handle(), x, top, d(30), d(30), TRUE);
    x += d(32);
    MoveWindow(next_.handle(), x, top, d(30), d(30), TRUE);
    x += d(38);
    const int caseWidth = std::max(d(40), case_.preferredWidth(*fonts_));
    MoveWindow(case_.handle(), x, top + d(2), caseWidth, d(26), TRUE);
    MoveWindow(close_.handle(), w - d(16) - d(30), top, d(30), d(30), TRUE);
}

void FindBar::open(std::wstring_view text) {
    if (!window_) return;
    const bool was = visible_;
    visible_ = true;
    if (!text.empty()) SetWindowTextW(query_, std::wstring(text).c_str());
    ShowWindow(window_, SW_SHOWNA);
    if (!was) count(0, -1, false);
    SetFocus(query_);
    SendMessageW(query_, EM_SETSEL, 0, -1);
}

void FindBar::close() {
    if (!visible_) return;
    visible_ = false;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
    if (host_.closed) host_.closed();
}

bool FindBar::owns(HWND window) const { return visible_ && window && (window == window_ || IsChild(window_, window)); }

bool FindBar::keyboard(const MSG& message) {
    if (!owns(message.hwnd) || message.message != WM_KEYDOWN) return false;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    switch (message.wParam) {
    case VK_RETURN:
        if (message.hwnd != query_) return false;
        host_.search(!shift, false);
        return true;
    case VK_F3:
        host_.search(!shift, false);
        return true;
    case VK_ESCAPE:
        close();
        return true;
    default: return false;
    }
}

std::wstring FindBar::query() const {
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(query_)), L'\0');
    if (!text.empty()) GetWindowTextW(query_, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

void FindBar::count(int index, int total, bool capped) {
    std::wstring text;
    if (total == 0) text = L"No matches";
    else if (total > 0) text = std::to_wstring(index) + L" of " + std::to_wstring(total) + (capped ? L"+" : L"");
    wchar_t old[64]{};
    GetWindowTextW(count_, old, 64);
    if (text == old) return;
    SetWindowTextW(count_, text.c_str());
    if (total >= 0) announce(query_, text.c_str());
}

LRESULT FindBar::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t[Token::paper], [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            const int fieldWidth = std::min(d(360), std::max(d(160), static_cast<int>(client.right) - d(220)));
            const int top = (d(barHeight) - d(30)) / 2;
            const RECT field{d(16), top, d(16) + fieldWidth, top + d(30)};
            c.fillRound(field, static_cast<float>(d(6)), t.field);
            c.strokeRound(field, static_cast<float>(d(6)), GetFocus() == query_ ? t[Token::accent] : t.fieldRing, 1.f);
            c.icon(Icon::search, d(16) + d(8), top + d(7), d(16), t[Token::inkSecondary]);
            if (t.rules) c.fillRound({0, client.bottom - 1, client.right, client.bottom}, 0.f, t[Token::rule]);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const bool inField = reinterpret_cast<HWND>(lParam) == query_ || reinterpret_cast<HWND>(lParam) == count_;
        SetBkColor(dc, inField ? theme_->field : (*theme_)[Token::paper]);
        SetTextColor(dc, reinterpret_cast<HWND>(lParam) == count_ ? (*theme_)[Token::inkSecondary] : (*theme_)[Token::ink]);
        return reinterpret_cast<LRESULT>(inField ? field_ : surface_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(surface_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (auto* button : {&previous_, &next_, &case_, &close_}) if (button->draw(item, *theme_, *fonts_)) break;
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case findQueryId:
            if (HIWORD(wParam) == EN_CHANGE) host_.search(true, true);
            else if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS) InvalidateRect(window_, nullptr, FALSE);
            return 0;
        case findPreviousId: host_.search(false, false); return 0;
        case findNextId: host_.search(true, false); return 0;
        case findCaseId:
            case_.on(!case_.on());
            host_.search(true, true);
            return 0;
        case findCloseId: close(); return 0;
        }
        return 0;
    case WM_SIZE: layout(); return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK FindBar::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<FindBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
