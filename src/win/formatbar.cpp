#include "formatbar.h"
#include "commands.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t barClass[] = L"Paperly.FormatBar";
constexpr UINT_PTR fadeTimer = 1;
constexpr int fadeStep = 26;  // 10 frames of 16 ms.

constexpr ToolItem formatItems[]{
    {styleMenu, Icon::menu, L"Paragraph style", false, true, 10, L"Paragraph"},
    {},
    {boldCommand, Icon::bold, L"Bold", true, false, 9},
    {italicCommand, Icon::italic, L"Italic", true, false, 9},
    {highlightCommand, Icon::highlight, L"Highlight", true, false, 8},
    {},
    {roleBase + 4, Icon::list, L"List", true, false, 6},
    {roleBase + 5, Icon::quote, L"Quote", true, false, 5},
    {roleBase + 6, Icon::code, L"Code block", true, false, 5},
    {},
    {unnestCommand, Icon::chevronLeft, L"Decrease list depth", false, false, 2},
    {nestCommand, Icon::chevronRight, L"Increase list depth", false, false, 2},
    {alignMenu, Icon::menu, L"Alignment", false, true, 1},
    {},
    {ribbon, Icon::ribbon, L"Add ribbon", false, false, 4},
    {question, Icon::question, L"Add question", false, false, 4},
    {},
    {paperMenu, Icon::note, L"Paper style", false, true, 10, L"Aa Notebook"},
    {toolbarOverflow, Icon::more, L"More formatting", false, true, 11},
};
}

const wchar_t* roleName(Role role) {
    switch (role) {
    case Role::paragraph: return L"Paragraph";
    case Role::title: return L"Heading 1";
    case Role::heading2: return L"Heading 2";
    case Role::heading3: return L"Heading 3";
    case Role::list: return L"List";
    case Role::quote: return L"Quote";
    case Role::code: return L"Code";
    case Role::task: return L"Checklist";
    }
    return L"Paragraph";
}

FormatBar::~FormatBar() {
    if (window_ && IsWindow(window_)) KillTimer(window_, fadeTimer);
}

int FormatBar::d(int value) const { return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(window_)); }

void FormatBar::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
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
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, barClass, L"Formatting", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the format toolbar");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Formatting", ROLE_SYSTEM_GROUPING, 0);
    strip_.create(window_, formatToolbarId, theme, fonts, formatItems,
                  ToolStrip::Host{[this](UINT id) { if (host_.command) host_.command(id); },
                                  [this](UINT id, RECT r) { if (host_.menu) host_.menu(id, r); }},
                  L"Formatting");
    restyle();
}

void FormatBar::restyle() {
    if (!window_) return;
    strip_.background((*theme_)[Token::paper]);
    strip_.restyle();
    canvas_.release();
    if (placed_) fit();
    InvalidateRect(window_, nullptr, FALSE);
}

bool FormatBar::excluded(std::size_t i) const {
    const auto id = formatItems[i].id;
    return id == toolbarOverflow || (quick_ && (id == ribbon || id == question));
}

void FormatBar::separators() {
    const auto count = std::size(formatItems);
    const auto visibleButton = [&](std::size_t i) {
        return formatItems[i].id && formatItems[i].id != toolbarOverflow && !strip_.hiddenAt(i);
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (formatItems[i].id) continue;
        bool before = false, after = false;
        for (std::size_t j = i; j-- > 0 && formatItems[j].id;) before = before || visibleButton(j);
        for (std::size_t j = i + 1; j < count && formatItems[j].id; ++j) after = after || visibleButton(j);
        strip_.hiddenAt(i, !(before && after));
    }
}

