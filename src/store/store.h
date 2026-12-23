#pragma once

#include "history.h"
#include "library.h"
#include "store_error.h"

#include <filesystem>
#include <optional>
#include <vector>

struct sqlite3;

namespace paperly {
struct CommitTiming;
class Store {
public:
    explicit Store(const std::filesystem::path& directory);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    std::optional<Note> load(NoteId id = 0);
    std::vector<NoteLink> inbox(unsigned offset, bool trashed = false);
    Note save(const Note& snapshot, const std::string& batch, CommitTiming* timing = nullptr);
    Appearance defaults(NoteId notebook = 1);
    std::vector<Notebook> notebooks();  // In their listed order, Inbox first.
    void setDefaults(NoteId notebook, const Appearance& value);
    // inverse, when given, is what undoes a move or the removal of a notebook (U7); others leave it empty.
    NoteId organize(NoteId note, const LibraryChange& change, std::optional<LibraryChange>* inverse = nullptr);
    void saveView(const Note& view);
    std::vector<RevisionInfo> revisions(NoteId note);
    std::optional<Note> revision(NoteId note, std::int64_t revisionId);
    void checkpoint(NoteId note);
    Note restoreVersion(NoteId note, std::int64_t revisionId, const std::string& batch);
    void trash(NoteId note, bool trashed);
    void emptyTrash();
    // Deletes one note in Trash permanently.
    void purge(NoteId note);
    // Records a grade without a new revision. False when the question is gone or has a newer grade.
    bool grade(NoteId note, const ReviewState& state);
    // Changes a question's prompt in a note that is not open in the editor.
    void rewordQuestion(NoteId note, std::int64_t key, const std::string& prompt);
    void backup(const std::filesystem::path& destination);
    static void restore(const std::filesystem::path& directory, const std::filesystem::path& source);

private:
    sqlite3* db_{};
};
}
