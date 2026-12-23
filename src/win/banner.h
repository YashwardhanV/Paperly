#pragma once
// The chrome=new save error banner (U7): what failed and why, above the paper, with Retry and
// "Save a copy…". It stays until the problem is gone. The buttons send their commands to the owner.

#include "ui.h"

#include <windows.h>

#include <string>

namespace paperly {
constexpr int bannerTitleId = 1, bannerDetailId = 2;

class Banner {
public:
    struct Content {
        std::wstring title, detail, action;
        UINT command{};    // What action sends.
        UINT copy{};       // What "Save a copy…" sends, or 0 when there is no text to copy.
        bool operator==(const Content&) const = default;
    };

    Banner() = default;
    ~Banner();
    Banner(const Banner&) = delete;
    Banner& operator=(const Banner&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts);
    // Announced once: the same content again says nothing. The owner lays out afterwards.
    void show(Content content);
    // The action was chosen and its result is not known yet.
    void retrying();
    void hide();
    bool visible() const { return visible_; }
    // The height it needs at this width; 0 while hidden.
    int height(int width) const;
    void place(int x, int y, int width);
    void restyle();
    HWND handle() const { return window_; }
    // Where F6 puts the focus.
    HWND target() const { return action_.handle(); }
    bool hasFocus() const { return window_ && IsChild(window_, GetFocus()); }

private:
    struct Shape {
        RECT title{}, detail{}, action{}, copy{};
        int height{};
    };
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    Shape shape(int width) const;
    COLORREF fill() const;
    int d(int value) const;

    HWND window_{}, parent_{}, title_{}, detail_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    ChromeButton action_, copy_;
    Canvas canvas_;
    HBRUSH back_{};
    Content content_;
    bool visible_{}, waiting_{};
};
}
