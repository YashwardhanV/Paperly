#include "document_store.h"
#include "editor_document.h"
#include "session.h"
#include "history.h"
#include "library_file.h"
#include "migration.h"
#include "note_store.h"
#include "sqlite.h"
#include "../src/win/platform.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <random>
#include <vector>

using namespace paperly;
using sql::Statement;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

Database open(const std::string& name, int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) {
    sqlite3* raw{};
    const int result = sqlite3_open_v2(name.c_str(), &raw, flags, nullptr);
    Database db(raw, sqlite3_close);
    sql::check(result);
    return db;
}

class TestFile {
public:
    TestFile() {
        std::uint64_t token{};
        sqlite3_randomness(static_cast<int>(sizeof(token)), &token);
        name = "paperly-migration-" + std::to_string(token) + ".sqlite3";
    }
    ~TestFile() {
        std::remove(name.c_str());
        std::remove((name + "-wal").c_str());
        std::remove((name + "-shm").c_str());
        std::remove((name + ".v1-backup").c_str());
        std::remove((name + ".v2-backup").c_str());
        std::remove((name + ".v3-backup").c_str());
        std::remove((name + ".v4-backup").c_str());
        std::remove((name + ".v5-backup").c_str());
    }
    TestFile(const TestFile&) = delete;
    TestFile& operator=(const TestFile&) = delete;
    std::string name;
};

class TestDirectory {
public:
    TestDirectory() {
        TestFile token;
        name = token.name + "-library";
        require(CreateDirectoryA(name.c_str(), nullptr) != 0, "Could not create a restore fixture directory");
    }
    ~TestDirectory() {
        WIN32_FIND_DATAA entry{};
        const auto files = FindFirstFileA((name + "\\*").c_str(), &entry);
        if (files != INVALID_HANDLE_VALUE) {
            do {
                if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    DeleteFileA((name + "\\" + entry.cFileName).c_str());
                }
            } while (FindNextFileA(files, &entry));
            FindClose(files);
        }
        RemoveDirectoryA(name.c_str());
    }
    TestDirectory(const TestDirectory&) = delete;
    TestDirectory& operator=(const TestDirectory&) = delete;
    std::string name;
};

std::int64_t number(sqlite3* db, const char* sql) {
    Statement query(db, sql);
    require(query.next(), "Expected a scalar SQLite result");
    return query.number(0);
}

std::vector<std::string> rows(sqlite3* db, const char* sql) {
    Statement query(db, sql);
    std::vector<std::string> result;
    while (query.next()) result.push_back(query.string(0));
    return result;
}

std::vector<std::string> inbox(sqlite3* db) {
    return rows(db, R"sql(
        SELECT id || ':' || notebook_id || ':' || client_draft_id || ':' || hex(body_utf8) || ':' ||
               derived_title || ':' || rev || ':' || last_batch_id || ':' || caret_u16 || ':' ||
               first_visible_line || ':' || activity
        FROM notes ORDER BY activity DESC
    )sql");
}

// The parent terminates the child while this operation is paused in its transaction.
HANDLE crashSignal{};
[[noreturn]] void pauseAtCrashPoint() {
    SetEvent(crashSignal);
    Sleep(30000);
    std::abort();
}

int stopInsideMigration(void* count, int action, const char*, const char*, const char*, const char*) {
    if (action == SQLITE_ALTER_TABLE && ++*static_cast<int*>(count) == 2) pauseAtCrashPoint();
    return SQLITE_OK;
}

int registerRestoreCrash(sqlite3* db, char**, const sqlite3_api_routines*) {
    const char* filename = sqlite3_db_filename(db, "main");
    if (!filename) return SQLITE_OK;
    const std::string path = filename;
    const auto name = path.substr(path.find_last_of("\\/") + 1);
    static int alterCount{};
    if (name.compare(0, 8, "restore-") == 0) {
        return sqlite3_set_authorizer(db, stopInsideMigration, &alterCount);
    }
    return SQLITE_OK;
}

void crashingChild(const std::string& mode, const std::string& path, const char* event, const char* source) {
    Handle signal(OpenEventA(EVENT_MODIFY_STATE, FALSE, event));
    require(static_cast<bool>(signal), "Could not open the crash signal");
    crashSignal = signal.get();
    if (mode == "restore" || mode == "restored") {
        if (mode == "restore") {
            void (*entry)(){};
            const auto callback = &registerRestoreCrash;
            static_assert(sizeof(entry) == sizeof(callback), "SQLite extension pointer sizes must match");
            std::memcpy(&entry, &callback, sizeof(entry));
            sql::check(sqlite3_auto_extension(entry));
        }
        restoreLibraryFile(path, source);
        if (mode == "restored") pauseAtCrashPoint();
    } else {
        const auto db = open(path);
        int alters{};
        if (mode == "migration") {
            sql::check(sqlite3_set_authorizer(db.get(), stopInsideMigration, &alters));
            initializeLibrary(db.get());
        } else {
            initializeLibrary(db.get());
            Note note;
            require(loadNote(db.get(), 0, note), "Crash fixture has no note");
            note.body = "Committed text after restart 📝";
            if (mode == "before") sqlite3_commit_hook(db.get(), +[](void*) -> int { pauseAtCrashPoint(); }, nullptr);
            saveNote(db.get(), note, "crash-batch");
            if (mode == "after") pauseAtCrashPoint();
        }
    }
    throw std::runtime_error("Child did not reach the crash point");
}

