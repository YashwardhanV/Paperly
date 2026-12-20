#include "toolstrip.h"
#include "commands.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace paperly {

ToolStrip::~ToolStrip() {
    if (toolbar_ && IsWindow(toolbar_)) RemoveWindowSubclass(toolbar_, proc, reinterpret_cast<UINT_PTR>(this));
    if (images_) ImageList_Destroy(images_);
}

int ToolStrip::d(int value) const {
    return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(toolbar_));
}

void ToolStrip::create(HWND parent, UINT controlId, const Theme& theme, ChromeFonts& fonts, std::span<const ToolItem> items,
                       Host host, const wchar_t* name) {
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    items_.assign(items.begin(), items.end());
    labels_.assign(items_.size(), {});
    for (std::size_t i = 0; i < items_.size(); ++i) if (items_[i].widest) labels_[i] = items_[i].widest;
    background_ = theme[Token::paper];
    toolbar_ = CreateWindowExW(0, TOOLBARCLASSNAMEW, name,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | TBSTYLE_FLAT | TBSTYLE_LIST |
                               TBSTYLE_TOOLTIPS | CCS_NODIVIDER | CCS_NORESIZE | CCS_NOPARENTALIGN,
                               0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(controlId)),
                               GetModuleHandleW(nullptr), nullptr);
    if (!toolbar_) throw std::runtime_error("Could not create a toolbar");
    SetWindowSubclass(toolbar_, proc, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));
    nameControl(toolbar_, name);
    SendMessageW(toolbar_, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    // Mixed buttons: no text is drawn by the toolbar, and each string becomes the button's
    // name and tooltip. Canvas draws icons and labels.
    SendMessageW(toolbar_, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS);
    std::vector<TBBUTTON> buttons;
    for (const auto& item : items_) {
        TBBUTTON button{};
        if (!item.id) {
            button.fsStyle = BTNS_SEP;
            button.iBitmap = 8;
        } else {
            // A text item is sized by its widest label, which the toolbar measures as its text.
            // Its name, which changes with the label, is a Dynamic Annotation instead.
            button.iBitmap = item.widest ? I_IMAGENONE : 0;
            button.idCommand = static_cast<int>(item.id);
            button.fsState = TBSTATE_ENABLED;
            button.fsStyle = static_cast<BYTE>(BTNS_BUTTON | BTNS_NOPREFIX | (item.check ? BTNS_CHECK : 0) |
                                               (item.menu ? BTNS_WHOLEDROPDOWN : 0) |
                                               (item.widest ? BTNS_SHOWTEXT | BTNS_AUTOSIZE : 0));
            button.iString = reinterpret_cast<INT_PTR>(item.widest ? item.widest : item.name);
        }
        buttons.push_back(button);
    }
    SendMessageW(toolbar_, TB_ADDBUTTONSW, buttons.size(), reinterpret_cast<LPARAM>(buttons.data()));
    sizes();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (!items_[i].widest) continue;
        const auto name = std::wstring(items_[i].name) + L", " + labels_[i];
        nameChild(toolbar_, static_cast<LONG>(i + 1), name.c_str());
    }
}

void ToolStrip::sizes() {
    if (images_) ImageList_Destroy(images_);
    const int icon = d(16);
    // One blank image keeps the icon space in every icon button. The icons themselves are Canvas paths.
    images_ = ImageList_Create(icon, icon, ILC_COLOR32, 1, 0);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = icon;
    info.bmiHeader.biHeight = -icon;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits{};
    if (const auto blank = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        if (bits) std::memset(bits, 0, static_cast<std::size_t>(icon) * icon * 4);
        ImageList_Add(images_, blank, nullptr);
        DeleteObject(blank);
    }
    SendMessageW(toolbar_, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(images_));
    SendMessageW(toolbar_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    // Icon buttons are the 16 DIP image plus padding: 30 DIP square. comctl32 ignores per-button
    // widths in list mode, so the widths are what it lays out, measured below.
    SendMessageW(toolbar_, TB_SETPADDING, 0, MAKELPARAM(d(14), d(14)));
    SendMessageW(toolbar_, TB_SETBUTTONSIZE, 0, MAKELPARAM(d(30), d(30)));
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id) continue;
        TBBUTTONINFOW button{};
        button.cbSize = sizeof(button);
        button.dwMask = TBIF_BYINDEX | TBIF_IMAGE | TBIF_SIZE;
        button.iImage = button.cx = static_cast<WORD>(d(9));
        SendMessageW(toolbar_, TB_SETBUTTONINFOW, i, reinterpret_cast<LPARAM>(&button));
    }
    SendMessageW(toolbar_, TB_AUTOSIZE, 0, 0);
    // Each item's width as laid out, with everything shown for the measurement.
    std::vector<bool> hidden(items_.size());
    for (std::size_t i = 0; i < items_.size(); ++i) {
        hidden[i] = hiddenAt(i);
        if (hidden[i]) hiddenAt(i, false);
    }
    widths_.assign(items_.size(), 0);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        RECT r{};
        if (SendMessageW(toolbar_, TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r))) widths_[i] = r.right - r.left;
    }
    for (std::size_t i = 0; i < items_.size(); ++i) if (hidden[i]) hiddenAt(i, true);
    InvalidateRect(toolbar_, nullptr, FALSE);
}

