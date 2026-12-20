#pragma once
// A native Toolbar painted through Canvas (U3), shared by the format toolbar and the
// selection bubble. The toolbar stays a real control, so hit testing, tooltips, the
// button names and checked states Narrator reads, and clicks that leave keyboard focus
// in the editor all come from Windows; only the painting is ours.

#include "ui.h"

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace paperly {
struct ToolItem {
    UINT id{};                   // Command id; 0 makes a separator.
    Icon icon{};
    const wchar_t* name{};       // Accessible name and tooltip.
    bool check{};                // Shows on and off (TBSTATE_CHECKED).
    bool menu{};                 // Opens a menu: draws a chevron and reports through Host::menu.
    int priority{};              // Lower priorities move into the overflow first.
    const wchar_t* widest{};     // Shown text: the widest label it will show, which sizes it. nullptr draws the icon.
};

class ToolStrip {
public:
    struct Host {
        std::function<void(UINT)> pressed;
        // A menu item, with its button's bounds on screen.
        std::function<void(UINT, RECT)> menu;
    };

    ToolStrip() = default;
    ~ToolStrip();
    ToolStrip(const ToolStrip&) = delete;
    ToolStrip& operator=(const ToolStrip&) = delete;

    void create(HWND parent, UINT controlId, const Theme& theme, ChromeFonts& fonts, std::span<const ToolItem> items,
                Host host, const wchar_t* name);
    HWND handle() const { return toolbar_; }
    // The parent forwards WM_NOTIFY and WM_COMMAND from the toolbar. Returns true when handled.
    bool notify(const NMHDR& header, LRESULT& result);
    bool command(WPARAM wParam, LPARAM lParam);

    void checked(UINT id, bool on);
    void enabled(UINT id, bool on);
    void hidden(UINT id, bool hide);
    bool isHidden(UINT id) const;
    // By position, for separators, which share id 0.
    void hiddenAt(std::size_t index, bool hide);
    bool hiddenAt(std::size_t index) const;
    // The text a text item shows. Its accessible name becomes "name, text".
    void label(UINT id, std::wstring text);
    const std::vector<ToolItem>& items() const { return items_; }
    // Pixel width of the item at index when shown, as the toolbar laid it out.
    int itemWidth(std::size_t index) const { return index < widths_.size() ? widths_[index] : 0; }
    int height() const;
    // Width of the visible items.
    int width() const;
    RECT screenRect(UINT id) const;
    // Recreates sizes after a DPI or theme change.
    void restyle();
    // Painted background; the bubble draws a card, the format bar the page.
    void background(COLORREF color);
    // 0 draws normally; 255 draws every colour as the background (the fade).
    void fade(int amount);

    // Keyboard: one focused item, drawn with a ring while the toolbar has focus or keyboard
    // mode is on (the bubble keeps focus in the editor and is driven by its keys).
    void keyboardMode(bool on);
    void focusFirst();
    void step(int delta);
    UINT focusedCommand() const;
    const ToolItem* focusedItem() const;
    // Runs the focused item as a click would.
    void activate();
    bool hasFocus() const { return GetFocus() == toolbar_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    void paint(HDC dc);
    void sizes();
    int index(UINT id) const;
    int d(int value) const;
    bool usable(int index) const;
    void announceFocus() const;

    HWND toolbar_{};
    HIMAGELIST images_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    std::vector<ToolItem> items_;
    std::vector<std::wstring> labels_;
    std::vector<int> widths_;
    Canvas canvas_;
    COLORREF background_{};
    int fade_{}, focus_{-1};
    bool keyboard_{};
};
}