void crashAt(const std::string& mode, const std::string& path, const std::string& source = "unused") {
    const TestFile token;
    const std::string event = "Local\\" + token.name;
    Handle signal(CreateEventA(nullptr, TRUE, FALSE, event.c_str()));
    require(static_cast<bool>(signal), "Could not create the crash signal");
    std::wstring executable(32768, L'\0');
    const auto copied = GetModuleFileNameW(nullptr, &executable[0], static_cast<DWORD>(executable.size()));
    require(copied > 0 && copied < executable.size(), "Could not locate the crash test executable");
    executable.resize(copied);
    const auto args = " --crash " + mode + " " + path + " " + event + " " + source;
    std::wstring command = L"\"" + executable + L"\"" + std::wstring(args.begin(), args.end());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    require(CreateProcessW(executable.c_str(), &command[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                           &startup, &process) != 0, "Could not start the crash-test child");
    Handle child(process.hProcess);
    Handle thread(process.hThread);
    const HANDLE wait[]{signal.get(), child.get()};
    const auto reached = WaitForMultipleObjects(2, wait, FALSE, 12000);
    if (reached != WAIT_OBJECT_0 + 1) {
        TerminateProcess(child.get(), 99);
        require(WaitForSingleObject(child.get(), 5000) == WAIT_OBJECT_0, "Could not terminate the crash-test child");
    }
    require(reached == WAIT_OBJECT_0, ("Child did not reach crash point " + mode).c_str());
}

void verifyCrashes(const std::string& fixture) {
    const TestFile staged, original, archive;
    const TestDirectory restore;
    {
        const auto db = open(staged.name);
        sql::execute(db.get(), fixture.c_str());
    }
    crashAt("migration", staged.name);
    {
        const auto db = open(staged.name);
        require(number(db.get(), "PRAGMA user_version") == 1 && inbox(db.get()).size() == 4 &&
                number(db.get(), "SELECT count(*) FROM sqlite_schema WHERE name='blocks'") == 0,
                "A killed upgrade left a partial schema");
        initializeLibrary(db.get());
        require(number(db.get(), "PRAGMA user_version") == libraryVersion, "Interrupted upgrade could not be retried");
    }
    Note baseline{0, 0, "crash", "Before the crash", "Before the crash"};
    {
        const auto db = open(original.name);
        initializeLibrary(db.get());
        baseline = saveNote(db.get(), baseline, "baseline");
    }
    crashAt("before", original.name);
    {
        const auto db = open(original.name);
        Note note;
        require(loadNote(db.get(), baseline.id, note) && note.body == baseline.body && note.revision == baseline.revision,
                "A killed uncommitted save changed the note");
    }
    crashAt("after", original.name);
    {
        const auto db = open(original.name);
        const auto replay = saveNote(db.get(), baseline, "crash-batch");
        require(replay.revision == baseline.revision + 1 && replay.body == "Committed text after restart 📝",
                "A commit before acknowledgement did not survive restart and replay");
        backupLibraryFile(db.get(), archive.name);
    }
    {
        const auto db = open(activeLibraryFile(restore.name));
        initializeLibrary(db.get());
        saveNote(db.get(), Note{0, 0, "old-library", "Keep this library", "Old library"}, "start");
    }
    crashAt("restore", restore.name, staged.name + ".v1-backup");
    {
        const auto db = open(activeLibraryFile(restore.name));
        Note note;
        require(loadNote(db.get(), 0, note) && note.body == "Keep this library",
                "A crash before restore publication changed the active library");
    }
    crashAt("restored", restore.name, staged.name + ".v1-backup");
    {
        const auto db = open(activeLibraryFile(restore.name));
        const auto prior = open(restore.name + "\\notes.sqlite3");
        Note current, previous;
        require(loadNote(db.get(), 0, current) && current.id == 41 && loadNote(prior.get(), 0, previous) &&
                previous.body == "Keep this library", "The restored or previous library was lost after publication");
    }
    restoreLibraryFile(restore.name, archive.name);
    const auto db = open(activeLibraryFile(restore.name));
    Note current;
    require(loadNote(db.get(), 0, current) && current.body == "Committed text after restart 📝",
            "An exported current-version backup could not be restored");
    const auto selected = activeLibraryFile(restore.name);
    const TestFile newer;
    {
        const auto unsupported = open(newer.name);
        sql::execute(unsupported.get(), "PRAGMA user_version=99");
    }
    try {
        restoreLibraryFile(restore.name, newer.name);
        throw std::runtime_error("A newer backup was restored");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::invalid, "Unsupported restore was classified incorrectly");
    }
    require(activeLibraryFile(restore.name) == selected, "A rejected restore changed the active library");
}

void verifyLibraryValidation() {
    const TestDirectory library;
    const TestFile archive;
    {
        const auto db = open(archive.name);
        initializeLibrary(db.get());
        const auto note = saveNote(db.get(), Note{0, 0, "valid", "Keep me 📝", "Keep me"}, "create");
        const auto deleted = saveNote(db.get(), Note{0, 0, "deleted", "Trash", "Trash"}, "delete");
        setTrashed(db.get(), deleted.id, true);
        require(note.id == 1 && deleted.id == 2, "Unexpected validation fixture IDs");
    }
    restoreLibraryFile(library.name, archive.name);
    const auto selected = activeLibraryFile(library.name);
    for (const auto damage : {
        "UPDATE blocks SET kind='unknown' WHERE note_id=1",
        "UPDATE blocks SET align='unknown' WHERE note_id=2",
        "UPDATE notes SET appearance='3211' WHERE id=2",
        "UPDATE notebooks SET appearance='0077'",
        "UPDATE notes SET source=CAST(X'FF' AS TEXT) WHERE id=1",
        "DELETE FROM view_state WHERE note_id=1",
        "UPDATE view_state SET caret_u16=999 WHERE note_id=2",
        "DELETE FROM block_identities WHERE note_id=1",
        "UPDATE blocks SET text_utf8=CAST(X'FF' AS TEXT) WHERE note_id=1",
        "UPDATE blocks SET text_utf8='two' || char(10) || 'lines' WHERE note_id=2",
        "UPDATE notes SET derived_title=CAST(X'FF' AS TEXT) WHERE id=1",
        "INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(1,0,999,0,'bad')"
    }) {
        const TestFile broken;
        {
            const auto source = open(archive.name, SQLITE_OPEN_READONLY);
            const auto db = open(broken.name);
            backupDatabase(source.get(), db.get(), libraryVersion);
            sql::execute(db.get(), damage);
            require(rows(db.get(), "PRAGMA integrity_check") == std::vector<std::string>{"ok"} &&
                    rows(db.get(), "PRAGMA foreign_key_check").empty(), "Fixture failed SQLite validation");
        }
        try {
            restoreLibraryFile(library.name, broken.name);
            throw std::runtime_error(std::string("Published an invalid backup after: ") + damage);
        } catch (const StoreError& error) {
            require(error.problem == StoreProblem::invalid, "Invalid document was classified incorrectly");
        }
        require(activeLibraryFile(library.name) == selected, "A damaged backup replaced the active library");
    }
    const auto active = open(selected);
    Note note;
    require(loadNote(active.get(), 0, note) && note.body == "Keep me 📝", "Restore lost the original text");
}

void verifySession() {
    Session session;
    session.edit();
    require(session.plan(false, false, true, true) == SavePlan::content, "Missed dirty generation");
    const auto sent = session.generation();
    session.edit();
    require(session.request(Action::quick) && !session.request(Action::close), "Lost the pending switch");
    require(session.plan(false, true, true, true) == SavePlan::wait, "Switched before save completed");
    session.acknowledge(sent);
    require(session.needsFlush() && session.dirty() && session.plan(false, false, true, true) == SavePlan::content,
            "Delayed save cleared new typing");
    session.acknowledge(session.generation());
    session.acknowledge(sent);
    require(session.plan(false, false, true, true) == SavePlan::proceed && session.take() == Action::quick,
            "Did not release switch after the latest save");
    require(session.plan(false, false, true, false) == SavePlan::position, "Position change became an edit");
    session.resetDocument();
    require(session.plan(true, true, false, true) == SavePlan::wait &&
            session.plan(false, false, false, true) == SavePlan::content && session.explicitSave(),
            "Lost explicit save during initialization");
}

