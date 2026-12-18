#pragma once
#include "editor_document.h"
#include "library.h"

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace paperly {
constexpr UINT marginMessage = WM_APP + 12, firstMarker = 600;
constexpr UINT pageMessage = WM_APP + 10, scanMessage = WM_APP + 11;
enum PanelCommand : UINT {
    searchLibrary = 400, booksBox, searchBox, modeBox, scopeBox, resultsList, previousHits, nextHits,
    matchInfo, openHit, newPage, createBook, renameBook, removeBook, renamePage, movePage, pageUp,
    pageDown, bookUp, bookDown, toggleSidebar, studyPanel, ribbon, question, outline, revisionMode,
    marksList, gotoMark, reattach, removeMark, panelClose, studyInfo, bookMenu, hideLibrary
};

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
    void study(const EditorDocument& doc, bool headings);
    void margin(HWND editor, const EditorDocument& doc, bool visible, HFONT font);
    int marker(UINT id) const;
    void indicate(const EditorDocument& doc);
    void dismiss();
    bool searching() const;
    bool hasFocus() const;
    bool inStudy() const;
    const Notebook* book(NoteId id) const;
    std::optional<Hit> selected() const;
    int mark() const;
    HWND item(UINT id) const { return GetDlgItem(owner_,id); }

    bool blocked{}, sidebar{true}, drawer{}, studying{}, showingOutline{};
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
    struct Marker { HWND button; int index{-1}; };
    std::vector<Marker> markers_;
    bool updating_{}, valid_{};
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
