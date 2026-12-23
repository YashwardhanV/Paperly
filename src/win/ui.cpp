#include "ui.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>
#include <uxtheme.h>

#include <cstdio>
#include <cwctype>

namespace paperly {
namespace {
constexpr wchar_t choiceProperty[] = L"Paperly.Choice";

int CALLBACK found(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM state) {
    *reinterpret_cast<bool*>(state) = true;
    return 0;
}

const wchar_t* face() {
    static const wchar_t* chosen = [] {
        LOGFONTW query{};
        query.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(query.lfFaceName, L"Segoe UI Variable Text");
        bool present{};
        if (const auto dc = GetDC(nullptr)) {
            EnumFontFamiliesExW(dc, &query, found, reinterpret_cast<LPARAM>(&present), 0);
            ReleaseDC(nullptr, dc);
        }
        return present ? L"Segoe UI Variable Text" : L"Segoe UI";
    }();
    return chosen;
}

// size in tenths of a DIP pixel.
HFONT font(int tenths, int weight, UINT dpi) {
    return CreateFontW(-MulDiv(tenths, static_cast<int>(dpi), 960), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, face());
}

bool sameDay(const SYSTEMTIME& a, const SYSTEMTIME& b) {
    return a.wYear == b.wYear && a.wMonth == b.wMonth && a.wDay == b.wDay;
}

ULONGLONG dayNumber(const SYSTEMTIME& time) {
    SYSTEMTIME day = time;
    day.wHour = day.wMinute = day.wSecond = day.wMilliseconds = 0;
    FILETIME file{};
    if (!SystemTimeToFileTime(&day, &file)) return 0;
    return (static_cast<ULONGLONG>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / (10'000'000ULL * 86'400ULL);
}
}

ChromeFonts::~ChromeFonts() { destroy(); }

void ChromeFonts::destroy() {
    for (auto* handle : {&body, &strong, &snippet, &meta, &caps, &title, &heading, &input}) {
        if (*handle) DeleteObject(*handle);
        *handle = nullptr;
    }
    dpi = 0;
}

void ChromeFonts::create(UINT value) {
    if (!value) value = 96;
    if (value == dpi && body) return;
    destroy();
    dpi = value;
    body = font(135, FW_NORMAL, dpi);
    strong = font(135, FW_SEMIBOLD, dpi);
    snippet = font(125, FW_NORMAL, dpi);
    meta = font(120, FW_NORMAL, dpi);
    caps = font(115, FW_SEMIBOLD, dpi);
    title = font(140, FW_SEMIBOLD, dpi);
    heading = font(170, FW_SEMIBOLD, dpi);
    input = font(170, FW_NORMAL, dpi);
}

std::wstring friendlyDate(const SYSTEMTIME& local, const SYSTEMTIME& now) {
    wchar_t text[64]{};
    if (sameDay(local, now)) {
        wchar_t time[32]{};
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, time, 32);
        std::swprintf(text, std::size(text), L"today %ls", time);
        return text;
    }
    const auto today = dayNumber(now), day = dayNumber(local);
    if (today && day + 1 == today) return L"yesterday";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &local, local.wYear == now.wYear ? L"d MMM" : L"d MMM yyyy",
                    text, 64, nullptr);
    return text;
}

std::optional<SYSTEMTIME> localTime(const std::string& utc) {
    unsigned year{}, month{}, day{}, hour{}, minute{}, second{};
    if (std::sscanf(utc.c_str(), "%u-%u-%u %u:%u:%u", &year, &month, &day, &hour, &minute, &second) != 6) return {};
    SYSTEMTIME universal{};
    universal.wYear = static_cast<WORD>(year);
    universal.wMonth = static_cast<WORD>(month);
    universal.wDay = static_cast<WORD>(day);
    universal.wHour = static_cast<WORD>(hour);
    universal.wMinute = static_cast<WORD>(minute);
    universal.wSecond = static_cast<WORD>(second);
    SYSTEMTIME local{};
    if (!SystemTimeToTzSpecificLocalTimeEx(nullptr, &universal, &local)) return {};
    return local;
}

std::wstring friendlyDate(const std::string& utc) {
    const auto local = localTime(utc);
    if (!local) return {};
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return friendlyDate(*local, now);
}

std::wstring capitals(std::wstring text) {
    if (!text.empty()) CharUpperBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

bool ChromeButton::isChoice(HWND button) { return button && GetPropW(button, choiceProperty) != nullptr; }

ChromeButton::~ChromeButton() {
    if (window_ && IsWindow(window_)) RemoveWindowSubclass(window_, proc, reinterpret_cast<UINT_PTR>(this));
}

HWND ChromeButton::create(HWND parent, UINT id, ButtonLook look, const wchar_t* name, std::optional<Icon> icon,
                          std::wstring label, std::wstring hint) {
    const auto button = CreateWindowExW(0, L"BUTTON", name, WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | BS_OWNERDRAW,
                                        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
                                        GetModuleHandleW(nullptr), nullptr);
    if (!button) throw std::runtime_error("Could not create a button");
    label_ = std::move(label);
    adopt(button, look, icon, std::move(hint));
    return button;
}

void ChromeButton::adopt(HWND button, ButtonLook look, std::optional<Icon> icon, std::wstring hint) {
    window_ = button;
    look_ = look;
    icon_ = icon;
    hint_ = std::move(hint);
    if (label_.empty() && look != ButtonLook::icon) {
        wchar_t text[128]{};
        GetWindowTextW(button, text, 128);
        std::wstring plain;
        for (const wchar_t* c = text; *c; ++c) if (*c != L'&') plain += *c;
        label_ = plain;
    }
    auto style = GetWindowLongW(button, GWL_STYLE);
    SetWindowLongW(button, GWL_STYLE, (style & ~BS_TYPEMASK) | BS_OWNERDRAW);
    SetWindowSubclass(button, proc, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));
    canvas_.attach(button);
    if (look == ButtonLook::segment || look == ButtonLook::card || look == ButtonLook::toggle || look == ButtonLook::check)
        SetPropW(button, choiceProperty, reinterpret_cast<HANDLE>(1));
    if (look == ButtonLook::chip || look == ButtonLook::segment || look == ButtonLook::card) {
        setRole(button, ROLE_SYSTEM_RADIOBUTTON);
        setState(button, STATE_SYSTEM_FOCUSABLE | (on_ ? STATE_SYSTEM_CHECKED : 0));
    } else if (look == ButtonLook::toggle || look == ButtonLook::check) {
        setRole(button, ROLE_SYSTEM_CHECKBUTTON);
        setState(button, STATE_SYSTEM_FOCUSABLE | (on_ ? STATE_SYSTEM_CHECKED : 0));
    }
    InvalidateRect(button, nullptr, FALSE);
}

void ChromeButton::label(std::wstring value) {
    if (value == label_) return;
    label_ = std::move(value);
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void ChromeButton::hint(std::wstring value) {
    hint_ = std::move(value);
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void ChromeButton::icon(std::optional<Icon> value) {
    icon_ = value;
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void ChromeButton::badge(std::wstring value) {
    if (value == badge_) return;
    badge_ = std::move(value);
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void ChromeButton::swatch(std::optional<COLORREF> value) {
    swatch_ = value;
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

int ChromeButton::badgeWidth(const ChromeFonts& fonts) const {
    if (badge_.empty()) return 0;
    SIZE size{};
    if (const auto dc = GetDC(window_)) {
        const auto old = SelectObject(dc, fonts.meta);
        GetTextExtentPoint32W(dc, badge_.c_str(), static_cast<int>(badge_.size()), &size);
        SelectObject(dc, old);
        ReleaseDC(window_, dc);
    }
    return std::max<int>(scaled(20, fonts.dpi), size.cx + scaled(12, fonts.dpi));
}

void ChromeButton::on(bool value) {
    if (on_ == value) return;
    on_ = value;
    if (!window_) return;
    if (look_ == ButtonLook::tile) return void(InvalidateRect(window_, nullptr, FALSE));  // Its name says it.
    setState(window_, STATE_SYSTEM_FOCUSABLE | (value ? STATE_SYSTEM_CHECKED : 0));
    NotifyWinEvent(EVENT_OBJECT_STATECHANGE, window_, OBJID_CLIENT, CHILDID_SELF);
    InvalidateRect(window_, nullptr, FALSE);
}

int ChromeButton::preferredWidth(const ChromeFonts& fonts) const {
    const auto dpi = fonts.dpi ? fonts.dpi : 96;
    const auto d = [dpi](int v) { return scaled(v, dpi); };
    if (look_ == ButtonLook::icon) return d(30);
    if (look_ == ButtonLook::toggle) return d(40);
    int width = d(look_ == ButtonLook::chip || look_ == ButtonLook::segment ? 28 : look_ == ButtonLook::check ? 26 :
                  look_ == ButtonLook::secondary || look_ == ButtonLook::danger ? 32 : 20);
    if (icon_) width += d(22);
    if (!badge_.empty()) width += badgeWidth(fonts) + d(4);
    if (const auto dc = GetDC(window_)) {
        const bool strong = look_ == ButtonLook::primary || look_ == ButtonLook::caption || look_ == ButtonLook::danger ||
                            (look_ == ButtonLook::segment && on_);
        const auto old = SelectObject(dc, strong ? fonts.strong : fonts.body);
        SIZE size{};
        if (!label_.empty()) GetTextExtentPoint32W(dc, label_.c_str(), static_cast<int>(label_.size()), &size);
        width += size.cx;
        if (!hint_.empty()) {
            SelectObject(dc, fonts.meta);
            GetTextExtentPoint32W(dc, hint_.c_str(), static_cast<int>(hint_.size()), &size);
            width += size.cx + d(16);
        }
        SelectObject(dc, old);
        ReleaseDC(window_, dc);
    }
    return width;
}

bool ChromeButton::draw(const DRAWITEMSTRUCT& item, const Theme& t, const ChromeFonts& fonts) {
    if (item.hwndItem != window_) return false;
    const auto dpi = fonts.dpi ? fonts.dpi : GetDpiForWindow(window_);
    const auto d = [dpi](int v) { return scaled(v, dpi); };
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    // The backdrop matches the surface the button sits on.
    const auto parentBrush = reinterpret_cast<HBRUSH>(
        SendMessageW(GetParent(window_), WM_CTLCOLORBTN, reinterpret_cast<WPARAM>(item.hDC), reinterpret_cast<LPARAM>(window_)));
    LOGBRUSH backdrop{};
    COLORREF back = t[Token::mica];
    if (parentBrush && GetObjectW(parentBrush, sizeof(backdrop), &backdrop)) back = backdrop.lbColor;
    if (!canvas_.begin({all.right, all.bottom}, back)) return true;
    auto& c = canvas_;
    const float radius = static_cast<float>(d(look_ == ButtonLook::chip ? 13 : look_ == ButtonLook::icon ? 6 : 8));
    COLORREF ink = disabled ? t[Token::inkSecondary] : t[Token::ink];
    COLORREF secondary = t[Token::inkSecondary];
    HFONT text = fonts.body;
    const COLORREF ringColor = t.contrast() ? t[Token::ink] : t[Token::accent];
    switch (look_) {
    case ButtonLook::segment: {
        // The choice sits on the container's track; on, it is a raised card.
        c.fillRound(all, 0.f, segmentTrack(t));
        RECT face = all;
        InflateRect(&face, -1, -1);
        const float r = static_cast<float>(d(6));
        if (on_) {
            c.fillRound(face, r, t.contrast() ? t.selected : t.card);
            if (!t.contrast()) c.strokeRound(face, r, t.cardRing, 1.f);
            ink = t.contrast() ? t.selectedInk : t[Token::ink];
        } else if (hot_ || pressed) c.fillRound(face, r, t.hover);
        c.text(label_, all, on_ ? fonts.strong : fonts.body, ink, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
        if (focused) c.focusRing(face, r, ringColor, dpi);
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }
    case ButtonLook::toggle: {
        const int h = std::min<int>(all.bottom, d(22)), w = std::min<int>(all.right, d(40));
        const RECT track{(all.right - w) / 2, (all.bottom - h) / 2, (all.right - w) / 2 + w, (all.bottom - h) / 2 + h};
        const float r = static_cast<float>(h) / 2.f;
        const int knob = h - d(6) - (on_ ? 0 : d(2));
        const int knobY = track.top + (h - knob) / 2;
        if (on_) {
            c.fillRound(track, r, disabled ? t[Token::inkSecondary] : t.contrast() ? t.selected : t[Token::accent]);
            const int x = track.right - d(3) - knob;
            c.fillRound({x, knobY, x + knob, knobY + knob}, static_cast<float>(knob) / 2.f,
                        t.contrast() ? t.selectedInk : t[Token::onAccent]);
        } else {
            c.fillRound(track, r, hot_ ? t.hover : t.card);
            RECT ring = track;
            InflateRect(&ring, -1, -1);
            c.strokeRound(ring, r - 1.f, t[Token::inkSecondary], 1.5f);
            const int x = track.left + d(4);
            c.fillRound({x, knobY, x + knob, knobY + knob}, static_cast<float>(knob) / 2.f, t[Token::inkSecondary]);
        }
        if (focused) {
            RECT ring = track;
            InflateRect(&ring, d(2), d(2));
            c.focusRing(ring, r + static_cast<float>(d(2)), ringColor, dpi);
        }
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }
    case ButtonLook::check: {
        const int box = d(16);
        const RECT square{d(2), (all.bottom - box) / 2, d(2) + box, (all.bottom - box) / 2 + box};
        const float r = static_cast<float>(d(4));
        if (on_) {
            c.fillRound(square, r, t.contrast() ? t.selected : t[Token::accent]);
            c.icon(Icon::check, square.left + d(1), square.top + d(1), box - d(2),
                   t.contrast() ? t.selectedInk : t[Token::onAccent]);
        } else {
            c.fillRound(square, r, hot_ ? t.hover : t.card);
            RECT ring = square;
            InflateRect(&ring, -1, -1);
            c.strokeRound(ring, r, t[Token::inkSecondary], 1.5f);
        }
        const RECT label{square.right + d(8), 0, all.right, all.bottom};
        c.text(label_, label, fonts.body, ink, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        if (focused) c.focusRing(all, static_cast<float>(d(6)), ringColor, dpi);
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }
    case ButtonLook::tile: {
        RECT face = all;
        InflateRect(&face, -1, -1);
        if (on_) {
            c.fillRound(face, radius, t.contrast() ? t.selected : mix(t.card, t[Token::accent], t.dark() ? 34 : 14));
            c.strokeRound(face, radius, t.contrast() ? t.selectedRing : t[Token::accent], static_cast<float>(d(2)));
            if (t.contrast()) ink = secondary = t.selectedInk;
        } else {
            c.fillRound(face, radius, hot_ || pressed ? t.hover : t.card);
            c.strokeRound(face, radius, t.cardRing, 1.f);
        }
        const int middle = all.bottom / 2, w = badgeWidth(fonts);
        const RECT cap{d(12), middle - d(10), d(12) + w, middle + d(10)};
        c.strokeRound(cap, static_cast<float>(d(4)), on_ && t.contrast() ? ink : t.fieldRing, 1.f);
        c.text(badge_, cap, fonts.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
        int left = cap.right + d(10);
        if (swatch_) {
            c.fillRound({left, middle - d(7), left + d(11), middle + d(8)}, static_cast<float>(d(2)), *swatch_);
            left += d(20);
        }
        const int half = hint_.empty() ? d(10) : d(17);
        c.text(label_, {left, middle - half, all.right - d(8), middle - half + d(20)}, swatch_ ? fonts.strong : fonts.body, ink,
               DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (!hint_.empty()) c.text(hint_, {left, middle + d(1), all.right - d(8), middle + d(17)}, fonts.meta, secondary,
                                   DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (focused) {
            InflateRect(&face, -d(2), -d(2));
            c.focusRing(face, radius - static_cast<float>(d(2)), on_ && !t.contrast() ? t[Token::ink] : ringColor, dpi);
        }
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }
    case ButtonLook::card:
    case ButtonLook::suggested: {
        RECT face = all;
        InflateRect(&face, -1, -1);
        const bool raised = on_ || look_ == ButtonLook::suggested;
        if (raised) {
            c.fillRound(face, radius, t.contrast() ? t.selected : mix(t.card, t[Token::accent], t.dark() ? 34 : 14));
            RECT ring = all;
            InflateRect(&ring, -d(1), -d(1));
            c.strokeRound(ring, radius, t.contrast() ? t.selectedRing : t[Token::accent], static_cast<float>(d(2)));
            if (t.contrast()) ink = secondary = t.selectedInk;
        } else {
            c.fillRound(face, radius, hot_ || pressed ? t.hover : t.card);
            c.strokeRound(face, radius, t.cardRing, 1.f);
        }
        const RECT title{d(12), d(9), all.right - d(10), d(9) + d(20)};
        c.text(label_, title, fonts.strong, ink, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        const RECT hint{d(12), title.bottom + d(1), all.right - d(10), all.bottom - d(6)};
        c.text(hint_, hint, fonts.meta, secondary, DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS | DT_EDITCONTROL);
        if (focused) {
            RECT ring = all;
            InflateRect(&ring, -d(3), -d(3));
            c.focusRing(ring, radius - static_cast<float>(d(2)), raised && !t.contrast() ? t[Token::ink] : ringColor, dpi);
        }
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }
    case ButtonLook::secondary: {
        RECT ring = all;
        InflateRect(&ring, -1, -1);
        c.fillRound(ring, radius, pressed ? mix(t.hover, t[Token::ink], 20) : hot_ ? t.hover : t.card);
        c.strokeRound(ring, radius, t.fieldRing, 1.f);
        break;
    }
    case ButtonLook::danger: {
        const auto fill = disabled ? t.hover : t.contrast() ? t.selected : t[Token::danger];
        c.fillRound(all, radius, pressed ? mix(fill, t[Token::ink], 60) : hot_ ? mix(fill, t[Token::ink], 30) : fill);
        ink = disabled ? t[Token::inkSecondary] : t.contrast() ? t.selectedInk : t.dark() ? t[Token::onAccent] : t[Token::paper];
        text = fonts.strong;
        break;
    }
    default: break;
    }
    switch (look_) {
    case ButtonLook::primary:
        if (disabled) {
            c.fillRound(all, radius, t.hover);
            ink = secondary = t[Token::inkSecondary];
        } else {
            c.fillRound(all, radius, pressed ? mix(t[Token::accent], t[Token::ink], 60) :
                                     hot_ ? mix(t[Token::accent], t[Token::ink], 30) : t[Token::accent]);
            ink = t[Token::onAccent];
            secondary = mix(t[Token::onAccent], t[Token::accent], 70);
        }
        text = fonts.strong;
        break;
    case ButtonLook::chip:
        if (on_) {
            c.fillRound(all, radius, t.contrast() ? t.selected : t[Token::ink]);
            ink = t.contrast() ? t.selectedInk : t[Token::paper];
        } else {
            if (hot_ || pressed) c.fillRound(all, radius, t.hover);
            RECT ring = all;
            InflateRect(&ring, -1, -1);
            c.strokeRound(ring, radius, t.fieldRing, 1.f);
        }
        break;
    case ButtonLook::pill: {
        c.fillRound(all, radius, hot_ ? t.card : t.field);
        RECT ring = all;
        InflateRect(&ring, -1, -1);
        c.strokeRound(ring, radius, t.fieldRing, 1.f);
        ink = secondary;
        break;
    }
    case ButtonLook::caption:
        if (hot_ || pressed) c.fillRound(all, radius, mix(t[Token::ink], t[Token::paper], 50));
        ink = t[Token::paper];
        text = fonts.strong;
        break;
    case ButtonLook::icon:
    case ButtonLook::quiet:
        if (pressed) c.fillRound(all, radius, mix(t.hover, t[Token::ink], 20));
        else if (hot_ || on_) c.fillRound(all, radius, t.hover);
        if (look_ == ButtonLook::icon && !hot_ && !disabled) ink = secondary;
        break;
    default: break;
    }
    int x = d(look_ == ButtonLook::chip ? 12 : 10);
    const int iconSize = d(16);
    if (look_ == ButtonLook::icon && icon_) {
        c.icon(*icon_, (all.right - iconSize) / 2, (all.bottom - iconSize) / 2, iconSize, ink);
    } else {
        if (icon_) {
            c.icon(*icon_, x, (all.bottom - iconSize) / 2, iconSize, ink);
            x += iconSize + d(8);
        }
        if (!badge_.empty()) {
            const RECT cap{x, all.bottom / 2 - d(10), x + badgeWidth(fonts), all.bottom / 2 + d(10)};
            c.strokeRound(cap, static_cast<float>(d(4)), t.fieldRing, 1.f);
            c.text(badge_, cap, fonts.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            x = cap.right + d(8);
        }
        RECT label{x, 0, all.right - d(10), all.bottom};
        if (!hint_.empty()) {
            if (look_ == ButtonLook::pill) {
                // A keycap at the right edge.
                const auto dc = GetDC(window_);
                SIZE size{};
                if (dc) {
                    const auto old = SelectObject(dc, fonts.meta);
                    GetTextExtentPoint32W(dc, hint_.c_str(), static_cast<int>(hint_.size()), &size);
                    SelectObject(dc, old);
                    ReleaseDC(window_, dc);
                }
                RECT cap{all.right - d(10) - size.cx - d(12), d(6), all.right - d(8), all.bottom - d(6)};
                c.strokeRound(cap, static_cast<float>(d(4)), t.fieldRing, 1.f);
                c.text(hint_, cap, fonts.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
                label.right = cap.left - d(8);
            } else {
                c.text(hint_, label, fonts.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
                label.right -= d(60);
            }
        }
        const bool plainButton = look_ == ButtonLook::quiet || look_ == ButtonLook::secondary ||
                                 look_ == ButtonLook::danger || (look_ == ButtonLook::primary && hint_.empty());
        const UINT align = look_ == ButtonLook::chip || (plainButton && !icon_ && badge_.empty()) ? DT_CENTER : DT_LEFT;
        if (align == DT_CENTER) label.left = icon_ ? x : 0, label.right = all.right - (icon_ ? d(10) : 0);
        c.text(label_, label, text, ink, DT_SINGLELINE | DT_VCENTER | align);
    }
    if (focused) {
        RECT ring = all;
        InflateRect(&ring, -1, -1);
        c.focusRing(ring, radius, look_ == ButtonLook::primary && !t.contrast() ? t[Token::ink] : t[Token::accent], dpi);
    }
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
    return true;
}

LRESULT CALLBACK ChromeButton::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto* self = reinterpret_cast<ChromeButton*>(data);
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE:
        if (!self->tracking_) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            self->tracking_ = TrackMouseEvent(&track) != FALSE;
        }
        if (!self->hot_) {
            self->hot_ = true;
            InvalidateRect(window, nullptr, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        self->tracking_ = false;
        self->hot_ = false;
        InvalidateRect(window, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemovePropW(window, choiceProperty);
        RemoveWindowSubclass(window, proc, id);
        self->window_ = nullptr;
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void themeScrollbars(HWND control, const Theme& theme) {
    if (control) SetWindowTheme(control, theme.dark() && !theme.contrast() ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

COLORREF segmentTrack(const Theme& t) {
    return t.contrast() ? t[Token::surface] : mix(t[Token::surface], t[Token::ink], t.dark() ? 26 : 16);
}

void themeControl(HWND control, const Theme& theme) {
    if (!control) return;
    wchar_t kind[32]{};
    GetClassNameW(control, kind, 32);
    const bool dark = theme.dark() && !theme.contrast();
    const std::wstring_view name(kind);
    if (name == L"Edit" || name == L"ComboBox") {
        // CFD is the theme class the common file dialog uses for its dark edit and combo boxes.
        SetWindowTheme(control, dark ? L"DarkMode_CFD" : nullptr, nullptr);
        COMBOBOXINFO info{};
        info.cbSize = sizeof(info);
        if (name == L"ComboBox" && GetComboBoxInfo(control, &info) && info.hwndList)
            SetWindowTheme(info.hwndList, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    } else {
        themeScrollbars(control, theme);
    }
    SendMessageW(control, WM_THEMECHANGED, 0, 0);
}
}

namespace paperly {
namespace {
int measure(HWND window, HFONT font, std::wstring_view text) {
    if (text.empty()) return 0;
    const auto dc = GetDC(window);
    if (!dc) return 0;
    const auto old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.data(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    ReleaseDC(window, dc);
    return size.cx;
}

COLORREF backdrop(HWND button, HDC dc, COLORREF fallback) {
    const auto brush = reinterpret_cast<HBRUSH>(
        SendMessageW(GetParent(button), WM_CTLCOLORBTN, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(button)));
    LOGBRUSH value{};
    return brush && GetObjectW(brush, sizeof(value), &value) ? value.lbColor : fallback;
}
}

void drawMarginChip(const DRAWITEMSTRUCT& item, const Theme& t, const ChromeFonts& fonts, bool question, Canvas& c) {
    const auto dpi = fonts.dpi ? fonts.dpi : GetDpiForWindow(item.hwndItem);
    const auto d = [dpi](int v) { return scaled(v, dpi); };
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (!c.begin({all.right, all.bottom}, backdrop(item.hwndItem, item.hDC, t[Token::paper]))) return;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT);
    const float radius = static_cast<float>(d(6));
    if (pressed) c.fillRound(all, radius, t.hover);
    const int cx = all.right / 2, cy = all.bottom / 2;
    if (question) {
        const int r = d(9);
        const RECT disc{cx - r, cy - r, cx + r, cy + r};
        c.fillRound(disc, static_cast<float>(r), t.contrast() ? t.selected : t[Token::accent]);
        c.text(L"?", disc, fonts.strong, t.contrast() ? t.selectedInk : t[Token::onAccent],
               DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
    } else {
        const int size = d(18);
        c.icon(Icon::ribbon, cx - size / 2, cy - size / 2, size, t[Token::ribbon]);
    }
    if (focused) c.focusRing(all, radius, t[Token::accent], dpi);
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
}

int codeChipWidth(HWND button, const ChromeFonts& fonts, const std::wstring& language) {
    const auto dpi = fonts.dpi ? fonts.dpi : 96;
    const auto d = [dpi](int v) { return scaled(v, dpi); };
    return d(10) + measure(button, fonts.meta, language.empty() ? L"Code" : language) + d(12) + d(14) + d(5) +
           measure(button, fonts.meta, L"Copy") + d(10);
}

void drawCodeChip(const DRAWITEMSTRUCT& item, const Theme& t, const ChromeFonts& fonts, const std::wstring& language,
                  Canvas& c) {
    const auto dpi = fonts.dpi ? fonts.dpi : GetDpiForWindow(item.hwndItem);
    const auto d = [dpi](int v) { return scaled(v, dpi); };
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (!c.begin({all.right, all.bottom}, backdrop(item.hwndItem, item.hDC, t.code))) return;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT);
    const float radius = static_cast<float>(d(6));
    c.fillRound(all, radius, pressed ? t.hover : t.card);
    RECT ring = all;
    InflateRect(&ring, -1, -1);
    c.strokeRound(ring, radius, t.cardRing, 1.f);
    const auto label = language.empty() ? std::wstring(L"Code") : language;
    const int labelWidth = measure(item.hwndItem, fonts.meta, label);
    c.text(label, {d(10), 0, d(10) + labelWidth + 1, all.bottom}, fonts.meta, t[Token::inkSecondary],
           DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    const int x = d(10) + labelWidth + d(12);
    c.icon(Icon::copy, x, (all.bottom - d(14)) / 2, d(14), t[Token::ink]);
    c.text(L"Copy", {x + d(14) + d(5), 0, all.right - d(6), all.bottom}, fonts.meta, t[Token::ink],
           DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if (focused) c.focusRing(all, radius, t[Token::accent], dpi);
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
}
}
