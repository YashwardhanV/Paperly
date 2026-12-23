#pragma once
// The chrome=new toast (U2): "Moved “X” to Trash   Undo" at the bottom of the
// page for about six seconds. The action button sends its command to the owner.

#include "ui.h"

#include <windows.h>

#include <string>

namespace paperly {
constexpr int toastTextId = 1, toastActionId = 2, toastCloseId = 3;

class Toast {
public:
    Toast() = default;
    ~Toast();
    Toast(const Toast&) = delete;
    Toast& operator=(const Toast&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts);
    // Shows text with an action button that sends command to the parent.
    void show(std::wstring text, std::wstring action, UINT command);
    void hide();
    bool visible() const { return visible_; }
    UINT command() const { return visible_ ? command_ : 0; }
    // The command of an Undo toast, which Ctrl+Z in the library runs; 0 for any other action.
    UINT undo() const { return undo_ ? command() : 0; }
    // Places the toast centred at the bottom of area.
    void place(const RECT& area);
    void restyle();
    HWND handle() const { return window_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    int d(int value) const;
    int width() const;

    HWND window_{}, parent_{}, text_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    ChromeButton action_, close_;
    Canvas canvas_;
    HBRUSH back_{};
    std::wstring message_;
    UINT command_{};
    RECT area_{};
    bool visible_{}, undo_{};
};
}
