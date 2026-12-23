#pragma once
// The chrome=new library (U2): a sidebar of places and notebooks and a note list
// with three-line rows. It draws the Panels model (query, page and selection),
// so saving, moving and trashing keep their existing paths. Rows are native
// owner-data ListView items with custom draw; their item text is what Narrator reads.

#include "empty_state.h"
#include "panels.h"
#include "ui.h"

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
constexpr int librarySidebarId = 1, libraryNotesId = 2;
// U4: the inline name field over a note or notebook row, and the Settings row.
constexpr int libraryEditId = 3, librarySettingsId = 4;

enum class LibraryMode : unsigned char { full, rail, drawer };

class LibraryView {
public:
    struct Host {
        // Sends a command to the window: openHit, newPage, createBook, row commands.
        std::function<void(UINT)> command;
        std::function<void(const char*)> trace;
        // U4 inline edits and drag and drop. renameBook with book 0 creates a notebook.
        std::function<void(NoteId note, const std::string& title)> renameNote;
        std::function<void(NoteId book, const std::string& name)> renameBook;
        std::function<void(NoteId note, NoteId book)> moveNote;
        // U5: opens Review from the sidebar. focus is false while arrows move through the rows.
        std::function<void(bool focus)> review;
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
    // The next update scrolls to the selected row: pinning moves it to the other end of the list.
    void followRow() { follow_ = true; }
    HWND handle() const { return window_; }
    // Where the keyboard goes in the note list: its rows, or the button of an empty place.
    HWND list() const { return empty_.button() ? empty_.button() : notes_; }
    HWND sidebar() const { return sidebar_; }
    // The note list header's ⋯ button, to anchor its menu.
    HWND menuButton() const { return more_.handle(); }
    bool drawerOpen{};

    // U4. Inline rename of the selected note row, of the selected notebook, and a new notebook
    // row. Each returns false when the row is not on screen, so the window asks in a sheet.
    bool renameSelected();
    bool renameNote(NoteId note);
    bool renameNotebook();
    bool newBook();
    bool editing() const { return edit_ != nullptr; }
    bool ownsEdit(HWND window) const { return edit_ && window == edit_; }
    // Keys for the inline field: Enter keeps the name, Esc drops it. Always consumed.
    bool editKey(MSG& message);
    void endEdit(bool commit);
    // The selected note row on screen, to anchor a popover; nothing when it is not visible.
    std::optional<RECT> selectedRow() const;
    // The Settings row shows as chosen while Settings is open, and the note list steps aside.
    void settingsShown(bool shown);
    // U5: a page or revision mode takes the note list's place. command ends it, so choosing a
    // place in the sidebar brings the notes back; 0 shows the list again.
    void aside(UINT command);
    // The number of due questions changed.
    void dueChanged() { if (window_) rebuildSidebar(); }
    // The sidebar's own width at a client width: what stays beside Settings.
    int sidebarWidth(int clientWidth) const;
    HWND settingsButton() const { return settings_.handle(); }

private:
    enum class Place : unsigned char { inbox, today, recent, ribbons, review, trash, header, book, draft };
    enum class Editing : unsigned char { none, note, book, draft };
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
    std::wstring sideName(const Side& side) const;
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
    bool beginEdit(Editing kind, HWND list, int row, NoteId id, const std::wstring& text);
    void placeEdit();
    RECT editArea() const;
    void dragOver(POINT screen);
    void endDrag(bool drop);
    int sideAt(POINT screen) const;
    int d(int value) const;
    bool ordered() const { return model_->query.notebook > 0; }

    HWND window_{}, parent_{}, sidebar_{}, notes_{};
    HIMAGELIST sideRows_{}, noteRows_{};
    Panels* model_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    void showSort();
    void showEmpty();
    void runEmpty();
    EmptyState empty_;
    ChromeButton newNote_, more_, sort_, settings_;
    UINT aside_{};
    Canvas canvas_, sideCanvas_, rowCanvas_;
    HBRUSH mica_{}, surface_{};
    LibraryMode mode_{LibraryMode::full};
    int sideWidth_{}, listWidth_{};
    std::vector<Side> sides_;
    std::map<NoteId, int> scroll_;
    NoteId shownBook_{-2};
    NoteId keepNote_{};
    int hot_{-1};
    bool updating_{}, tracking_{}, refilled_{}, follow_{};
    // Inline edit.
    HWND edit_{}, editList_{};
    Editing editing_{};
    NoteId editId_{};
    int editRow_{-1};
    std::wstring original_;
    HBRUSH field_{};
    // Dragging a note onto a notebook.
    bool dragging_{};
    NoteId dragNote_{}, dragFrom_{};
    int dropRow_{-1};
};
}