void ToolStrip::restyle() {
    if (!toolbar_) return;
    canvas_.release();
    sizes();
}

void ToolStrip::background(COLORREF color) {
    if (background_ == color) return;
    background_ = color;
    if (toolbar_) InvalidateRect(toolbar_, nullptr, FALSE);
}

void ToolStrip::fade(int amount) {
    amount = std::clamp(amount, 0, 255);
    if (fade_ == amount) return;
    fade_ = amount;
    if (toolbar_) {
        InvalidateRect(toolbar_, nullptr, FALSE);
        UpdateWindow(toolbar_);
    }
}

int ToolStrip::height() const {
    RECT r{};
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id && SendMessageW(toolbar_, TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r))) return r.bottom - r.top;
    }
    return d(30);
}

int ToolStrip::width() const {
    int total = 0;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        TBBUTTON button{};
        SendMessageW(toolbar_, TB_GETBUTTON, i, reinterpret_cast<LPARAM>(&button));
        if (!(button.fsState & TBSTATE_HIDDEN)) total += itemWidth(i);
    }
    return total;
}

int ToolStrip::index(UINT id) const {
    for (std::size_t i = 0; i < items_.size(); ++i) if (items_[i].id == id) return static_cast<int>(i);
    return -1;
}

RECT ToolStrip::screenRect(UINT id) const {
    RECT r{};
    SendMessageW(toolbar_, TB_GETRECT, id, reinterpret_cast<LPARAM>(&r));
    MapWindowPoints(toolbar_, nullptr, reinterpret_cast<POINT*>(&r), 2);
    return r;
}

void ToolStrip::checked(UINT id, bool on) {
    if (index(id) < 0 || (SendMessageW(toolbar_, TB_ISBUTTONCHECKED, id, 0) != 0) == on) return;
    SendMessageW(toolbar_, TB_CHECKBUTTON, id, MAKELONG(on, 0));
}

void ToolStrip::enabled(UINT id, bool on) {
    if (index(id) < 0 || (SendMessageW(toolbar_, TB_ISBUTTONENABLED, id, 0) != 0) == on) return;
    SendMessageW(toolbar_, TB_ENABLEBUTTON, id, MAKELONG(on, 0));
}

void ToolStrip::hidden(UINT id, bool hide) {
    if (const int i = index(id); i >= 0) hiddenAt(static_cast<std::size_t>(i), hide);
}

bool ToolStrip::isHidden(UINT id) const {
    const int i = index(id);
    return i < 0 || hiddenAt(static_cast<std::size_t>(i));
}

void ToolStrip::hiddenAt(std::size_t i, bool hide) {
    if (i >= items_.size() || hiddenAt(i) == hide) return;
    TBBUTTONINFOW button{};
    button.cbSize = sizeof(button);
    button.dwMask = TBIF_BYINDEX | TBIF_STATE;
    SendMessageW(toolbar_, TB_GETBUTTONINFOW, i, reinterpret_cast<LPARAM>(&button));
    button.fsState = static_cast<BYTE>(hide ? (button.fsState | TBSTATE_HIDDEN) : (button.fsState & ~TBSTATE_HIDDEN));
    SendMessageW(toolbar_, TB_SETBUTTONINFOW, i, reinterpret_cast<LPARAM>(&button));
    if (hide && focus_ == static_cast<int>(i)) focus_ = -1;
}

