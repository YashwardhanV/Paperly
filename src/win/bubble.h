#pragma once
// The selection bubble (U3, board 8): a small bar above a mouse selection with Bold, Italic,
// Highlight, Link to note, Ribbon, Ask a question and Copy as Markdown. It is a non-activating popup, so
// Rich Edit keeps keyboard focus. Ctrl+. opens it from the keyboard: Left and Right move
// between its buttons, Enter runs one and Esc closes it.

#include "formatbar.h"
#include "toolstrip.h"

#include <functional>

namespace paperly {
constexpr UINT bubbleToolbarId = 1;

class Bubble {
public:
    struct Host {
        std::function<void(UINT)> command;
    };

    Bubble() = default;
    ~Bubble();
    Bubble(const Bubble&) = delete;
    Bubble& operator=(const Bubble&) = delete;

    void create(HWND owner, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    HWND handle() const { return window_; }
    HWND toolbar() const { return strip_.handle(); }
    // above: the top of the selection's first line, below: the bottom of its last line, and
    // bounds: the editor, all on screen. keyboard starts keyboard mode on the first button.
    void show(POINT above, POINT below, const RECT& bounds, bool keyboard);
    void hide();
    bool visible() const { return visible_; }
    bool keyboardMode() const { return visible_ && keyboard_; }
    // A key while in keyboard mode. Returns false for keys that close it and then belong to the page.
    bool keyboard(WPARAM key);
    void state(const FormatState& value);
    void quick(bool value);
    void restyle();

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    int d(int value) const;

    HWND window_{}, owner_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ToolStrip strip_;
    Canvas canvas_;
    bool visible_{}, keyboard_{}, quick_{};
};
}