void verifyStartupGuards() {
    for (const auto schema : {
        "CREATE TABLE unrelated(id INTEGER)",
        "PRAGMA user_version=3; CREATE TABLE notes(id INTEGER)",
        "PRAGMA user_version=99"
    }) {
        const TestFile file;
        const auto db = open(file.name);
        sql::execute(db.get(), schema);
        const auto before = rows(db.get(), "SELECT sql FROM sqlite_schema");
        const auto version = number(db.get(), "PRAGMA user_version");
        try {
            initializeLibrary(db.get());
            throw std::runtime_error("Opened an unrelated or unsupported database for writes");
        } catch (const StoreError& error) {
            require(error.problem == StoreProblem::invalid, "Unsupported startup was classified incorrectly");
        }
        require(rows(db.get(), "SELECT sql FROM sqlite_schema") == before &&
                number(db.get(), "PRAGMA user_version") == version &&
                rows(db.get(), "PRAGMA journal_mode").front() == "delete",
                "Rejected startup modified the original database");
    }
}

void verifyViewSaves() {
    const TestFile file;
    const auto db = open(file.name);
    initializeLibrary(db.get());
    const auto saved = saveNote(db.get(), Note{0, 0, "reader", "📝\nsecond", "Original"}, "first");
    saveNote(db.get(), Note{0, 0, "another", "Later", "Later"}, "next");
    Note view{saved.id, saved.revision, saved.draft, {}, {}, 5, 0, 3};
    saveView(db.get(), view);
    Note latest;
    require(loadNote(db.get(), 0, latest) && latest.id == saved.id && latest.body == saved.body &&
            latest.title == saved.title && latest.blocks == saved.blocks && latest.revision == saved.revision &&
            latest.caret == 5 && latest.firstVisible == 3 && listRevisions(db.get(), saved.id).empty() &&
            number(db.get(), "SELECT count(*) FROM batch_receipts") == 2,
            "Saving a reading position changed content, replay or history");

    latest.body += " edit";
    latest.caret = 6;
    const auto newer = saveNote(db.get(), latest, "edit");
    try {
        saveView(db.get(), view);
        throw std::runtime_error("A stale view overwrote the new caret");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::conflict, "Stale view was classified incorrectly");
    }
    require(loadNote(db.get(), saved.id, latest) && latest.caret == newer.caret && latest.body == newer.body,
            "Rejected position update changed the newer note");
    for (int test = 0; test < 3; ++test) {
        auto invalid = latest;
        if (test == 0) invalid.body.push_back('\0');
        if (test == 1) invalid.body.push_back('\r');
        if (test == 2) invalid.title.assign(1, static_cast<char>(0xff));
        try {
            saveNote(db.get(), invalid, "unreadable");
            throw std::runtime_error("Saved a note the editor could not reopen");
        } catch (const StoreError& error) {
            require(error.problem == StoreProblem::invalid, "Unreadable text was classified incorrectly");
        }
    }
    require(loadNote(db.get(), saved.id, latest) && latest.revision == newer.revision && latest.body == newer.body,
            "Rejected text changed the committed note");
}

void downgradeToFive(sqlite3* db) {
    sql::execute(db, R"sql(
        DROP INDEX notes_pinned; DROP INDEX anchors_due; DROP INDEX spans_link;
        ALTER TABLE notes DROP COLUMN pinned_utc; ALTER TABLE revisions DROP COLUMN review;
        ALTER TABLE anchors DROP COLUMN review_key; ALTER TABLE anchors DROP COLUMN due_utc;
        ALTER TABLE anchors DROP COLUMN interval_days; ALTER TABLE anchors DROP COLUMN ease;
        ALTER TABLE anchors DROP COLUMN reviews; ALTER TABLE anchors DROP COLUMN lapses;
        DELETE FROM migrations WHERE version=6;
        PRAGMA user_version=5;
    )sql");
}

void downgradeToFour(sqlite3* db) {
    downgradeToFive(db);
    sql::execute(db, R"sql(
        DROP TRIGGER block_ai; DROP TRIGGER block_ad; DROP TRIGGER block_au;
        DROP TRIGGER title_ai; DROP TRIGGER title_ad; DROP TRIGGER title_au;
        DROP VIEW titles; DROP TABLE block_fts; DROP TABLE title_fts; DROP TABLE anchors;
        DROP INDEX notes_order; DROP INDEX notes_tail;
        ALTER TABLE notes DROP COLUMN manual_title; ALTER TABLE notes DROP COLUMN sort_key;
        ALTER TABLE notebooks DROP COLUMN sort_key;
        ALTER TABLE revisions DROP COLUMN manual_title; ALTER TABLE revisions DROP COLUMN annotations;
        DELETE FROM migrations WHERE version=5;
        PRAGMA user_version=4;
    )sql");
}

Note studyNote() {
    Note note{0, 0, "study", "Heap\nA tree in an array\nParent is (i-1)/2", "Heap"};
    note.annotations = {{5, true, "What is a heap?"}, {0, false, "Mark"}, {24, true, "Where is the parent?"},
                        {-1, true, "Lost question", u"gone"}};
    return note;
}

ReviewState stateAfter(ReviewState state, int reviews) {
    state.reviews = reviews;
    state.due = "2026-12-01 00:00:00";
    state.interval = 3 * reviews;
    state.ease = 2.6;
    state.lapses = 1;
    return state;
}

void verifyVersionFive() {
    const TestFile file, killed;
    std::vector<Annotation> marks;
    NoteId id{};
    for (const auto* name : {&file, &killed}) {
        const auto db = open(name->name);
        initializeLibrary(db.get());
        auto saved = saveNote(db.get(), studyNote(), "first");
        saved.body += "!";
        saved = saveNote(db.get(), saved, "second");
        marks = saved.annotations;
        id = saved.id;
        downgradeToFive(db.get());
    }
    // A kill between the ALTER statements leaves v5, and the next start finishes the upgrade.
    crashAt("migration", killed.name);
    for (const auto* name : {&file, &killed}) {
        const auto db = open(name->name);
        require(number(db.get(), "PRAGMA user_version") == 5 &&
                number(db.get(), "SELECT count(*) FROM pragma_table_info('notes') WHERE name='pinned_utc'") == 0,
                "A killed v5 upgrade left a partial schema");
        initializeLibrary(db.get());
        const auto backup = open(name->name + ".v5-backup", SQLITE_OPEN_READONLY);
        require(number(backup.get(), "PRAGMA user_version") == 5 &&
                number(backup.get(), "SELECT count(*) FROM anchors") == 4, "Missing v5 backup");
        Note loaded;
        require(loadNote(db.get(), id, loaded) && loaded.annotations.size() == 4, "v5 upgrade lost marks");
        for (std::size_t i = 0; i < marks.size(); ++i) {
            const auto& a = loaded.annotations[i];
            require(a.at == marks[i].at && a.question == marks[i].question && a.label == marks[i].label &&
                    a.context == marks[i].context && (a.review.key != 0) == a.question && !a.review.reviews &&
                    a.review.ease == 2.5, "v5 upgrade changed a mark or gave a question no review key");
        }
        require(loaded.annotations[0].review.key != loaded.annotations[2].review.key, "Review keys repeat");
        // A revision from before v6 has no review state, so its questions keep theirs by prompt.
        auto graded = loaded;
        graded.annotations[2].review = stateAfter(graded.annotations[2].review, 2);
        graded = saveNote(db.get(), graded, "graded");
        const auto oldest = listRevisions(db.get(), id).back().id;
        const auto restored = restoreNote(db.get(), id, oldest, "restore");
        require(restored.annotations[2].review == graded.annotations[2].review &&
                restored.annotations[0].review == graded.annotations[0].review, "A v5 revision lost review state");
        require(number(db.get(), "SELECT max(version) FROM migrations") == libraryVersion, "v5 migration history");
    }
    // The previous release refuses a library newer than its own; so does this one.
    const auto db = open(file.name);
    sql::execute(db.get(), ("PRAGMA user_version=" + std::to_string(libraryVersion + 1)).c_str());
    try {
        initializeLibrary(db.get());
        throw std::runtime_error("Opened a newer library");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::invalid, "A newer library was classified incorrectly");
    }
}