bool ToolStrip::hiddenAt(std::size_t i) const {
    TBBUTTON button{};
    if (!SendMessageW(toolbar_, TB_GETBUTTON, i, reinterpret_cast<LPARAM>(&button))) return true;
    return (button.fsState & TBSTATE_HIDDEN) != 0;
}

void ToolStrip::label(UINT id, std::wstring text) {
    const int i = index(id);
    if (i < 0 || labels_[i] == text) return;
    labels_[i] = std::move(text);
    // The accessible name follows what the button shows. Its toolbar text, the widest label,
    // stays, so the button keeps its width and the toolbar never shifts.
    const auto name = std::wstring(items_[i].name) + L", " + labels_[i];
    nameChild(toolbar_, i + 1, name.c_str());
    InvalidateRect(toolbar_, nullptr, FALSE);
}

bool ToolStrip::usable(int i) const {
    if (i < 0 || i >= static_cast<int>(items_.size()) || !items_[i].id) return false;
    TBBUTTON button{};
    SendMessageW(toolbar_, TB_GETBUTTON, i, reinterpret_cast<LPARAM>(&button));
    return !(button.fsState & TBSTATE_HIDDEN) && (button.fsState & TBSTATE_ENABLED);
}

void ToolStrip::keyboardMode(bool on) {
    keyboard_ = on;
    if (on && !usable(focus_)) {
        focus_ = -1;
        step(1);
    } else if (on) announceFocus();
    InvalidateRect(toolbar_, nullptr, FALSE);
}

void ToolStrip::focusFirst() {
    focus_ = -1;
    step(1);
}

void ToolStrip::step(int delta) {
    const int count = static_cast<int>(items_.size());
    if (!count) return;
    int i = focus_ < 0 ? (delta > 0 ? -1 : count) : focus_;
    for (int k = 0; k < count; ++k) {
        i = ((i + delta) % count + count) % count;
        if (usable(i)) {
            focus_ = i;
            break;
        }
    }
    if (hasFocus() && focus_ >= 0) SendMessageW(toolbar_, TB_SETHOTITEM, focus_, 0);
    InvalidateRect(toolbar_, nullptr, FALSE);
    announceFocus();
}

const ToolItem* ToolStrip::focusedItem() const {
    return usable(focus_) ? &items_[focus_] : nullptr;
}

UINT ToolStrip::focusedCommand() const {
    const auto* item = focusedItem();
    return item ? item->id : 0;
}

void ToolStrip::activate() {
    const auto* item = focusedItem();
    if (!item) return;
    const auto id = item->id;
    if (item->menu) {
        if (host_.menu) host_.menu(id, screenRect(id));
    } else if (host_.pressed) host_.pressed(id);
}

void ToolStrip::announceFocus() const {
    if (!(keyboard_ || hasFocus()) || !usable(focus_)) return;
    auto text = std::wstring(items_[focus_].name);
    if (!labels_[focus_].empty()) text += L", " + labels_[focus_];
    if (items_[focus_].check) text += SendMessageW(toolbar_, TB_ISBUTTONCHECKED, items_[focus_].id, 0) ? L", on" : L", off";
    // With real focus the toolbar's own focus event names the button; keyboard mode needs the announcement.
    if (keyboard_) announce(toolbar_, text.c_str());
}

bool ToolStrip::command(WPARAM wParam, LPARAM lParam) {
    if (reinterpret_cast<HWND>(lParam) != toolbar_ || !toolbar_) return false;
    if (host_.pressed) host_.pressed(LOWORD(wParam));
    return true;
}

bool ToolStrip::notify(const NMHDR& header, LRESULT& result) {
    if (!toolbar_ || header.hwndFrom != toolbar_) return false;
    switch (header.code) {
    case NM_CUSTOMDRAW: {
        const auto& draw = reinterpret_cast<const NMTBCUSTOMDRAW&>(header);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) paint(draw.nmcd.hdc);
        result = CDRF_SKIPDEFAULT;
        return true;
    }
    case TBN_GETINFOTIPW: {
        auto& tip = const_cast<NMTBGETINFOTIPW&>(reinterpret_cast<const NMTBGETINFOTIPW&>(header));
        const int i = index(static_cast<UINT>(tip.iItem));
        if (i >= 0 && tip.pszText && tip.cchTextMax > 0) {
            std::wstring text = items_[i].name;
            if (const auto* command = lookupCommand(items_[i].id); command && command->keys[0])
                text += L" (" + shortcutText(command->keys[0]) + L")";
            wcsncpy_s(tip.pszText, static_cast<std::size_t>(tip.cchTextMax), text.c_str(), _TRUNCATE);
        }
        result = 0;
        return true;
    }
    case TBN_DROPDOWN: {
        const auto& drop = reinterpret_cast<const NMTOOLBARW&>(header);
        if (host_.menu) host_.menu(static_cast<UINT>(drop.iItem), screenRect(static_cast<UINT>(drop.iItem)));
        result = TBDDRET_DEFAULT;
        return true;
    }
    default: return false;
    }
}

