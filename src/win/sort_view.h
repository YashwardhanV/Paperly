#pragma once
// The chrome=new Sort Inbox page (U6): one Inbox note at a time, filed with one key.
// It keeps the queue and what was done; the window does the writing and answers with done() or failed().

#include "library.h"
#include "ui.h"

#include <windows.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace paperly {
constexpr int sortTextId = 1, sortCloseId = 2, sortPinId = 3, sortTrashId = 4, sortSkipId = 5, sortUndoId = 6, sortAgainId = 7;
constexpr int sortTitleId = 8, sortDetailId = 9;
constexpr int sortTileBase = 20;  // The notebooks for keys 1 to 9, then a farther suggestion, New notebook and Other notebook.
constexpr std::size_t sortTiles = 12;

class SortView {
public:
    struct Host {
        std::function<InboxQueue()> queue;
        std::function<InboxCard(NoteId note)> card;
        // Looks for a notebook with similar notes; the answer comes back through suggested().
        std::function<void(NoteId note)> suggest;
        // Each starts one write and returns false when it could not start.
        std::function<bool(NoteId note, const LibraryChange& change)> organize;
        std::function<bool(NoteId note, bool trashed)> trash;
        // Asks for a name, makes the notebook and moves the note there. False when cancelled.
        std::function<bool(NoteId note)> newBook;
        std::function<NoteId(const std::vector<Notebook>& books)> pickBook;
        std::function<void()> close;
        // The library could not be read: the page closes.
        std::function<void()> broken;
        std::function<void(const char*)> trace;
    };

    SortView() = default;
    ~SortView();
    SortView(const SortView&) = delete;
    SortView& operator=(const SortView&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    void show(bool shown);
    // Reads Inbox and shows its first note.
    void start();
    void place(int x, int y, int width, int height);
    void restyle();
    bool keyboard(const MSG& message);
    bool hasFocus() const;
    void focus();
    // The write that was started is in the library, or was refused.
    void done();
    void failed(const wchar_t* reason);
    void suggested(NoteId note, NoteId book);
    void run(int id);
    HWND handle() const { return window_; }

private:
    enum class Step : unsigned char { move, trash, pin, skip };
    enum class Tile : unsigned char { book, create, other };
    struct Entry {
        Step step{};
        std::size_t index{};
        bool pinned{};  // pin: whether the note was pinned before.
    };
    struct Choice {
        Tile kind{};
        NoteId book{};
        wchar_t key{};
    };
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK textProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(Canvas& c);
    void layout();
    void open(std::size_t index);
    void finish();
    void showCard();
    void tiles();
    void begin(Step step, bool started, bool undoing = false);
    void moveTo(NoteId book);
    void pressKey(wchar_t key);
    void undo();
    void say(const wchar_t* text);
    std::size_t left() const;
    int d(int value) const { return scaled(value, fonts_->dpi); }

    HWND window_{}, title_{}, text_{}, detail_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton close_, pin_, trash_, skip_, undo_, again_;
    std::array<ChromeButton, sortTiles> buttons_;
    std::vector<Choice> choices_;
    InboxQueue queue_;
    std::vector<char> filed_;  // By queue index: moved, trashed or gone.
    std::vector<Entry> history_;
    std::size_t at_{};
    InboxCard card_;
    NoteId suggested_{};
    Entry working_{};
    bool busy_{}, undoing_{}, finished_{true}, ruled_{};
    std::wstring message_, next_;
    int line_{1};
    COLORREF paper_{}, ink_{}, rule_{};
    RECT cardArea_{}, heading_{}, count_{}, progress_{}, meta_{}, caption_{}, nextArea_{};
    HFONT large_{}, writing_{};
    HBRUSH surface_{}, cardBrush_{};
    Canvas canvas_;
};
}
