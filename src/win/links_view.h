#pragma once
// Note links (U6). LinkMenu is the title search that [[ opens at the caret: like the slash menu it
// never takes focus, the window routes the keys to it and the text after [[ filters it. Backlinks
// is the "Linked from" strip under the page.

#include "library.h"
#include "ui.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace paperly {
constexpr std::size_t linkRows = 8;

// A title as shown to people: "Untitled" when the note has none.
std::wstring shownTitle(const std::string& title);

class LinkMenu {
public:
    // The same list serves the [[ search and Ctrl+Tab, as windows of their own class.
    struct Kind {
        const wchar_t* className;
        const wchar_t* name;
        int width;
    };
    static constexpr Kind search{L"Paperly.LinkMenu", L"Link to note", 340};
    static constexpr Kind switcher{L"Paperly.NoteSwitcher", L"Switch note", 440};

    LinkMenu() = default;
    ~LinkMenu();
    LinkMenu(const LinkMenu&) = delete;
    LinkMenu& operator=(const LinkMenu&) = delete;

    void create(HWND owner, const Theme& theme, ChromeFonts& fonts, std::function<void()> choose, const Kind& kind = search);
    HWND handle() const { return window_; }
    bool created() const { return window_ != nullptr; }
    // Opens at the caret line, top and bottom being its edges on screen. It shows with the first rows.
    void open(POINT top, int bottom);
    // Shows these notes in the middle of the owner, with one of them chosen.
    void openCentred(std::vector<Hit> hits, std::size_t selected);
    // The notes for the text typed so far. An empty list shows "No matching notes".
    void rows(std::vector<Hit> hits);
    const std::vector<Hit>& rows() const { return rows_; }
    void move(int delta);
    void select(std::size_t row);
    const Hit* chosen() const;
    void close();
    bool visible() const { return visible_; }
    void restyle();

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void resize();
    // Names the chosen row in the window text, for tests and window spies, and tells screen readers.
    void announceRow();
    int d(int value) const;
    int rowAt(int y) const;

    HWND window_{}, owner_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    std::function<void()> choose_;
    Canvas canvas_;
    std::vector<Hit> rows_;
    POINT top_{};
    int bottom_{};
    std::size_t selected_{};
    bool visible_{}, loaded_{}, centred_{};
    Kind kind_{search};
};

constexpr int backlinksHeight = 36;

class Backlinks {
public:
    ~Backlinks();
    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, std::function<void(NoteId)> open);
    // Returns true when the strip appears or goes, so that the page must be laid out again.
    bool show(std::vector<Hit> notes, bool more);
    bool any() const { return !notes_.empty(); }
    void place(int x, int y, int width);
    void hide();
    void restyle(COLORREF back);
    HWND handle() const { return window_; }
    // Where F6 puts the focus: the first note.
    HWND target() const { return buttons_[0].handle(); }
    bool hasFocus() const { return window_ && IsChild(window_, GetFocus()); }
    // Left, Right, Home, End, Tab and Enter among the buttons.
    bool keyboard(const MSG& message);

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void press(std::size_t index);
    int d(int value) const { return scaled(value, fonts_->dpi); }

    static constexpr std::size_t most = 6;
    HWND window_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    std::function<void(NoteId)> open_;
    std::array<ChromeButton, most> buttons_;
    ChromeButton rest_;
    std::vector<Hit> notes_;
    std::size_t shown_{};      // Notes with a button of their own.
    bool more_{};              // The library has more than notes_ holds.
    int label_{};
    COLORREF back_{};
    HBRUSH brush_{};
    Canvas canvas_;
};
}
