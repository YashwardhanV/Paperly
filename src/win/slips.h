#pragma once
// Revision in place (U5): opaque paper slips over answer paragraphs, and the bar above the page.
// Slips are child windows above the editor, like margin chips, so Rich Edit's text is untouched
// and nothing under a slip reaches the screen. The window calls sync() before every editor paint.

#include "ui.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace paperly {
constexpr UINT slipBase = 3000;  // Button ids: one per slip on screen.
constexpr int revisionBarHeight = 46;

struct Slip {
    int start{}, end{};      // The covered characters; end is the next block's start.
    bool last{};             // Nothing follows in the note, so end has no line of its own.
    int question{};          // The first question this answer belongs to.
    bool current{};
    std::wstring prompt;
};

class Slips {
public:
    void create(HWND parent) { parent_ = parent; }
    // Covers every slip in the editor's viewport. False when a cover could not be made: the caller
    // must then leave revision mode instead of showing an answer.
    bool sync(HWND editor, const std::vector<Slip>& slips, int zoom, int dpi);
    void hide();
    void restyle();
    bool draw(const DRAWITEMSTRUCT& item, const Theme& theme, const ChromeFonts& fonts);
    // The question a slip button stands for, or -1.
    int question(UINT id) const;

private:
    struct Cover {
        HWND button{};
        RECT area{};
        int question{-1};
        bool current{}, shown{};
        std::wstring name;
    };
    HWND parent_{};
    std::vector<Cover> covers_;
    Canvas canvas_;
};

class RevisionBar {
public:
    ~RevisionBar();
    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, std::function<void()> end);
    void place(int x, int y, int width);
    void hide();
    void restyle();
    HWND handle() const { return window_; }
    HWND endButton() const { return end_.handle(); }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    COLORREF back() const;
    HWND window_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    std::function<void()> close_;
    ChromeButton end_;
    Canvas canvas_;
    HBRUSH brush_{};
};
}
