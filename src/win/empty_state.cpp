#include "empty_state.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t emptyClass[] = L"Paperly.EmptyState";
constexpr UINT actionId = 1;
constexpr UINT centred = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
}

EmptyState::~EmptyState() {
    if (back_) DeleteObject(back_);
}

void EmptyState::create(HWND parent, const Theme& theme, ChromeFonts& fonts) {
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
        kind.lpszClassName = emptyClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, emptyClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create the empty state");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    action_.create(window_, actionId, ButtonLook::primary, L"New note", {}, L"New note");
}

void EmptyState::restyle() {
    if (!window_) return;
    if (back_) DeleteObject(back_);
    back_ = CreateSolidBrush((*theme_)[Token::surface]);
    if (visible_) layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void EmptyState::show(Content content) {
    if (!window_ || (visible_ && content == content_)) return;
    content_ = std::move(content);
    visible_ = true;
    describeControl(window_, (content_.title + L". " + content_.text).c_str(), ROLE_SYSTEM_GROUPING, 0);
    action_.label(content_.action);
    SetWindowTextW(action_.handle(), content_.action.c_str());
    ShowWindow(action_.handle(), content_.command ? SW_SHOWNA : SW_HIDE);
    layout();
    SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void EmptyState::hide() {
    if (!visible_) return;
    visible_ = false;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

void EmptyState::place(int x, int y, int width, int height) {
    if (!window_) return;
    SetWindowPos(window_, nullptr, x, y, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    if (visible_) layout();
}

int EmptyState::measure(HFONT font, const std::wstring& text, int width) const {
    const auto dc = GetDC(window_);
    const auto old = SelectObject(dc, font);
    RECT area{0, 0, width, 0};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, DT_CALCRECT | centred);
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    return area.bottom;
}

void EmptyState::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const int width = client.right, inner = std::max(d(40), std::min(width - d(32), d(300))), left = (width - inner) / 2;
    const int pictureHeight = content_.cover ? d(60) : d(32), pictureWidth = content_.cover ? d(46) : d(32);
    const int titleHeight = measure(fonts_->strong, content_.title, inner), textHeight = measure(fonts_->body, content_.text, inner);
    const int button = content_.command ? d(18) + d(34) : 0;
    const int whole = pictureHeight + d(16) + titleHeight + d(6) + textHeight + button;
    int y = std::max(d(16), (static_cast<int>(client.bottom) - whole) * 2 / 5);
    picture_ = {(width - pictureWidth) / 2, y, (width + pictureWidth) / 2, y + pictureHeight};
    y += pictureHeight + d(16);
    title_ = {left, y, left + inner, y + titleHeight};
    y += titleHeight + d(6);
    text_ = {left, y, left + inner, y + textHeight};
    y += textHeight + d(18);
    const int wide = action_.preferredWidth(*fonts_) + d(12);
    MoveWindow(action_.handle(), (width - wide) / 2, y, wide, d(34), TRUE);
    InvalidateRect(window_, nullptr, FALSE);
}

LRESULT EmptyState::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t[Token::surface], [&](Canvas& c) {
            if (content_.cover) {
                c.fillRound(picture_, static_cast<float>(d(5)), *content_.cover);
                // The spine, as on a paper notebook.
                c.fillRound({picture_.left + d(8), picture_.top, picture_.left + d(9), picture_.bottom}, 0.f,
                            mix(*content_.cover, t[Token::surface], 110));
            } else {
                c.icon(content_.icon, picture_.left, picture_.top, picture_.right - picture_.left, t[Token::inkSecondary]);
            }
            c.text(content_.title, title_, fonts_->strong, t[Token::ink], centred);
            c.text(content_.text, text_, fonts_->body, t[Token::inkSecondary], centred);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(back_);
    case WM_DRAWITEM:
        action_.draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), *theme_, *fonts_);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && content_.command)
            SendMessageW(parent_, WM_COMMAND, MAKEWPARAM(content_.command, BN_CLICKED), reinterpret_cast<LPARAM>(window_));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK EmptyState::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<EmptyState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
