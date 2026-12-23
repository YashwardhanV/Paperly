#include "banner.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t bannerClass[] = L"Paperly.Banner";
constexpr UINT actionId = 3, copyId = 4;
}

Banner::~Banner() {
    if (back_) DeleteObject(back_);
}

int Banner::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(parent_)); }

COLORREF Banner::fill() const {
    const auto& t = *theme_;
    return t.contrast() ? t.card : mix(t[Token::paper], t[Token::danger], t.dark() ? 44 : 22);
}

void Banner::create(HWND parent, const Theme& theme, ChromeFonts& fonts) {
    if (window_) return;
    parent_ = parent;
    theme_ = &theme;
    fonts_ = &fonts;
    const auto instance = GetModuleHandleW(nullptr);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = instance;
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = bannerClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, bannerClass, L"Problem", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create the banner");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Problem", ROLE_SYSTEM_ALERT, 0);
    const auto label = [&](int id) {
        return CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    };
    title_ = label(bannerTitleId);
    detail_ = label(bannerDetailId);
    action_.create(window_, actionId, ButtonLook::danger, L"Retry", {}, L"Retry");
    copy_.create(window_, copyId, ButtonLook::secondary, L"Save a copy\u2026", {}, L"Save a copy\u2026");
    ShowWindow(action_.handle(), SW_SHOWNA);
    restyle();
}

void Banner::restyle() {
    if (!window_) return;
    if (back_) DeleteObject(back_);
    back_ = CreateSolidBrush(fill());
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->strong), FALSE);
    SendMessageW(detail_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void Banner::show(Content content) {
    if (!window_) return;
    const bool again = visible_ && !waiting_ && content == content_;
    content_ = std::move(content);
    visible_ = true;
    waiting_ = false;
    if (again) return;
    SetWindowTextW(title_, content_.title.c_str());
    SetWindowTextW(detail_, content_.detail.c_str());
    action_.label(content_.action);
    SetWindowTextW(action_.handle(), content_.action.c_str());
    ShowWindow(copy_.handle(), content_.copy ? SW_SHOWNA : SW_HIDE);
    announce(window_, (content_.title + L" " + content_.detail).c_str(), Urgency::important);
}

void Banner::retrying() {
    if (!visible_) return;
    waiting_ = true;
    action_.label(L"Retrying\u2026");
    SetWindowTextW(action_.handle(), L"Retrying\u2026");
}

void Banner::hide() {
    if (!visible_) return;
    visible_ = waiting_ = false;
    // Keyboard focus goes back to the page with the owner.
    if (hasFocus()) SetFocus(parent_);
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

Banner::Shape Banner::shape(int width) const {
    Shape s;
    const int pad = d(12), textLeft = d(44), gap = d(8), button = d(30);
    const int actionWidth = action_.preferredWidth(*fonts_), copyWidth = content_.copy ? copy_.preferredWidth(*fonts_) : 0;
    const int buttons = actionWidth + (copyWidth ? gap + copyWidth : 0);
    // The buttons go below the text when they would leave it less than 240 DIP.
    const bool beside = width - textLeft - pad - d(16) - buttons >= d(240);
    const int textWidth = std::max(d(40), width - textLeft - pad - (beside ? d(16) + buttons : 0));
    const auto dc = GetDC(window_);
    const auto measure = [&](HFONT font, const std::wstring& text) {
        const auto old = SelectObject(dc, font);
        RECT area{0, 0, textWidth, 0};
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        return static_cast<int>(area.bottom);
    };
    const int titleHeight = measure(fonts_->strong, content_.title), detailHeight = measure(fonts_->body, content_.detail);
    ReleaseDC(window_, dc);
    s.title = {textLeft, pad, textLeft + textWidth, pad + titleHeight};
    s.detail = {textLeft, s.title.bottom + d(2), textLeft + textWidth, s.title.bottom + d(2) + detailHeight};
    int x = beside ? width - pad - buttons : textLeft, y = s.detail.bottom + gap;
    s.height = beside ? std::max(static_cast<int>(s.detail.bottom), pad + button) + pad : y + button + pad;
    if (beside) y = (s.height - button) / 2;
    s.action = {x, y, x + actionWidth, y + button};
    x += actionWidth + gap;
    s.copy = {x, y, x + copyWidth, y + button};
    return s;
}

int Banner::height(int width) const { return visible_ ? shape(width).height : 0; }

void Banner::place(int x, int y, int width) {
    if (!window_ || !visible_) return;
    const auto s = shape(width);
    SetWindowPos(window_, HWND_TOP, x, y, width, s.height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const auto move = [](HWND child, const RECT& r) { MoveWindow(child, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE); };
    move(title_, s.title);
    move(detail_, s.detail);
    move(action_.handle(), s.action);
    move(copy_.handle(), s.copy);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

LRESULT Banner::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t[Token::paper], [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            c.fillRound(client, static_cast<float>(d(8)), fill());
            c.strokeRound(client, static_cast<float>(d(8)), t.contrast() ? t.cardRing : mix(t[Token::paper], t[Token::danger], 120), 1.f);
            c.icon(Icon::info, d(14), d(12), d(18), t[Token::danger]);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, fill());
        SetTextColor(dc, (*theme_)[Token::ink]);
        return reinterpret_cast<LRESULT>(back_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(back_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        (item.CtlID == copyId ? copy_ : action_).draw(item, *theme_, *fonts_);
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && !waiting_) {
            const auto command = LOWORD(wParam) == copyId ? content_.copy : content_.command;
            if (command) PostMessageW(parent_, WM_COMMAND, command, 0);
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Banner::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Banner*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
