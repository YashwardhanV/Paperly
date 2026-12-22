#pragma once
#include "commands.h"
#include "editor_document.h"
#include "library.h"

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace paperly {
constexpr UINT marginMessage = WM_APP + 12, firstMarker = 600;
// chrome=new: the notes with a ribbon (U6), as a place for Panels::selectBook. Not a notebook.
constexpr NoteId ribbonsPlace = -3;
constexpr UINT pageMessage = WM_APP + 10, scanMessage = WM_APP + 11;

std::optional<std::string> ask(HWND owner, const wchar_t* caption, const wchar_t* label,
                               const std::string& initial = {}, bool optional = false, int limit = 256);
NoteId chooseDestination(HWND owner, const std::vector<Notebook>& books, const Note& current);
void review(HWND owner, const EditorDocument& document);

class Panels {
public:
    ~Panels();
    void create(HWND owner, const std::filesystem::path& directory);
    void font(HFONT font);
    void layout(int width, int height, bool normal);
    bool command(UINT id, UINT event);
    bool keyboard(const MSG& message);
    void refresh(bool reset = true);
    void cancel();
    bool receive();
    bool selectActive();
    void progress(WPARAM generation, LPARAM counts);
    void focusSearch(NoteId notebook);
    void selectBook(NoteId id);
    // The place selectBook chose: a notebook, 0 for Recent, -1 for Trash, or ribbonsPlace.
    NoteId place() const { return query.ribbons ? ribbonsPlace : query.notebook; }
    void study(const EditorDocument& doc, bool headings);
    void margin(HWND editor, const EditorDocument& doc, bool visible, HFONT font);
    int marker(UINT id) const;
    // chrome=new draws the markers as chips: true for a question.
    bool markerQuestion(UINT id) const;
    void indicate(const EditorDocument& doc);
    void dismiss();
    bool searching() const;
    bool hasFocus() const;
    bool inStudy() const;
    const Notebook* book(NoteId id) const;
    std::optional<Hit> selected() const;
    // chrome=new: the selected row, selecting another, and appending the next 50 rows.
    int chosen() const;
    void choose(int index);
    bool extend();
    bool valid() const { return valid_; }
    bool extending() const { return extending_; }
    // chrome=new keeps snippets only near the visible rows: trim releases the others and
    // refill reads a page of them again, through the same reader as extend.
    void trim(std::size_t from, std::size_t to);
    bool refill(std::size_t from);
    int mark() const;
    HWND item(UINT id) const { return GetDlgItem(owner_,id); }

    bool blocked{}, sidebar{true}, drawer{}, studying{}, showingOutline{};
    // chrome=new hides the classic library controls and draws this model in
    // LibraryView instead: the reader, query, page and selection stay here.
    bool navigation{true};
    // Pixels above the study panel, for chrome=new's title bar.
    int top{};
    // chrome=new: margin markers stay below this window (the library drawer) in z-order.
    HWND above{};
    int left{}, right{};
    LibraryQuery query;
    Page page;
    NoteId active{};
private:
    void run();
    void describe();
    void populateBooks();
    void info(const std::wstring& message);
    HWND owner_{};
    std::filesystem::path directory_;
    std::vector<Cursor> cursors_;
    std::vector<HWND> navigation_, study_;
    std::vector<int> marks_;
    struct Marker { HWND button; int index{-1}; bool question{}; };
    std::vector<Marker> markers_;
    bool updating_{}, valid_{}, extending_{}, refilling_{};
    std::size_t refillAt_{};
    // With navigation off (chrome=new) the hidden results listbox holds no rows: the selection lives here.
    int cursor_{-1};
    int current() const;
    void setCurrent(int index);
    void reserveFor(std::size_t incoming);
    void follow(LibraryQuery next);
    NoteId pageBook_{-2};  // The place the page was read for.
    std::mutex mutex_;
    std::condition_variable ready_;
    std::atomic_uint64_t serial_{};
    bool stopping_{};
    std::optional<LibraryQuery> pending_;
    std::optional<Page> completed_;
    std::uint64_t completedSerial_{};
    std::thread reader_;
};
}
