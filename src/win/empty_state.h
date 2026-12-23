#pragma once
// What the chrome=new note list shows when it holds nothing (U7): a cover or an icon, one
// line of help and at most one button. The button sends its command to the owner.

#include "ui.h"

#include <windows.h>

#include <optional>
#include <string>

namespace paperly {
class EmptyState {
public:
    struct Content {
        std::optional<COLORREF> cover;  // A notebook's cover; otherwise the icon.
        Icon icon{};
        std::wstring title, text, action;
        UINT command{};
        bool operator==(const Content&) const = default;
    };

    EmptyState() = default;
    ~EmptyState();
    EmptyState(const EmptyState&) = delete;
    EmptyState& operator=(const EmptyState&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts);
    void show(Content content);
    void hide();
    bool visible() const { return visible_; }
    void place(int x, int y, int width, int height);
    void restyle();
    HWND handle() const { return window_; }
    // The button, or nothing when there is no action.
    HWND button() const { return visible_ && content_.command ? action_.handle() : nullptr; }
    UINT command() const { return visible_ ? content_.command : 0; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    int measure(HFONT font, const std::wstring& text, int width) const;
    int d(int value) const { return scaled(value, fonts_->dpi); }

    HWND window_{}, parent_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    ChromeButton action_;
    Canvas canvas_;
    HBRUSH back_{};
    Content content_;
    RECT picture_{}, title_{}, text_{};
    bool visible_{};
};
}
