#include "store.h"
#include "document_store.h"
#include "library_file.h"
#include "migration.h"
#include "note_store.h"
#include "sqlite.h"

#include <algorithm>

namespace paperly {
namespace {
std::string utf8Path(const std::filesystem::path& path) {
    const auto name = path.u8string();
    return reinterpret_cast<const char*>(name.c_str());
}

void ensureDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        throw StoreError(error == std::errc::no_space_on_device ? StoreProblem::full : StoreProblem::access);
    }
}
}

Store::Store(const std::filesystem::path& directory) {
    ensureDirectory(directory);
    auto database = sql::open(activeLibraryFile(utf8Path(directory)), SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
    initializeLibrary(database.get());
    db_ = database.release();
}

Store::~Store() { sqlite3_close(db_); }

std::optional<Note> Store::load(NoteId id) {
    Note note;
    if (!loadNote(db_, id, note)) return std::nullopt;
    return note;
}

std::vector<NoteLink> Store::inbox(unsigned offset, bool trashed) {
    if (trashed) purgeTrash(db_, false);
    return listInbox(db_, offset, trashed);
}

Note Store::save(const Note& snapshot, const std::string& batch, CommitTiming* timing) {
    return saveNote(db_, snapshot, batch, false, timing);
}

Appearance Store::defaults(NoteId notebook) {
    sql::Statement read(db_, "SELECT appearance FROM notebooks WHERE id=?");
    read.bind(1, notebook);
    if (!read.next()) throw StoreError(StoreProblem::invalid);
    const auto value = decodeAppearance(read.string(0));
    if (!value) throw StoreError(StoreProblem::invalid);
    return *value;
}

void Store::setDefaults(NoteId notebook, const Appearance& value) {
    sql::Statement write(db_, "UPDATE notebooks SET appearance=? WHERE id=?");
    write.bind(1, encodeAppearance(value));
    write.bind(2, notebook);
    write.next();
    if (sqlite3_changes(db_) != 1) throw StoreError(StoreProblem::invalid);
}

void Store::saveView(const Note& view) { paperly::saveView(db_, view); }

std::vector<RevisionInfo> Store::revisions(NoteId note) { return listRevisions(db_, note); }

std::optional<Note> Store::revision(NoteId note, std::int64_t revisionId) {
    Note snapshot;
    if (!loadRevision(db_, note, revisionId, snapshot)) return std::nullopt;
    return snapshot;
}

void Store::checkpoint(NoteId note) {
    sql::Transaction transaction(db_);
    checkpointNote(db_, note, true);
    transaction.commit();
}

Note Store::restoreVersion(NoteId note, std::int64_t revisionId, const std::string& batch) {
    return restoreNote(db_, note, revisionId, batch);
}

void Store::trash(NoteId note, bool trashed) { setTrashed(db_, note, trashed); }
void Store::emptyTrash() { purgeTrash(db_, true); }
void Store::purge(NoteId note) {
    sql::Statement remove(db_, "DELETE FROM notes WHERE id=? AND deleted_utc IS NOT NULL");
    remove.bind(1, note);
    remove.next();
    if (sqlite3_changes(db_) != 1) throw StoreError(StoreProblem::conflict);
}
bool Store::grade(NoteId note, const ReviewState& state) {
    validateReview(state);
    sql::Statement write(db_, "UPDATE anchors SET due_utc=?3,interval_days=?4,ease=?5,reviews=?6,lapses=?7 "
                              "WHERE note_id=?1 AND review_key=?2 AND question=1 AND reviews<?6");
    write.bind(1, note);
    bindReview(write, 2, state);
    write.next();
    return sqlite3_changes(db_) == 1;
}
void Store::rewordQuestion(NoteId note, std::int64_t key, const std::string& prompt) {
    sql::Transaction transaction(db_);
    Note current;
    if (!loadNote(db_, note, current)) throw StoreError(StoreProblem::conflict);
    const auto found = std::ranges::find_if(current.annotations,
        [key](const Annotation& a) { return a.question && a.review.key == key; });
    if (found == current.annotations.end()) throw StoreError(StoreProblem::conflict);
    checkpointNote(db_, note, false);
    found->label = prompt;
    saveDocument(db_, current);
    // A new revision number makes any stale editor copy of the note fail its save as a conflict.
    sql::Statement touch(db_, "UPDATE notes SET rev=rev+1 WHERE id=?");
    touch.bind(1, note);
    touch.next();
    transaction.commit();
}
void Store::backup(const std::filesystem::path& destination) { backupLibraryFile(db_, utf8Path(destination)); }

void Store::restore(const std::filesystem::path& directory, const std::filesystem::path& source) {
    ensureDirectory(directory);
    restoreLibraryFile(utf8Path(directory), utf8Path(source));
}
}
