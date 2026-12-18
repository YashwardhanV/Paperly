#include "note_store.h"
#include "document_store.h"
#include "history.h"
#include "sqlite.h"

namespace paperly {
using sql::Statement;
using sql::Transaction;

bool loadNote(sqlite3* db, NoteId id, Note& result) {
    Statement query(db, id == 0
        ? "SELECT id,rev,client_draft_id,derived_title FROM notes WHERE deleted_utc IS NULL ORDER BY activity DESC LIMIT 1"
        : "SELECT id,rev,client_draft_id,derived_title FROM notes WHERE id=? AND deleted_utc IS NULL");
    if (id != 0) query.bind(1, id);
    if (!query.next()) return false;
    Note note;
    note.id = query.number(0);
    note.revision = query.number(1);
    note.draft = query.string(2);
    note.title = query.string(3);
    loadDocument(db, note);
    result = std::move(note);
    return true;
}

std::vector<NoteLink> listInbox(sqlite3* db, unsigned offset, bool trashed) {
    Statement query(db, trashed
        ? "SELECT id,coalesce(manual_title,derived_title) FROM notes WHERE deleted_utc IS NOT NULL ORDER BY deleted_utc DESC,id DESC LIMIT 21 OFFSET ?"
        : "SELECT id,coalesce(manual_title,derived_title) FROM notes WHERE deleted_utc IS NULL ORDER BY activity DESC LIMIT 21 OFFSET ?");
    query.bind(1, offset);
    std::vector<NoteLink> result;
    while (query.next()) result.push_back({query.number(0), query.string(1)});
    return result;
}

Note saveNote(sqlite3* db, const Note& snapshot, const std::string& batch, bool safetyCheckpoint,
              CommitTiming* timing) {
    if (timing) *timing = {};
    Transaction transaction(db);
    Note saved = snapshot;
    bool replay{};
    {
        Statement current(db, "SELECT id,rev,last_batch_id,deleted_utc,notebook_id FROM notes WHERE client_draft_id=?");
        current.bind(1, snapshot.draft);
        if (current.next()) {
            if (!current.isNull(3)) throw StoreError(StoreProblem::conflict);
            saved.id = current.number(0);
            saved.notebook = current.number(4);
            saved.revision = current.number(1);
            replay = current.string(2) == batch;
            if (!replay && replayBatch(db, batch, saved)) {
                transaction.commit();
                return saved;
            }
            if (!replay && (snapshot.id != saved.id || snapshot.revision != saved.revision)) {
                throw StoreError(StoreProblem::conflict);
            }
        } else if (snapshot.id != 0) {
            throw StoreError(StoreProblem::conflict);
        }
    }
    if (replay) {
        if (!loadNote(db, saved.id, saved)) throw StoreError(StoreProblem::invalid);
        transaction.commit();
        return saved;
    }

    if (saved.id) checkpointNote(db, saved.id, safetyCheckpoint);
    {
        Statement write(db, R"sql(
            INSERT INTO notes (notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,manual_title,sort_key)
            VALUES (?4,?1,?2,1,?3,COALESCE((SELECT MAX(activity) FROM notes),0)+1,NULLIF(?5,''),
                    coalesce((SELECT max(sort_key) FROM notes WHERE notebook_id=?4),0)+1024)
            ON CONFLICT(client_draft_id) DO UPDATE SET
                derived_title=excluded.derived_title, manual_title=excluded.manual_title, rev=notes.rev+1,
                last_batch_id=excluded.last_batch_id, activity=excluded.activity
            RETURNING id,rev
        )sql");
        write.bind(1, snapshot.draft);
        write.bind(2, snapshot.title);
        write.bind(3, batch);
        write.bind(4, saved.notebook);
        write.bind(5, snapshot.manualTitle);
        if (!write.next()) throw StoreError(StoreProblem::invalid);
        saved.id = write.number(0);
        saved.revision = write.number(1);
        // Step to completion so deferred SQLite errors reach the caller before COMMIT.
        write.next();
    }
    saveDocument(db, saved);
    rememberBatch(db, batch, snapshot, saved);
    if (timing) timing->begin = std::chrono::steady_clock::now();
    transaction.commit();
    if (timing) timing->end = std::chrono::steady_clock::now();
    return saved;
}

Note restoreNote(sqlite3* db, NoteId id, std::int64_t revisionId, const std::string& batch) {
    Note current, snapshot;
    if (!loadNote(db, id, current) || !loadRevision(db, id, revisionId, snapshot)) {
        throw StoreError(StoreProblem::conflict);
    }
    snapshot.revision = current.revision;
    return saveNote(db, snapshot, batch, true);
}

void setTrashed(sqlite3* db, NoteId id, bool trashed) {
    Statement update(db, trashed
        ? "UPDATE notes SET deleted_utc=datetime('now') WHERE id=? AND deleted_utc IS NULL"
        : "UPDATE notes SET deleted_utc=NULL WHERE id=? AND deleted_utc IS NOT NULL");
    update.bind(1, id);
    update.next();
    if (sqlite3_changes(db) != 1) throw StoreError(StoreProblem::conflict);
}

void purgeTrash(sqlite3* db, bool all) {
    sql::execute(db, all ? "DELETE FROM notes WHERE deleted_utc IS NOT NULL"
                        : "DELETE FROM notes WHERE deleted_utc < datetime('now','-30 days')");
}
}