void verifyReviews(sqlite3* db) {
    auto note = saveNote(db, studyNote(), "review-first");
    const auto first = note.annotations[0].review, third = note.annotations[2].review;
    require(first.key && third.key && first.key != third.key && !note.annotations[1].review.key, "Review keys");
    const auto stale = note;
    note.annotations[2].review = stateAfter(third, 3);
    note = saveNote(db, note, "review-grade");
    // An edit made from a copy taken before the grade: the review stays.
    auto edited = stale;
    edited.revision = note.revision;
    edited.body = "New first line\n" + edited.body;
    edited.blocks.clear();
    edited.styles.clear();
    for (auto& a : edited.annotations) if (a.at >= 0) a.at += 15;
    edited.annotations[2].label = "Where is the parent of i?";
    std::swap(edited.annotations[0], edited.annotations[2]);
    note = saveNote(db, edited, "review-edit");
    require(note.annotations[0].review == stateAfter(third, 3) && note.annotations[2].review == first,
            "A stale save moved or reset review state");
    // Detach and reattach.
    note.annotations[0].at = -1;
    note.annotations[0].context = u"Parent";
    note = saveNote(db, note, "review-detach");
    note.annotations[0].at = 0;
    note.annotations[0].context.clear();
    note = saveNote(db, note, "review-reattach");
    require(note.annotations[0].review.reviews == 3, "Detaching lost review state");
    // Undo and redo take back text and marks, never a grade.
    EditorDocument editor;
    editor.reset(u"Heap\nA tree", {}, {}, {}, {{5, true, "What?", {}, first}});
    TextRange selection{};
    editor.replace({0, 0}, u"x", {0, 0});
    const auto after = stateAfter(first, 4);
    require(editor.reviewed(after) && editor.annotations()[0].review == after && editor.undo(selection) &&
            editor.annotations()[0].review == after && editor.redo(selection) && editor.annotations()[0].review == after,
            "Undo took a review back");
    editor.annotate({0, 0}, 0, std::nullopt);
    require(!editor.reviewed(stateAfter(first, 5)) && editor.undo(selection) && editor.annotations()[0].review.reviews == 5,
            "Undoing a deleted question lost its newest review");
    // Restoring a version keeps the newer review and brings a deleted question back with its own.
    checkpointNote(db, note.id, true);
    const auto version = listRevisions(db, note.id).front().id;
    note.annotations[0].review = stateAfter(note.annotations[0].review, 6);
    note.annotations.erase(note.annotations.begin() + 2);
    note = saveNote(db, note, "review-delete");
    require(number(db, ("SELECT count(*) FROM anchors WHERE review_key=" + std::to_string(first.key)).c_str()) == 0,
            "Deleting a question left its review row");
    note = restoreNote(db, note.id, version, "review-restore");
    require(note.annotations.size() == 4 && note.annotations[0].review.reviews == 6 && note.annotations[2].review == first,
            "Version restore lost review state");
    setTrashed(db, note.id, true);
    setTrashed(db, note.id, false);
    Note loaded;
    require(loadNote(db, note.id, loaded) && loaded.annotations == note.annotations, "Trash changed review state");
    setTrashed(db, note.id, true);
    purgeTrash(db, true);
    require(number(db, "SELECT count(*) FROM anchors") == 0, "Purged note left review rows");
}

void verifyVersionFour() {
    const TestFile file;
    const auto db = open(file.name);
    initializeLibrary(db.get());
    auto saved = saveNote(db.get(), Note{0,0,"v4","Alpha\nBeta","Alpha"}, "first");
    downgradeToFour(db.get());
    initializeLibrary(db.get());
    const auto backup = open(file.name + ".v4-backup", SQLITE_OPEN_READONLY);
    require(number(backup.get(), "PRAGMA user_version") == 4, "Missing v4 backup");
    Note loaded;
    require(loadNote(db.get(), saved.id, loaded) && loaded.blocks == saved.blocks &&
        number(db.get(), "SELECT rowid FROM block_fts WHERE block_fts MATCH 'Beta'") == saved.blocks.back() &&
        number(db.get(), "SELECT rowid FROM title_fts WHERE title_fts MATCH 'Alpha'") == saved.id, "v4 backfill");
}

void verifyVersionThree() {
    const TestFile file;
    const auto db = open(file.name);
    initializeLibrary(db.get());
    auto note = saveNote(db.get(), Note{0, 0, "v3", "One\nTwo\n", "One", 4, 0, 4}, "first");
    note.title = "title";
    note = saveNote(db.get(), note, "later");
    downgradeToFour(db.get());
    sql::execute(db.get(), R"sql(
        ALTER TABLE notebooks DROP COLUMN appearance;
        ALTER TABLE notes DROP COLUMN appearance;
        ALTER TABLE notes DROP COLUMN source;
        ALTER TABLE revisions DROP COLUMN appearance;
        ALTER TABLE revisions DROP COLUMN source;
        ALTER TABLE revisions DROP COLUMN styles;
        DELETE FROM migrations WHERE version=4;
        PRAGMA user_version=3;
    )sql");
    initializeLibrary(db.get());
    const auto backup = open(file.name + ".v3-backup", SQLITE_OPEN_READONLY);
    require(number(backup.get(), "PRAGMA user_version") == 3, "The v3 migration backup is missing");
    Note loaded;
    require(loadNote(db.get(), note.id, loaded) && loaded.body == note.body && loaded.blocks == note.blocks &&
            loaded.styles.size() == 3 && !loaded.appearance, "The v3 upgrade changed text or style");
    loaded.styles.front().role = Role::code;
    saveNote(db.get(), loaded, "post-upgrade");
    const auto restored = restoreNote(db.get(), note.id, listRevisions(db.get(), note.id).front().id, "restore");
    require(restored.styles.front().role == Role::paragraph, "Older revision inherited newer formatting");
    require(restored.title == "One" && restored.body == note.body, "The v3 revision did not restore");
}

