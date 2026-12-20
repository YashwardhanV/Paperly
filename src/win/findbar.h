#pragma once
// The chrome=new find bar (U1): an inline strip above the page that replaces the
// classic Find dialog. Typing searches the open note; Enter and Shift+Enter step
// through matches; Esc returns to the page. The App does the searching and
// reports "3 of 12" back through count().

#include "ui.h"

#include <windows.h>

#include <functional>
#include <string>

namespace paperly {
constexpr int findQueryId = 1, findCountId = 2, findPreviousId = 3, findNextId = 4, findCaseId = 5, findCloseId = 6;

class FindBar {
public:
    struct Host {
        // forward: direction. typing: the query changed, so search from the selection start.
        std::function<void(bool forward, bool typing)> search;
        std::function<void()> closed;
    };

    FindBar() = default;
    ~FindBar();
    FindBar(const FindBar&) = delete;
    FindBar& operator=(const FindBar&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    void open(std::wstring_view text);
    void close();
    bool visible() const { return visible_; }
    bool owns(HWND window) const;
    // Enter, Shift+Enter, Esc and F3 while focus is in the bar.
    bool keyboard(const MSG& message);
    std::wstring query() const;
    bool matchCase() const { return case_.on(); }
    // index is 1-based; 0 with count 0 shows "No matches".
    void count(int index, int count, bool capped);
    int height() const;
    HWND handle() const { return window_; }
    void place(int x, int y, int width);
    void restyle();

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    int d(int value) const;

    HWND window_{}, query_{}, count_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton previous_, next_, case_, close_;
    Canvas canvas_;
    HBRUSH surface_{}, field_{};
    bool visible_{};
};
}
