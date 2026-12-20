#pragma once
// The chrome=new library (U2): a sidebar of places and notebooks and a note list
// with three-line rows. It draws the Panels model (query, page and selection),
// so saving, moving and trashing keep their existing paths. Rows are native
// owner-data ListView items with custom draw; their item text is what Narrator reads.

#include "panels.h"
#include "ui.h"

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace paperly {
constexpr int librarySidebarId = 1, libraryNotesId = 2;

enum class LibraryMode : unsigned char { full, rail, drawer };

class LibraryView {
public:
    struct Host {
        // Sends a command to the window: openHit, newPage, createBook, row commands.
        std::function<void(UINT)> command;
        std::function<void(const char*)> trace;
    };

    LibraryView() = default;
    ~LibraryView();
    LibraryView(const LibraryView&) = delete;
    LibraryView& operator=(const LibraryView&) = delete;

    void create(HWND parent, Panels& model, const Theme& theme, ChromeFonts& fonts, Host host);
    // Redraws from the model after Panels::receive or a selection change.
    void update();
    void restyle();
    // The width the library takes at a client width, both in pixels; 0 in drawer mode.
    int width(int clientWidth) const;
    LibraryMode mode(int clientWidth) const;
    void place(int x, int y, int width, int height, LibraryMode mode);
    bool keyboard(const MSG& message);
    bool hasFocus() const;
    bool listHasFocus() const;
    bool sidebarHasFocus() const;
    void focusList();
    void focusSidebar();
    HWND handle() const { return window_; }
    HWND list() const { return notes_; }
    HWND sidebar() const { return sidebar_; }
    // The note list header's ⋯ button, to anchor its menu.
    HWND menuButton() const { return more_.handle(); }
    bool drawerOpen{};

private:
    enum class Place : unsigned char { inbox, recent, trash, header, book };
    struct Side {
        Place kind{};
        NoteId id{};
    };

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    void paint(HDC dc);
    void rebuildSidebar();
    LRESULT sidebarDraw(NMLVCUSTOMDRAW& draw);
    LRESULT notesDraw(NMLVCUSTOMDRAW& draw);
    void drawSide(Canvas& c, const Side& side, const RECT& area, bool selected, bool focused);
    void drawNote(Canvas& c, const Hit& hit, const RECT& area, bool selected, bool focused, bool hot);
    std::wstring sideText(const Side& side) const;
    std::wstring noteText(const Hit& hit) const;
    std::wstring placeName(NoteId id) const;
    int count(NoteId id) const;
    COLORREF cover(NoteId id) const;
    void chooseSide(int index);
    void sideMenu(POINT at);
    void bookMenu();
    void menuFor(const Side& side, POINT at);
    void noteMenu(POINT at);
    void rememberScroll();
    void keepDetails();
    int d(int value) const;
    bool ordered() const { return model_->query.notebook > 0; }

    HWND window_{}, parent_{}, sidebar_{}, notes_{};
    HIMAGELIST sideRows_{}, noteRows_{};
    Panels* model_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton newNote_, more_;
    Canvas canvas_, sideCanvas_, rowCanvas_;
    HBRUSH mica_{}, surface_{};
    LibraryMode mode_{LibraryMode::full};
    int sideWidth_{}, listWidth_{};
    std::vector<Side> sides_;
    std::map<NoteId, int> scroll_;
    NoteId shownBook_{-2};
    NoteId keepNote_{};
    int hot_{-1};
    bool updating_{}, tracking_{}, refilled_{};
};
}