void verifyVersionTwo() {
    const TestFile file;
    const auto db = open(file.name);
    initializeLibrary(db.get());
    const auto saved = saveNote(db.get(), Note{0, 0, "v2", "One\nTwo\n", "One", 4, 0, 4}, "first");
    downgradeToFour(db.get());
    sql::execute(db.get(), R"sql(
        DROP TABLE batch_receipts; DROP TABLE revisions; DROP TABLE spans; DROP TABLE block_identities;
        DROP INDEX notes_trash; ALTER TABLE notes DROP COLUMN deleted_utc;
        ALTER TABLE notebooks DROP COLUMN appearance;
        ALTER TABLE notes DROP COLUMN appearance;
        ALTER TABLE notes DROP COLUMN source;
        DELETE FROM migrations WHERE version>=3;
        INSERT INTO migrations VALUES (2, CURRENT_TIMESTAMP);
        PRAGMA user_version=2;
    )sql");
    initializeLibrary(db.get());
    Note loaded;
    require(loadNote(db.get(), saved.id, loaded) && loaded.body == saved.body && loaded.blocks == saved.blocks &&
            loaded.caret == 4 && loaded.firstVisible == 4 &&
            number(db.get(), "SELECT count(*) FROM block_identities") == 3,
            "The intermediate v2 schema did not preserve the block identities and view on upgrade");
    const auto backup = open(file.name + ".v2-backup", SQLITE_OPEN_READONLY);
    require(number(backup.get(), "PRAGMA user_version") == 2, "The v2 migration backup is missing");
}

void verifyParagraphs(sqlite3* db) {
    require(number(db, "PRAGMA user_version") == libraryVersion, "Staging schema version was not applied");
    require(number(db, "SELECT count(*) FROM migrations") == libraryVersion, "Migration history was not preserved");
    require(number(db, "SELECT count(*) FROM view_state") == 4, "A note is missing view state");
    require(number(db, "SELECT count(*) FROM blocks") == 9, "Paragraph count changed");
    require(number(db, "SELECT count(*) FROM pragma_table_info('notes') WHERE name='body_utf8'") == 0,
            "Migrated notes still duplicate the block text");
    require(rows(db, "SELECT text_utf8 FROM blocks WHERE note_id=17 ORDER BY sort_key") ==
            std::vector<std::string>{"alpha", "📝हिंदी é\t  ", "", ""}, "Mixed-script text or final paragraphs changed");
    require(rows(db, "SELECT text_utf8 FROM blocks WHERE note_id=41 ORDER BY sort_key") ==
            std::vector<std::string>{"identical", "identical", ""}, "Duplicate paragraphs or final newline changed");
    require(rows(db, "SELECT text_utf8 FROM blocks WHERE note_id=82") ==
            std::vector<std::string>{" \t"}, "Whitespace-only note changed");
    require(rows(db, R"sql(
        SELECT view_state.note_id || ':' || sort_key || ':' || caret_u16 || ':' || legacy_first_visible_line
        FROM view_state JOIN blocks ON blocks.id=caret_block ORDER BY view_state.note_id
    )sql") == std::vector<std::string>{"17:2048:2:2", "41:3072:0:1", "82:1024:2:0", "90:1024:0:0"},
        "Caret did not become a valid block-local UTF-16 position");
    require(number(db, "SELECT count(*) FROM view_state WHERE first_visible_block IS NULL") == 4,
            "Legacy visual lines were treated as block numbers");
    require(rows(db, "SELECT id FROM notes ORDER BY activity DESC") ==
            std::vector<std::string>{"41", "17", "82", "90"}, "Inbox order changed");
}

void verifyMigratedNotes(sqlite3* upgraded, sqlite3* phaseOne) {
    constexpr auto metadata = R"sql(
        SELECT id || ':' || notebook_id || ':' || client_draft_id || ':' || derived_title ||
               ':' || rev || ':' || last_batch_id || ':' || activity
        FROM notes ORDER BY activity DESC
    )sql";
    require(rows(upgraded, metadata) == rows(phaseOne, metadata), "Migration changed Phase One metadata");

    Statement legacy(phaseOne, "SELECT id,body_utf8,caret_u16,first_visible_line FROM notes");
    while (legacy.next()) {
        Note note;
        require(loadNote(upgraded, legacy.number(0), note), "A migrated note could not be opened");
        const auto expectedCaret = legacy.number(0) == 90 ? 0 : legacy.number(2);
        require(note.body == legacy.string(1), "Joining ordered blocks changed the original body");
        require(note.caret == expectedCaret && note.firstLine == legacy.number(3) && note.firstVisible == -1,
                "Opening a migrated note changed its view");
    }
}

void verifyEdits(sqlite3* db) {
    const auto ids = "SELECT id FROM blocks WHERE note_id=17 ORDER BY sort_key";
    const auto original = rows(db, ids);
    Note note;
    require(loadNote(db, 17, note), "Could not open the note for editing");
    const auto originalBody = note.body;
    note.body.replace(0, 5, "al\npha");
    note.blocks.clear();
    note.caret = 9;
    note.firstVisible = 7;
    const auto split = saveNote(db, note, "split");
    const auto splitIds = rows(db, ids);
    require(splitIds.size() == 5 && splitIds[0] == original[0] &&
            std::equal(original.begin() + 1, original.end(), splitIds.begin() + 2),
        "Splitting a paragraph changed its left ID or its neighbors");

    note.body = "Conflicting replay";
    const auto replay = saveNote(db, note, "split");
    require(replay.body == split.body && replay.caret == 9 && replay.firstVisible == 7 &&
            replay.revision == split.revision && rows(db, ids) == splitIds,
        "Replaying a batch changed the revision, text, view, or block IDs");
    try {
        saveNote(db, note, "stale");
        throw std::runtime_error("A stale snapshot overwrote the latest revision");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::conflict, "Stale revision was classified incorrectly");
    }

    note = split;
    note.body = originalBody;
    note.blocks.clear();
    note.caret = 8;
    note.firstVisible = 6;
    const auto merged = saveNote(db, note, "merge");
    require(rows(db, ids) == original, "Merging paragraphs did not retain the left ID");
    require(loadNote(db, 17, note) && note.body == originalBody && note.revision == merged.revision &&
            note.caret == 8 && note.firstVisible == 6, "Merged note did not reopen with its persisted view");
    note.body.assign(1, static_cast<char>(0xff));
    note.blocks.clear();
    try {
        saveNote(db, note, "invalid");
        throw std::runtime_error("An invalid body was saved");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::invalid, "Invalid text was classified incorrectly");
    }
    require(loadNote(db, 17, note) && note.body == originalBody && note.revision == merged.revision,
            "A failed block write changed the note metadata");

    sql::check(sqlite3_set_authorizer(db, +[](void*, int action, const char* target, const char*, const char*, const char*) {
        return action == SQLITE_INSERT && std::strcmp(target, "view_state") == 0 ? SQLITE_DENY : SQLITE_OK;
    }, nullptr));
    note.body += " later edit";
    bool blocked{};
    try {
        saveNote(db, note, "blocked-view");
    } catch (const StoreError&) {
        blocked = true;
    }
    sql::check(sqlite3_set_authorizer(db, nullptr, nullptr));
    require(blocked && loadNote(db, 17, note) && note.body == originalBody && note.revision == merged.revision &&
            rows(db, ids) == original, "A failure after writing blocks left a partial save");
}

