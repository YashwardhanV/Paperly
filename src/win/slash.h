#pragma once
// The slash menu (U3): typing / at the start of a paragraph or after a space opens a short
// list at the caret. Typing filters it, Up and Down move, Enter or Tab applies and Esc
// leaves a literal /. It is a non-activating popup: Rich Edit keeps keyboard focus, the
// window routes the keys here, and the chosen row is announced for screen readers.

#include "ui.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace paperly {
struct SlashItem {
    UINT id;                 // Command it runs.
    std::optional<Icon> icon;
    const wchar_t* glyph;    // Drawn instead of an icon: H1, H2, H3.
    const wchar_t* title;
    const wchar_t* hint;     // The Markdown it stands for, shown at the right.
    const wchar_t* keywords;
    bool library;            // Hidden in Quick Note.
};

// The rows that match query, in menu order: every word of the query must start a word of
// the title or keywords. Exposed for tests.
std::vector<const SlashItem*> matchSlash(std::wstring_view query, bool quick);

class SlashMenu {
public:
    struct Host {
        std::function<void(UINT)> choose;
    };

    SlashMenu() = default;
    ~SlashMenu();
    SlashMenu(const SlashMenu&) = delete;
    SlashMenu& operator=(const SlashMenu&) = delete;

    void create(HWND owner, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    HWND handle() const { return window_; }
    // Opens below the caret line: top and bottom are the line's edges on screen.
    void open(POINT top, int bottom, bool quick);
    // Filters by the text typed after the slash. Returns false when nothing matches.
    bool filter(std::wstring_view query);
    void move(int delta);
    UINT chosen() const;
    void close();
    bool visible() const { return visible_; }
    void restyle();
    std::size_t count() const { return rows_.size(); }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void resize();
    void announceRow() const;
    // The window text names the chosen row, for tests and window spies.
    void caption() const;
    int d(int value) const;
    int rowAt(int y) const;

    HWND window_{}, owner_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    Canvas canvas_;
    std::vector<const SlashItem*> rows_;
    POINT top_{};
    int bottom_{}, selected_{};
    bool visible_{}, quick_{}, above_{};
};
}
