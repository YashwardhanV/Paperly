#pragma once
// The chrome=new Version history page (U6): the note's versions by day, and the chosen one read-only
// with what changed since. The window reads and restores; the page never writes.

#include "history.h"
#include "library.h"
#include "surface.h"
#include "ui.h"

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
constexpr int versionsListId = 1, versionsTextId = 2, versionsCloseId = 3, versionsRestoreId = 4, versionsNextId = 5;
constexpr int versionsTitleId = 6, versionsSummaryId = 7;

class VersionsView {
public:
    struct Host {
        // Reads a version against the note now; the answer comes back through show().
        std::function<void(std::int64_t version)> compare;
        // Starts the restore and returns false when it could not start.
        std::function<bool(std::int64_t version)> restore;
        std::function<void()> close;
        std::function<void(const char*)> trace;
    };

    VersionsView() = default;
    ~VersionsView();
    VersionsView(const VersionsView&) = delete;
    VersionsView& operator=(const VersionsView&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    // Newest first. characters is the size of the note now.
    void open(std::vector<RevisionInfo> versions, std::int64_t characters);
    void hide();
    void place(int x, int y, int width, int height);
    void restyle();
    // The version asked for last; nothing when it is gone or could not be read.
    void show(std::optional<VersionPage> page);
    bool keyboard(const MSG& message);
    bool hasFocus() const;
    void focus();
    void copy();
    HWND handle() const { return window_; }

private:
    struct Row {
        std::int64_t id{};
        std::wstring day, time, size;
        bool first{};  // The first one of its day carries the day above it.
    };
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK textProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(Canvas& c);
    void drawRow(const DRAWITEMSTRUCT& item);
    void layout();
    void choose();
    void project();
    void next(bool backward);
    void run(int id);
    int selected() const { return static_cast<int>(SendMessageW(list_, LB_GETCURSEL, 0, 0)); }
    int rowHeight(std::size_t row) const { return d(row < rows_.size() && rows_[row].first ? 78 : 50); }
    int d(int value) const { return scaled(value, fonts_->dpi); }

    HWND window_{}, list_{}, title_{}, summary_{}, text_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton close_, restore_, next_;
    std::vector<Row> rows_;
    std::optional<VersionPage> page_;
    EditorDocument document_;
    Surface surface_;
    std::vector<int> stops_;  // Where each change starts; a replaced word is one change.
    bool projecting_{}, waiting_{};
    RECT heading_{}, card_{}, legend_{};
    HBRUSH back_{}, cardBrush_{};
    Canvas canvas_, rowCanvas_;
};
}