std::string utf8(const std::u16string& value) {
    if (value.empty()) return {};
    const std::wstring text(value.begin(), value.end());
    const auto length = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.c_str(), length, nullptr, 0, nullptr, nullptr);
    require(size != 0, "Reference model produced invalid UTF-16");
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.c_str(), length, &result[0], size, nullptr, nullptr);
    return result;
}

void verifySemanticEdits(sqlite3* db) {
    EditorDocument editor;
    editor.reset(u"aaaa\nsame\nsame\n", {}, {{1, 4, SpanKind::strong, "span:value"}});
    Note note{0, 0, "semantic", {}, "Semantic model", 0, 0, 0};
    auto persist = [&](const std::string& batch) {
        note.body = utf8(editor.text());
        note.blocks = editor.blocks();
        note.spans = editor.spans();
        const auto saved = saveNote(db, note, batch);
        editor.acknowledge(note.blocks, saved.blocks);
        note = saved;
    };
    persist("semantic-start");
    const auto original = editor.blocks();
    const auto reference = editor.text();
    require(editor.replace({7, 7}, u"\n", {7, 7}), "A split in a repeated paragraph was ignored");
    require(editor.blocks()[0] == original[0] && editor.blocks()[1] == original[1] &&
            editor.blocks()[2] < 0 && editor.blocks()[3] == original[2], "The edit moved the wrong repeated block");

    note.body = utf8(editor.text());
    note.blocks = editor.blocks();
    const auto dispatched = note;
    const auto first = saveNote(db, dispatched, "repeated-split");
    require(editor.replace({2, 2}, u"\n", {2, 2}), "The second split was ignored");
    editor.acknowledge(dispatched.blocks, first.blocks);
    note = first;
    persist("later-edit");
    Note reopened;
    require(loadNote(db, note.id, reopened) && reopened.body == utf8(editor.text()) &&
            reopened.blocks == editor.blocks() && reopened.spans.size() == 2 &&
            reopened.spans[0].start == 1 && reopened.spans[0].end == 2 &&
            reopened.spans[1].start == 3 && reopened.spans[1].end == 5,
        "Reopen changed the acknowledged blocks, later edit, or split span");
    const auto oldReceipt = saveNote(db, dispatched, "repeated-split");
    require(oldReceipt.revision == first.revision && oldReceipt.blocks == first.blocks,
            "Replaying an older batch changed its durable block mapping");
    const auto withSplits = editor.blocks();

    TextRange selection{3, 3};
    require(editor.undo(selection) && selection.start == 2 && editor.undo(selection) &&
            editor.text() == reference && editor.blocks() == original && editor.spans().size() == 1,
        "Undo did not restore the exact original text, identities, spans, and selection");
    persist("undo-both");
    require(editor.redo(selection) && editor.redo(selection) && editor.blocks() == withSplits,
            "Redo did not recover the retired block identities");
    persist("redo-both");
    require(loadNote(db, note.id, reopened) && reopened.blocks == withSplits,
            "Redo identities did not survive serialization");

    const auto history = listRevisions(db, note.id);
    require(!history.empty(), "No periodic revision was retained");
    const auto current = note.revision;
    const auto restored = restoreNote(db, note.id, history.back().id, "restore-version");
    require(restored.revision == current + 1 && restored.body == utf8(reference) && restored.blocks == original &&
            listRevisions(db, note.id).front().number == current, "Version restore lost its pre-restore checkpoint");

    setTrashed(db, note.id, true);
    require(!loadNote(db, note.id, reopened) && listInbox(db, 0, true).front().id == note.id,
            "A trashed note remained visible in the Inbox");
    setTrashed(db, note.id, false);
    require(loadNote(db, note.id, reopened) && reopened.body == restored.body,
            "Restoring from Trash changed the note");
    setTrashed(db, note.id, true);
    purgeTrash(db, true);
    require(listInbox(db, 0, true).empty() && listRevisions(db, note.id).empty(), "Empty Trash left note history behind");
}

