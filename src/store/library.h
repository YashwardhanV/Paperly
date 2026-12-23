#pragma once

#include "compare.h"
#include "note.h"
#include <filesystem>
#include <functional>
#include <memory>

namespace paperly {
struct Notebook {
    NoteId id{};
    std::string title;
    Appearance defaults;
};
// renameNote sets the manual title of a note that is not open in the editor; an
// empty name returns it to its first line. pin and unpin (U6) leave the note's revision alone,
// so an editor that holds the note can still save it.
enum class Mutation { create, rename, remove, discard, move, up, down, bookUp, bookDown, renameNote, pin, unpin, restoreBook };
// A notebook that remove or discard took away, with what it takes to put it back (U7).
struct RemovedBook {
    struct Item {
        NoteId note{};
        std::int64_t position{};
        bool live{};
    };
    NoteId id{};
    std::string title, look;
    std::int64_t position{};
    bool discarded{};  // Its live notes went to Trash.
    std::vector<Item> notes;
};
struct LibraryChange {
    Mutation kind{};
    NoteId notebook{};
    std::string name{};
    // create: the new notebook's look. Without one it copies Inbox, as before U4.
    std::optional<Appearance> defaults{};
    // move: the note's place in the notebook, to undo a move (U6). Without one it goes last.
    std::optional<std::int64_t> position{};
    // restoreBook only.
    std::shared_ptr<const RemovedBook> removed{};
};
// typing: words, with a prefix match on the last word only (the word still being typed).
enum class SearchMode { words, prefix, literal, typing };
enum class Scope { both, titles, body };
// source: 0 for titles and 1 for text. A notebook's listing starts with its pinned notes, at -1.
struct Cursor {
    std::int64_t key{};
    int source{};
    std::int64_t id{};
    auto operator<=>(const Cursor&) const = default;
};
struct LibraryQuery {
    NoteId notebook{}; // 0 for recent/all notebooks, -1 for Trash
    std::string text{};
    SearchMode mode{};
    Scope scope{};
    Cursor after{};
    // Fills Hit snippet, edited, ribbons and questions for title listings.
    bool details{};
    // Fills Page counts, trashed and total.
    bool counts{};
    // Rows per title listing page; 0 keeps the default of 50. At most 1000.
    unsigned limit{};
    // U6: the notes that link to this note as hits, latest activity first and 50 at most, and
    // the notes it links to as Page targets. Nothing else is read.
    NoteId linksOf{};
    // U6, with notebook 0: only notes that hold a ribbon.
    bool ribbons{};
    // U6: only Page suggested, the notebook whose notes are most like this one.
    NoteId suggestFor{};
    // U6: only Page version, this version of the note versionOf against the note as last saved.
    NoteId versionOf{};
    std::int64_t version{};
};
struct Hit {
    NoteId note{}, notebook{};
    BlockId block{};
    std::string title, book;
    Cursor cursor;
    std::u16string excerpt{}, match{};
    int offset{};
    // Set by LibraryQuery::details. A list may later release a far row's snippet and clear it.
    bool detailed{};
    std::int64_t revision{};
    // With LibraryQuery::details: up to 140 UTF-16 units after the title, the
    // newest checkpoint time as SQLite UTC text (empty when none), and mark counts.
    std::u16string snippet{};
    std::string edited{};
    int ribbons{}, questions{};
    bool pinned{};
};
// A note that a link leads to (U6). gone: it was deleted forever.
struct LinkTarget {
    NoteId id{};
    std::string title{};
    bool trashed{}, gone{};
    bool operator==(const LinkTarget&) const = default;
};
// An earlier version of a note, to look at before restoring it (U6).
struct VersionPage {
    std::string title;
    Appearance look;
    Comparison comparison;
};
struct Page {
    std::vector<Notebook> books;
    std::vector<Hit> hits;
    bool more{};
    // With LibraryQuery::counts: live notes per notebook, notes in Trash, and all live notes.
    std::vector<std::pair<NoteId,int>> counts;
    int trashed{}, total{};
    int due{};  // Questions due for review (U5).
    int marked{};  // Live notes with a ribbon (U6).
    std::vector<LinkTarget> targets;
    NoteId suggested{};  // With LibraryQuery::suggestFor; 0 when nothing is alike.
    std::optional<VersionPage> version{};  // Empty when the version or the note is gone.
};
// Note info (U4): when a note was first and last saved, and how many versions it keeps.
struct NoteFacts {
    std::string created, edited;  // SQLite UTC text; empty when the note has no revision yet.
    int versions{};
};
NoteFacts noteFacts(const std::filesystem::path& directory, NoteId note);
// One note as last saved, read without the writer (U6: copying a note from its row). Nothing
// when it is gone or in Trash.
std::optional<Note> readNote(const std::filesystem::path& directory, NoteId note);

// Whether a note is pinned to the top of its notebook (U6).
bool notePinned(const std::filesystem::path& directory, NoteId note);

// The notebook for Today, and the note there with this title (U6). notebook is 0 when neither the
// preferred notebook nor one with this name exists; note is 0 when there is no such live note.
struct TodayNote {
    NoteId notebook{}, note{};
    Appearance defaults;
};
TodayNote findToday(const std::filesystem::path& directory, NoteId preferred, const std::string& name,
                    const std::string& title);

// The notes of ids that are not in Trash, in that order, at most limit of them (U6). fill adds the
// notes used last when there are fewer. Only note, notebook, title and book are set.
std::vector<Hit> liveNotes(const std::filesystem::path& directory, const std::vector<NoteId>& ids, std::size_t limit,
                           bool fill);

// Sort Inbox (U6): the live notes in Inbox in their listed order, and every notebook.
struct InboxItem {
    NoteId note{};
    std::int64_t position{};
    std::string title;
};
struct InboxQueue {
    std::vector<InboxItem> notes;
    std::vector<Notebook> books;
};
InboxQueue inboxQueue(const std::filesystem::path& directory);
// One Inbox note to look at. text starts after the line the title came from, and stops after about
// 20,000 characters (more). found is false when the note is no longer in Inbox.
struct InboxCard {
    bool found{}, pinned{}, more{};
    std::string title, edited, source;
    std::u16string text;
    Appearance look;
};
InboxCard inboxCard(const std::filesystem::path& directory, NoteId note);

// Where a link leads now.
LinkTarget linkTarget(const std::filesystem::path& directory, NoteId note);

using Progress = std::function<void(int scanned, int found)>;
Page browse(const std::filesystem::path& directory, const LibraryQuery& query,
            const std::function<bool()>& cancelled = {}, const Progress& progress = {});
}
