#pragma once
// The chrome=new format toolbar (U3): a row above the page, or inside the page header in
// Quick Note. Its buttons follow the selection (Bold on, Heading 2). When the row is
// narrow the least used buttons move into ⋯. With "Hide toolbar while typing" it fades
// out after two seconds of typing and keeps its row, so the page never moves.

#include "note.h"
#include "toolstrip.h"

#include <functional>
#include <string>
#include <vector>

namespace paperly {
// What the selection looks like, for the toolbar and the selection bubble.
struct FormatState {
    Role role{};
    Alignment alignment{};
    bool emphasis{}, strong{}, highlight{}, link{};
    bool canNest{}, canUnnest{};
    bool operator==(const FormatState&) const = default;
};

// "Paragraph", "Heading 1" and so on.
const wchar_t* roleName(Role role);

constexpr UINT formatToolbarId = 1;

class FormatBar {
public:
    struct Host {
        std::function<void(UINT)> command;
        // The style, alignment, paper and ⋯ menus, with the button's bounds on screen.
        std::function<void(UINT, RECT)> menu;
        // Esc in the toolbar: back to the page.
        std::function<void()> leave;
    };

    FormatBar() = default;
    ~FormatBar();
    FormatBar(const FormatBar&) = delete;
    FormatBar& operator=(const FormatBar&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    HWND handle() const { return window_; }
    HWND toolbar() const { return strip_.handle(); }
    // Places the bar in its row and moves what does not fit into ⋯. A zero width hides it.
    void place(int x, int y, int width, int height, bool divider);
    void state(const FormatState& value);
    // Quick Note has no ribbons or questions.
    void quick(bool value);
    void paper(std::wstring label);
    // Hidden while typing: animate fades it out over 160 ms.
    void conceal(bool animate);
    void reveal();
    bool concealed() const { return concealed_ || fading_; }
    bool shown() const { return placed_ && !concealed_; }
    // Commands moved into ⋯, in toolbar order.
    std::vector<UINT> overflow() const;
    bool owns(HWND window) const { return window && (window == window_ || window == strip_.handle()); }
    // Keys while the toolbar has focus: arrows, Home, End, Enter, Space, Down and Esc.
    bool keyboard(const MSG& message);
    void focus();
    void restyle();
    // Painted width of the buttons, for tests and layout.
    int contentWidth() const { return strip_.width(); }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void fit();
    void separators();
    bool excluded(std::size_t index) const;
    int d(int value) const;

    HWND window_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ToolStrip strip_;
    Canvas canvas_;
    RECT area_{};
    bool divider_{}, placed_{}, quick_{}, concealed_{}, fading_{};
    int fade_{};
};
}