void verifyWritingSurface(sqlite3* db) {
    EditorDocument editor;
    editor.reset(u"one\ntwo", {}, {{0, 3, SpanKind::strong, {}}, {4, 7, SpanKind::strong, {}}});
    require(editor.toggle({0,7}, SpanKind::strong) && editor.spans().empty(),
            "Reopened multiline formatting could not be removed");
    editor.reset(u"title\none\ntwo\n");
    const auto original = editor.blocks();
    editor.format({0,0}, {Role::title, Alignment::center}, true, true);
    editor.format({6,14}, {Role::list}, true, false);
    for (int i = 0; i < 10; ++i) editor.format({10,10}, {}, false, false, 1);
    require(editor.styles()[2].depth == 6 && editor.styles()[3] == BlockStyle{}, "List nesting escaped selection");
    editor.toggle({6,9}, SpanKind::strong);
    editor.toggle({7,8}, SpanKind::strong);
    require(editor.spans().size() == 2, "Partial unbold removed surrounding formatting");
    TextRange selection{};
    require(editor.undo(selection) && editor.marked({6,9}, SpanKind::strong), "Inline undo lost original span");
    const auto before = editor.styles();
    const TextRange range{6,13};
    editor.replace(range, u"if ok:\n\tgo()", range, false, Role::code);
    require(editor.styles()[1].role == Role::code && editor.styles()[2].role == Role::code &&
            editor.styles()[3].role == Role::paragraph, "Code changed surrounding blocks");
    const auto ids = editor.blocks();
    require(editor.undo(selection) && editor.styles() == before && editor.blocks() == original &&
            editor.marked({6,9}, SpanKind::strong), "Code paste was not one semantic transaction");
    require(editor.redo(selection) && editor.blocks() == ids, "Redo replaced pasted code identities");
    const auto code = editor.text();
    const auto styles = editor.styles();
    require(editor.indentCode({6,18}, false, selection) && editor.text() == u"title\n\tif ok:\n\t\tgo()\n" &&
            editor.blocks() == ids && editor.styles() == styles, "Indentation lost identity or changed non-code text");
    TextRange result;
    require(editor.indentCode(selection, true, result) && editor.text() == code && editor.blocks() == ids,
            "Code outdent changed the original text");
    editor.replace({7,7}, u"\n", {7,7});
    require(editor.styles()[2].role == Role::code && editor.undo(result) && editor.styles() == styles,
            "A split failed to inherit or undo the paragraph role");
    Note note{0, 0, "writing", utf8(editor.text()), "title", 0, 0};
    note.blocks = editor.blocks();
    note.styles = editor.styles();
    note.appearance = Appearance{Face::personal, Ink::blue, false, true, "Missing Font"};
    note.source = "https://example.test/notes?q=1";
    note.spans = {{0,5,SpanKind::highlight,{}}};
    const auto saved = saveNote(db, note, "style");
    Note loaded;
    require(loadNote(db, saved.id, loaded) && loaded.styles == note.styles && loaded.appearance == note.appearance &&
            loaded.source == note.source, "Reopen lost stored writing metadata");
    loaded.appearance.reset();
    loaded.styles[0] = {};
    loaded.source.clear();
    saveNote(db, loaded, "style-change");
    const auto restored = restoreNote(db, saved.id, listRevisions(db, saved.id).front().id, "style-restore");
    require(restored.styles == note.styles && restored.appearance == note.appearance && restored.source == note.source &&
            restored.spans.size() == 1, "Revision restore lost formatting or source");

    // Tasks (U6): 'task' with {"done":true}, through save, reopen, untick and version restore.
    Note list{0, 0, "tasks", "milk\neggs\nplain", "milk", 0, 0};
    list.styles = {{Role::task}, {Role::task, Alignment::end, 2, true}, {}};
    const auto kept = saveNote(db, list, "tasks-1");
    Note tasks;
    require(loadNote(db, kept.id, tasks) && tasks.styles == list.styles, "Reopen lost a task or its state");
    {
        Statement stored(db, "SELECT group_concat(kind||attr_json,' ') FROM (SELECT * FROM blocks WHERE note_id=? ORDER BY sort_key)");
        stored.bind(1, kept.id);
        require(stored.next() && stored.string(0) == "task{} task{\"done\":true} paragraph{}", "Tasks are stored in another form");
    }
    const auto identities = tasks.blocks;
    tasks.styles[0].done = true;
    tasks.styles[1].done = false;
    saveNote(db, tasks, "tasks-2");
    require(loadNote(db, kept.id, tasks) && tasks.styles[0].done && !tasks.styles[1].done && tasks.styles[1].depth == 2 &&
            tasks.blocks == identities, "Ticking a task lost its state or identity");
    const auto back = restoreNote(db, kept.id, listRevisions(db, kept.id).front().id, "tasks-restore");
    require(back.styles == list.styles && loadNote(db, kept.id, tasks) && tasks.styles == list.styles,
            "Version restore lost the state of a task");
    tasks.styles[2].done = true;
    bool refused{};
    try { saveNote(db, tasks, "tasks-3"); } catch (const StoreError&) { refused = true; }
    require(refused, "A plain paragraph was saved as done");
}

void verifyLargeHistory() {
    constexpr std::size_t budget = 4 * 1024 * 1024;
    constexpr int count = 10000, payload = 1024 * 1024 - count + 1;
    std::u16string fixture;
    for (int i = 0; i < count; ++i) {
        if (i) fixture += u'\n';
        const auto digits = std::to_string(10000 + i);
        std::u16string line(digits.begin() + 1, digits.end());
        line += u"\tहिंदी 📝 e\u0301 שלום ";
        line.append(payload / count + (i < payload % count) - utf8(line).size(), u'x');
        fixture += line;
    }
    require(utf8(fixture).size() == 1024 * 1024, "Invalid large-note fixture");
    EditorDocument editor;
    editor.reset();
    TextRange selection{};
    require(editor.replace({}, fixture, {}) && editor.blocks().size() == count && editor.undoBytes() <= budget,
            "Large-note paste exceeded history budget");
    const auto ids = editor.blocks();
    selection.start = selection.end = static_cast<int>(fixture.size());
    require(editor.undo(selection) && editor.text().empty() && editor.undoBytes() <= budget &&
            editor.redo(selection) && editor.text() == fixture && editor.blocks() == ids &&
            editor.undoBytes() <= budget, "Large-note history did not round trip within budget");
    for (int i = 0; i < 110; ++i) {
        require(editor.replace({0, 1}, i % 2 ? u"0" : u"1", {}) && editor.undoBytes() <= budget,
                "History retention failed under repeated edits");
    }
    int groups = 0;
    while (editor.undo(selection)) {
        ++groups;
        require(editor.undoBytes() <= budget, "Redo retention exceeded budget");
    }
    require(groups == 100 && editor.text() == fixture, "Expected the newest 100 undo groups");
}

void verifyRandomEdits(sqlite3* db) {
    EditorDocument editor;
    auto reference = std::u16string(u"📝same\nsame\nहिंदी e\u0301\n");
    editor.reset(reference);
    std::mt19937 random(59214);
    const std::vector<std::u16string> replacements{u"", u"a", u"\n", u"same\n", u"📝", u"हिंदी", u"e\u0301", u"\n\n"};
    Note note{0, 0, "randomized", {}, "Reference", 0, 0, 0};
    for (unsigned edit = 0; edit < 750; ++edit) {
        std::vector<int> boundaries;
        for (std::size_t i = 0; i < reference.size(); ++i) {
            if (reference[i] < 0xdc00 || reference[i] > 0xdfff) boundaries.push_back(static_cast<int>(i));
        }
        boundaries.push_back(static_cast<int>(reference.size()));
        const auto first = random() % boundaries.size();
        const auto last = first + random() % (boundaries.size() - first);
        const TextRange range{boundaries[first], boundaries[last]};
        const auto& inserted = replacements[random() % replacements.size()];
        const auto original = reference;
        const auto identities = editor.blocks();
        reference.replace(range.start, range.end - range.start, inserted);
        const bool changed = editor.replace(range, inserted, range);
        require(editor.text() == reference && changed == (original != reference), "Randomized edits diverged from the reference");
        if (changed && edit % 5 == 0) {
            auto selection = range;
            HistoryEdit delta;
            auto projected = reference;
            require(editor.undo(selection, &delta) && editor.text() == original && editor.blocks() == identities,
                    "Randomized undo changed the original text or block IDs");
            projected.replace(delta.replaced.start, delta.replaced.end - delta.replaced.start,
                              editor.text(), delta.replaced.start, delta.inserted);
            require(projected == original, "Incremental undo diverged from full text");
            require(editor.redo(selection, &delta) && editor.text() == reference, "Randomized redo changed the edited text");
            projected.replace(delta.replaced.start, delta.replaced.end - delta.replaced.start,
                              editor.text(), delta.replaced.start, delta.inserted);
            require(projected == reference, "Incremental redo diverged from full text");
        }
        if (edit % 13 == 0) {
            note.body = utf8(reference);
            note.blocks = editor.blocks();
            note.styles = editor.styles();
            note.caret = static_cast<int>(reference.size());
            const auto saved = saveNote(db, note, "random-" + std::to_string(edit));
            editor.acknowledge(note.blocks, saved.blocks);
            require(loadNote(db, saved.id, note) && note.body == saved.body && note.blocks == editor.blocks() &&
                    note.caret == static_cast<int>(reference.size()), "Randomized save diverged on reopen");
        }
        require(editor.undoBytes() <= 4 * 1024 * 1024, "Undo exceeded its retained allocation budget");
    }
    editor.reset();
    const std::u16string large(2 * 1024 * 1024, u'x');
    TextRange selection{};
    require(editor.replace({}, large, {}) && editor.undo(selection) && editor.text().empty() &&
            editor.undoBytes() <= 4 * 1024 * 1024, "A large paste had no bounded undo");
}