void ToolStrip::paint(HDC dc) {
    const auto& t = *theme_;
    const auto faded = [&](COLORREF color) { return fade_ ? mix(color, background_, fade_) : color; };
    const bool rings = keyboard_ || hasFocus();
    const int hot = static_cast<int>(SendMessageW(toolbar_, TB_GETHOTITEM, 0, 0));
    const auto dpi = fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(toolbar_);
    canvas_.paint(toolbar_, dc, background_, [&](Canvas& c) {
        for (std::size_t i = 0; i < items_.size(); ++i) {
            TBBUTTON button{};
            SendMessageW(toolbar_, TB_GETBUTTON, i, reinterpret_cast<LPARAM>(&button));
            if (button.fsState & TBSTATE_HIDDEN) continue;
            RECT r{};
            SendMessageW(toolbar_, TB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r));
            const auto& item = items_[i];
            if (!item.id) {
                const int x = (r.left + r.right) / 2;
                c.fillRound({x, r.top + d(7), x + std::max(1, d(1)), r.bottom - d(7)}, 0.f, faded(t[Token::rule]));
                continue;
            }
            const bool enabled = (button.fsState & TBSTATE_ENABLED) != 0;
            const bool on = (button.fsState & TBSTATE_CHECKED) != 0;
            const bool pressed = (button.fsState & TBSTATE_PRESSED) != 0;
            const bool focused = rings && static_cast<int>(i) == focus_;
            const bool hover = enabled && (static_cast<int>(i) == hot || focused);
            RECT box = r;
            InflateRect(&box, -std::max(1, d(1)), -std::max(1, d(1)));
            const float radius = static_cast<float>(d(6));
            COLORREF ink = enabled ? t[Token::ink] : mix(t[Token::inkSecondary], background_, 110);
            if (on) {
                if (t.contrast()) {
                    c.fillRound(box, radius, faded(t.selected));
                    ink = t.selectedInk;
                } else {
                    c.fillRound(box, radius, faded(mix(t[Token::accent], background_, 210)));
                    ink = t[Token::accent];
                }
            }
            if (pressed) c.fillRound(box, radius, faded(mix(t.hover, t[Token::ink], 24)));
            else if (hover && !on) c.fillRound(box, radius, faded(t.hover));
            ink = faded(ink);
            const int icon = d(16);
            if (item.widest) {
                const RECT text{box.left + d(9), box.top, box.right - (item.menu ? d(16) : d(6)), box.bottom};
                c.text(labels_[i], text, fonts_->body, ink, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
            } else {
                const int x = item.menu ? box.left + d(6) : (box.left + box.right - icon) / 2;
                c.icon(item.icon, x, (box.top + box.bottom - icon) / 2, icon, ink);
            }
            if (item.menu && item.icon != Icon::more) {
                const int size = d(10);
                c.icon(Icon::chevronDown, box.right - d(5) - size, (box.top + box.bottom - size) / 2, size,
                       faded(on ? ink : t[Token::inkSecondary]));
            }
            if (focused && !fade_) c.focusRing(box, radius, t[Token::accent], dpi);
        }
    });
}

LRESULT CALLBACK ToolStrip::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto* self = reinterpret_cast<ToolStrip*>(data);
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_SETFOCUS: {
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        if (!self->usable(self->focus_)) self->focusFirst();
        else if (self->focus_ >= 0) SendMessageW(window, TB_SETHOTITEM, self->focus_, 0);
        InvalidateRect(window, nullptr, FALSE);
        return result;
    }
    case WM_KILLFOCUS: InvalidateRect(window, nullptr, FALSE); break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, proc, id);
        self->toolbar_ = nullptr;
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
}
