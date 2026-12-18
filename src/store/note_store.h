#pragma once

#include "note.h"

#include <chrono>
#include <vector>

struct sqlite3;

namespace paperly {
struct CommitTiming {
    std::chrono::steady_clock::time_point begin{}, end{};
};

bool loadNote(sqlite3* db, NoteId id, Note& result);
std::vector<NoteLink> listInbox(sqlite3* db, unsigned offset, bool trashed = false);
Note saveNote(sqlite3* db, const Note& snapshot, const std::string& batch, bool safetyCheckpoint = false,
              CommitTiming* timing = nullptr);
Note restoreNote(sqlite3* db, NoteId id, std::int64_t revisionId, const std::string& batch);
void setTrashed(sqlite3* db, NoteId id, bool trashed);
void purgeTrash(sqlite3* db, bool all);
}