void run(const char* fixturePath) {
    std::ifstream file(fixturePath, std::ios::binary);
    require(static_cast<bool>(file), "Could not open the Phase One fixture");
    const std::string fixture{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

    const TestFile liveFile, backupFile, stagingFile, rejectedFile, newFile;
    const auto live = open(liveFile.name);
    sql::execute(live.get(), "PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0; PRAGMA foreign_keys=ON");
    sql::execute(live.get(), fixture.c_str());
    {
        const auto mainFileOnly = open("file:" + liveFile.name + "?immutable=1", SQLITE_OPEN_READONLY | SQLITE_OPEN_URI);
        require(number(mainFileOnly.get(), "PRAGMA user_version") == 0, "Fixture was checkpointed before backup");
    }
    const auto expected = inbox(live.get());
    {
        const auto backup = open(backupFile.name);
        backupPhaseOne(live.get(), backup.get());
        require(inbox(backup.get()) == expected, "Online backup missed committed WAL content");
    }
    // Edit the live library after the backup. Restore must see the saved snapshot.
    sql::execute(live.get(), "UPDATE notes SET derived_title='New live edit' WHERE id=17");
    const auto backup = open(backupFile.name, SQLITE_OPEN_READONLY);
    require(inbox(backup.get()) == expected, "Backup changed after newer writes");
    std::vector<std::string> blockIds;
    {
        const auto staging = open(stagingFile.name);
        backupPhaseOne(backup.get(), staging.get());
        require(inbox(staging.get()) == expected, "Restored v1 fixture changed notes");
        migratePhaseOne(staging.get());
        verifyParagraphs(staging.get());
        verifyMigratedNotes(staging.get(), backup.get());
        blockIds = rows(staging.get(), "SELECT id FROM blocks ORDER BY note_id,sort_key");
    }
    const auto reopened = open(stagingFile.name, SQLITE_OPEN_READONLY);
    verifyParagraphs(reopened.get());
    require(rows(reopened.get(), "SELECT id FROM blocks ORDER BY note_id,sort_key") == blockIds, "Block IDs changed on reopen");
    require(number(live.get(), "PRAGMA user_version") == 1 && number(backup.get(), "PRAGMA user_version") == 1,
            "Staged migration modified the live library or backup");

    const auto rejected = open(rejectedFile.name);
    try {
        backupPhaseOne(reopened.get(), rejected.get());
        throw std::runtime_error("A newer schema was accepted as Phase One");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::invalid, "Unsupported schema was classified incorrectly");
    }
    backupPhaseOne(backup.get(), rejected.get());
    sql::execute(rejected.get(), "UPDATE notes SET body_utf8=CAST(X'F09F' AS TEXT) WHERE id=90");
    try {
        initializeLibrary(rejected.get());
        throw std::runtime_error("Malformed UTF-8 was accepted");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::invalid, "Malformed UTF-8 was classified incorrectly");
    }
    require(number(rejected.get(), "PRAGMA user_version") == 1, "Failed migration advanced the schema");
    require(number(rejected.get(), "SELECT count(*) FROM sqlite_schema WHERE name IN ('blocks','view_state')") == 0,
            "Failed migration left a partial schema");
    require(number(rejected.get(), "SELECT count(*) FROM migrations") == 1, "Failed migration left a completion record");
    {
        const auto recovery = open(rejectedFile.name + ".v1-backup", SQLITE_OPEN_READONLY);
        require(inbox(recovery.get()) == inbox(rejected.get()), "Failed startup did not preserve its v1 backup");
    }

    const auto beforeLiveUpgrade = inbox(live.get());
    const auto blockedBackup = liveFile.name + ".v1-backup";
    require(CreateDirectoryA(blockedBackup.c_str(), nullptr) != 0, "Could not block the backup destination");
    bool blocked{};
    try {
        initializeLibrary(live.get());
    } catch (const StoreError& error) {
        blocked = error.problem == StoreProblem::access;
    }
    require(RemoveDirectoryA(blockedBackup.c_str()) != 0, "Could not release the backup destination");
    require(blocked && number(live.get(), "PRAGMA user_version") == 1 && inbox(live.get()) == beforeLiveUpgrade,
            "Startup upgraded the library without a published backup");

    initializeLibrary(live.get());
    verifyParagraphs(live.get());
    {
        const auto autoBackup = open(liveFile.name + ".v1-backup", SQLITE_OPEN_READONLY);
        require(inbox(autoBackup.get()) == beforeLiveUpgrade, "Startup backup missed the latest committed revision");
        verifyMigratedNotes(live.get(), autoBackup.get());
    }
    verifyEdits(live.get());
    const auto openedAgain = open(liveFile.name, SQLITE_OPEN_READWRITE);
    initializeLibrary(openedAgain.get());
    Note latest;
    require(loadNote(openedAgain.get(), 0, latest) && latest.id == 17 &&
            latest.firstVisible == 6, "Restart changed the latest note or its viewport");

    const auto fresh = open(newFile.name);
    initializeLibrary(fresh.get());
    require(listInbox(fresh.get(), 0).empty(), "Fresh library was not empty");
    Note draft{0, 0, "new-draft", " 📝\n\n", "Untitled", 3, 0, 4};
    const auto first = saveNote(fresh.get(), draft, "first");
    require(first.revision == 1 && loadNote(fresh.get(), first.id, latest) &&
            latest.body == draft.body && latest.caret == 3 && latest.firstVisible == 4 &&
            listInbox(fresh.get(), 0).front().title == draft.title, "Fresh library failed capture and restore");
    verifySemanticEdits(fresh.get());
    verifyRandomEdits(fresh.get());
    verifyLargeHistory();
    verifyWritingSurface(fresh.get());
    verifyReviews(fresh.get());
    verifyLibraryValidation();
    verifyStartupGuards();
    verifySession();
    verifyViewSaves();
    verifyCrashes(fixture);
    verifyVersionTwo();
    verifyVersionFive();
    verifyVersionFour();
    verifyVersionThree();
}
}

int main(int argc, char** argv) {
    try {
        if (argc == 6 && std::strcmp(argv[1], "--crash") == 0) {
            crashingChild(argv[2], argv[3], argv[4], argv[5]);
            return 1;
        }
        require(argc == 2, "Pass the path to tests/fixtures/phase_one.sql");
        sql::check(sqlite3_config(SQLITE_CONFIG_LOG,
            +[](void*, int code, const char* message) { std::cerr << "SQLite " << code << ": " << message << '\n'; },
            nullptr));
        run(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