void FormatBar::fit() {
    const int width = area_.right - area_.left;
    for (std::size_t i = 0; i < std::size(formatItems); ++i) strip_.hiddenAt(i, formatItems[i].id && excluded(i));
    separators();
    if (strip_.width() > width) {
        strip_.hidden(toolbarOverflow, false);
        for (int priority = 0; priority < 10 && strip_.width() > width; ++priority) {
            for (std::size_t i = 0; i < std::size(formatItems); ++i)
                if (formatItems[i].id && formatItems[i].priority == priority) strip_.hiddenAt(i, true);
            separators();
        }
    }
    const int height = strip_.height();
    SetWindowPos(strip_.handle(), nullptr, 0, std::max(0, (static_cast<int>(area_.bottom - area_.top) - height) / 2),
                 std::min(width, strip_.width()), height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void FormatBar::place(int x, int y, int width, int height, bool divider) {
    if (!window_) return;
    placed_ = width > 0 && height > 0;
    if (!placed_) {
        ShowWindow(window_, SW_HIDE);
        return;
    }
    const RECT next{x, y, x + width, y + height};
    const bool moved = !EqualRect(&next, &area_) || divider != divider_;
    area_ = next;
    divider_ = divider;
    if (moved) {
        SetWindowPos(window_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        fit();
        InvalidateRect(window_, nullptr, FALSE);
    }
    if (!concealed_ && !fading_ && !shownStyle(window_)) ShowWindow(window_, SW_SHOWNA);
}

void FormatBar::quick(bool value) {
    if (quick_ == value) return;
    quick_ = value;
    if (placed_) fit();
}

void FormatBar::state(const FormatState& value) {
    if (!window_) return;
    strip_.checked(boldCommand, value.strong);
    strip_.checked(italicCommand, value.emphasis);
    strip_.checked(highlightCommand, value.highlight);
    strip_.checked(roleBase + 4, value.role == Role::list);
    strip_.checked(roleBase + 5, value.role == Role::quote);
    strip_.checked(roleBase + 6, value.role == Role::code);
    strip_.enabled(nestCommand, value.canNest);
    strip_.enabled(unnestCommand, value.canUnnest);
    strip_.label(styleMenu, roleName(value.role));
}

void FormatBar::paper(std::wstring label) {
    if (window_) strip_.label(paperMenu, std::move(label));
}

void FormatBar::conceal(bool animate) {
    if (!window_ || concealed_ || fading_) return;
    if (GetFocus() == strip_.handle()) return;  // Never hide what has keyboard focus.
    if (animate && shownStyle(window_)) {
        fading_ = true;
        fade_ = 0;
        SetTimer(window_, fadeTimer, 16, nullptr);
        return;
    }
    concealed_ = true;
    ShowWindow(window_, SW_HIDE);
}

void FormatBar::reveal() {
    if (!window_) return;
    KillTimer(window_, fadeTimer);
    fading_ = concealed_ = false;
    fade_ = 0;
    strip_.fade(0);
    InvalidateRect(window_, nullptr, FALSE);
    if (placed_) ShowWindow(window_, SW_SHOWNA);
}

std::vector<UINT> FormatBar::overflow() const {
    std::vector<UINT> hidden;
    for (std::size_t i = 0; i < std::size(formatItems); ++i) {
        if (formatItems[i].id && !excluded(i) && strip_.hiddenAt(i)) hidden.push_back(formatItems[i].id);
    }
    return hidden;
}

void FormatBar::focus() {
    if (!window_) return;
    reveal();
    SetFocus(strip_.handle());
}

bool FormatBar::keyboard(const MSG& message) {
    if (message.hwnd != strip_.handle() || message.message != WM_KEYDOWN) return false;
    switch (message.wParam) {
    case VK_LEFT: strip_.step(-1); return true;
    case VK_RIGHT: strip_.step(1); return true;
    case VK_HOME: strip_.focusFirst(); return true;
    case VK_END:
        strip_.focusFirst();
        strip_.step(-1);
        return true;
    case VK_RETURN:
    case VK_SPACE: strip_.activate(); return true;
    case VK_DOWN:
        if (const auto* item = strip_.focusedItem(); item && item->menu) strip_.activate();
        return true;
    case VK_ESCAPE:
        if (host_.leave) host_.leave();
        return true;
    default: return false;
    }
}

LRESULT FormatBar::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        const auto& t = *theme_;
        canvas_.paint(window_, dc, t[Token::paper], [&](Canvas& c) {
            if (!divider_) return;
            RECT client{};
            GetClientRect(window_, &client);
            const auto rule = fade_ ? mix(t[Token::rule], t[Token::paper], fade_) : t[Token::rule];
            c.fillRound({0, client.bottom - std::max(1, d(1)), client.right, client.bottom}, 0.f, rule);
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
    case WM_TIMER:
        if (wParam == fadeTimer) {
            fade_ = std::min(255, fade_ + fadeStep);
            strip_.fade(fade_);
            InvalidateRect(window_, nullptr, FALSE);
            if (fade_ >= 255) {
                KillTimer(window_, fadeTimer);
                fading_ = false;
                concealed_ = true;
                ShowWindow(window_, SW_HIDE);
            }
            return 0;
        }
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK FormatBar::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<FormatBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    return self->handle(message, wParam, lParam);
}
}
