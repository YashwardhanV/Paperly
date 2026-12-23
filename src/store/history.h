#pragma once

#include "note.h"

struct sqlite3;

namespace paperly {
struct RevisionInfo {
    std::int64_t id{};
    std::int64_t number{};
    std::string created;
    std::string title;
    std::int64_t characters{};  // Of the text, line breaks included.
};

std::vector<RevisionInfo> listRevisions(sqlite3* db, NoteId note);
bool loadRevision(sqlite3* db, NoteId note, std::int64_t revisionId, Note& result);
void checkpointNote(sqlite3* db, NoteId note, bool safety);
void rememberBatch(sqlite3* db, const std::string& batch, const Note& sent, const Note& saved);
bool replayBatch(sqlite3* db, const std::string& batch, Note& saved);
}
