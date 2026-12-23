#include "migration.h"
#include "document_store.h"
#include "library_file.h"
#include "sqlite.h"

namespace paperly {
namespace {
using sql::check;
using sql::execute;
using sql::Statement;
using sql::Transaction;

std::int64_t schemaVersion(sqlite3* db) {
    Statement version(db, "PRAGMA user_version");
    if (!version.next()) throw StoreError(StoreProblem::invalid);
    return version.number(0);
}

void requireVersion(sqlite3* db, int expected) {
    if (schemaVersion(db) != expected) throw StoreError(StoreProblem::invalid);
}

void verifyDatabase(sqlite3* db, bool thorough = false) {
    Statement integrity(db, thorough ? "PRAGMA integrity_check" : "PRAGMA quick_check");
    if (!integrity.next() || integrity.string(0) != "ok" || integrity.next()) {
        throw StoreError(StoreProblem::invalid);
    }
    Statement references(db, "PRAGMA foreign_key_check");
    if (references.next()) throw StoreError(StoreProblem::invalid);
}

void verifySchema(sqlite3* db, int version) {
    Statement tables(db, R"sql(
        SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN
            ('notebooks','notes','migrations','blocks','view_state','spans','revisions','batch_receipts','block_identities','anchors','block_fts','title_fts')
    )sql");
    const int expected = version == 1 ? 3 : version == 2 ? 5 : version < 5 ? 9 : 12;
    if (!tables.next() || tables.number(0) != expected) throw StoreError(StoreProblem::invalid);
    if (version >= 6) {
        Statement columns(db, R"sql(
            SELECT (SELECT count(*) FROM pragma_table_info('anchors') WHERE name IN
                       ('review_key','due_utc','interval_days','ease','reviews','lapses'))
                 + (SELECT count(*) FROM pragma_table_info('notes') WHERE name='pinned_utc')
                 + (SELECT count(*) FROM pragma_table_info('revisions') WHERE name='review')
        )sql");
        if (!columns.next() || columns.number(0) != 8) throw StoreError(StoreProblem::invalid);
    }
    if (version >= 5) {
        Statement triggers(db, "SELECT count(*) FROM sqlite_schema WHERE type='trigger' AND name IN "
                               "('block_ai','block_ad','block_au','title_ai','title_ad','title_au')");
        if (!triggers.next() || triggers.number(0) != 6) throw StoreError(StoreProblem::invalid);
    }
    Statement migrations(db, "SELECT 1 FROM migrations WHERE version=?");
    migrations.bind(1, version);
    if (!migrations.next()) throw StoreError(StoreProblem::invalid);
    Statement inbox(db, "SELECT 1 FROM notebooks WHERE id=1");
    if (!inbox.next()) throw StoreError(StoreProblem::invalid);
}

void requireEmpty(sqlite3* db) {
    Statement objects(db, "SELECT 1 FROM sqlite_schema LIMIT 1");
    if (objects.next()) throw StoreError(StoreProblem::invalid);
}

void migrateBodies(sqlite3* db) {
    Statement notes(db, "SELECT id,body_utf8,caret_u16,first_visible_line FROM notes ORDER BY id");
    while (notes.next()) {
        Note note;
        note.id = notes.number(0);
        note.body = notes.string(1);
        note.caret = static_cast<int>(notes.number(2));
        note.firstLine = static_cast<int>(notes.number(3));
        saveDocument(db, note);
    }
}

void createBlockTables(sqlite3* db) {
    execute(db, R"sql(
        CREATE TABLE blocks (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE,
            sort_key INTEGER NOT NULL,
            kind TEXT NOT NULL DEFAULT 'paragraph',
            depth INTEGER NOT NULL DEFAULT 0 CHECK(depth BETWEEN 0 AND 6),
            align TEXT NOT NULL DEFAULT 'start',
            text_utf8 TEXT NOT NULL,
            attr_json TEXT NOT NULL DEFAULT '{}',
            UNIQUE(note_id, id)
        );
        CREATE INDEX blocks_order ON blocks(note_id, sort_key, id);
        CREATE TABLE view_state (
            note_id INTEGER PRIMARY KEY REFERENCES notes(id) ON DELETE CASCADE,
            caret_block INTEGER NOT NULL,
            caret_u16 INTEGER NOT NULL CHECK(caret_u16 >= 0),
            first_visible_block INTEGER,
            first_visible_u16 INTEGER CHECK(first_visible_u16 >= 0),
            legacy_first_visible_line INTEGER,
            FOREIGN KEY (note_id, caret_block) REFERENCES blocks(note_id, id),
            FOREIGN KEY (note_id, first_visible_block) REFERENCES blocks(note_id, id),
            CHECK((first_visible_block IS NULL) = (first_visible_u16 IS NULL))
        );
    )sql");
}

void createHistoryTables(sqlite3* db) {
    execute(db, R"sql(
        ALTER TABLE notes ADD COLUMN deleted_utc TEXT;
        CREATE INDEX notes_trash ON notes(deleted_utc, activity DESC);
        CREATE TABLE block_identities (
            id INTEGER PRIMARY KEY,
            note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE
        );
        INSERT INTO block_identities SELECT id,note_id FROM blocks;
        CREATE TABLE spans (
            id INTEGER PRIMARY KEY,
            block_id INTEGER NOT NULL REFERENCES blocks(id) ON DELETE CASCADE,
            from_u16 INTEGER NOT NULL CHECK(from_u16 >= 0),
            to_u16 INTEGER NOT NULL CHECK(to_u16 > from_u16),
            kind INTEGER NOT NULL CHECK(kind BETWEEN 0 AND 3),
            value TEXT NOT NULL
        );
        CREATE INDEX spans_block ON spans(block_id,from_u16,id);
        CREATE TABLE batch_receipts (
            note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE,
            batch_id TEXT NOT NULL,
            revision INTEGER NOT NULL,
            mapping TEXT NOT NULL,
            PRIMARY KEY(note_id,batch_id)
        );
        CREATE INDEX batch_receipts_recent ON batch_receipts(note_id,revision DESC);
        CREATE TABLE revisions (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE,
            revision INTEGER NOT NULL,
            created_utc TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            safety INTEGER NOT NULL DEFAULT 0,
            title TEXT NOT NULL,
            body_utf8 TEXT NOT NULL,
            caret_u16 INTEGER NOT NULL,
            first_visible_u16 INTEGER NOT NULL,
            legacy_first_visible_line INTEGER NOT NULL,
            block_ids TEXT NOT NULL,
            spans TEXT NOT NULL,
            UNIQUE(note_id,revision)
        );
        INSERT INTO migrations VALUES (3, datetime('now'));
        PRAGMA user_version=3;
    )sql");
}

void addWritingSurface(sqlite3* db) {
    execute(db, R"sql(
        ALTER TABLE notebooks ADD COLUMN appearance TEXT NOT NULL DEFAULT '0011';
        ALTER TABLE notes ADD COLUMN appearance TEXT NOT NULL DEFAULT '';
        ALTER TABLE notes ADD COLUMN source TEXT NOT NULL DEFAULT '';
        ALTER TABLE revisions ADD COLUMN appearance TEXT NOT NULL DEFAULT '';
        ALTER TABLE revisions ADD COLUMN source TEXT NOT NULL DEFAULT '';
        ALTER TABLE revisions ADD COLUMN styles TEXT NOT NULL DEFAULT '';
        INSERT INTO migrations VALUES (4, datetime('now'));
        PRAGMA user_version=4;
    )sql");
}

void verifyIndex(sqlite3* db) {
    // For external content, count the actual indexed rows, not the content view.
    Statement counts(db, R"sql(
        SELECT (SELECT count(*) FROM blocks)=(SELECT count(*) FROM block_fts_docsize)
           AND (SELECT count(*) FROM notes)=(SELECT count(*) FROM title_fts_docsize)
    )sql");
    if (!counts.next() || !counts.number(0)) throw StoreError(StoreProblem::invalid);
    execute(db, "INSERT INTO block_fts(block_fts,rank) VALUES('integrity-check',1);"
                "INSERT INTO title_fts(title_fts,rank) VALUES('integrity-check',1)");
}

void organize(sqlite3* db) {
    execute(db, R"sql(
        ALTER TABLE notes ADD COLUMN manual_title TEXT;
        ALTER TABLE notes ADD COLUMN sort_key INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE notebooks ADD COLUMN sort_key INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE revisions ADD COLUMN manual_title TEXT;
        ALTER TABLE revisions ADD COLUMN annotations TEXT NOT NULL DEFAULT '';
        UPDATE notebooks SET sort_key=id*1024;
        WITH ranked AS MATERIALIZED (
            SELECT id,row_number() OVER (PARTITION BY notebook_id ORDER BY activity DESC,id)*1024 AS k FROM notes
        ) UPDATE notes SET sort_key=(SELECT k FROM ranked WHERE ranked.id=notes.id);
        CREATE INDEX notes_order ON notes(notebook_id,deleted_utc,sort_key,id);
        CREATE INDEX notes_tail ON notes(notebook_id,sort_key);
        CREATE TABLE anchors(
            note_id INTEGER NOT NULL REFERENCES notes(id) ON DELETE CASCADE,
            ordinal INTEGER NOT NULL, block_id INTEGER, at_u16 INTEGER NOT NULL CHECK(at_u16>=0),
            question INTEGER NOT NULL CHECK(question IN (0,1)), label TEXT NOT NULL, detached_context TEXT NOT NULL,
            PRIMARY KEY(note_id,ordinal),
            FOREIGN KEY(note_id,block_id) REFERENCES blocks(note_id,id) DEFERRABLE INITIALLY DEFERRED
        );
        CREATE INDEX anchors_block ON anchors(note_id,block_id);
        CREATE VIRTUAL TABLE block_fts USING fts5(text_utf8,content='blocks',content_rowid='id',
            tokenize="unicode61 categories 'L* N* Co M*'");
        CREATE TRIGGER block_ai AFTER INSERT ON blocks BEGIN
            INSERT INTO block_fts(rowid,text_utf8) VALUES(new.id,new.text_utf8);
        END;
        CREATE TRIGGER block_ad AFTER DELETE ON blocks BEGIN
            INSERT INTO block_fts(block_fts,rowid,text_utf8) VALUES('delete',old.id,old.text_utf8);
        END;
        CREATE TRIGGER block_au AFTER UPDATE OF text_utf8 ON blocks WHEN old.text_utf8<>new.text_utf8 BEGIN
            INSERT INTO block_fts(block_fts,rowid,text_utf8) VALUES('delete',old.id,old.text_utf8);
            INSERT INTO block_fts(rowid,text_utf8) VALUES(new.id,new.text_utf8);
        END;
        CREATE VIEW titles AS SELECT id,coalesce(manual_title,derived_title) AS title FROM notes;
        CREATE VIRTUAL TABLE title_fts USING fts5(title,content='titles',content_rowid='id',
            tokenize="unicode61 categories 'L* N* Co M*'");
        CREATE TRIGGER title_ai AFTER INSERT ON notes BEGIN
            INSERT INTO title_fts(rowid,title) VALUES(new.id,coalesce(new.manual_title,new.derived_title));
        END;
        CREATE TRIGGER title_ad AFTER DELETE ON notes BEGIN
            INSERT INTO title_fts(title_fts,rowid,title) VALUES('delete',old.id,coalesce(old.manual_title,old.derived_title));
        END;
        CREATE TRIGGER title_au AFTER UPDATE OF manual_title,derived_title ON notes
          WHEN coalesce(old.manual_title,old.derived_title)<>coalesce(new.manual_title,new.derived_title) BEGIN
            INSERT INTO title_fts(title_fts,rowid,title) VALUES('delete',old.id,coalesce(old.manual_title,old.derived_title));
            INSERT INTO title_fts(rowid,title) VALUES(new.id,coalesce(new.manual_title,new.derived_title));
        END;
        INSERT INTO block_fts(block_fts) VALUES('rebuild');
        INSERT INTO title_fts(title_fts) VALUES('rebuild');
        INSERT INTO migrations VALUES(5,datetime('now'));
        PRAGMA user_version=5;
    )sql");
    verifyIndex(db);
}

// v6: spaced review (U5), with the pin column and link index that U6 uses. Link spans are
// kind 3, which the spans table has allowed since v3, so that table is not rebuilt.
void addReview(sqlite3* db) {
    execute(db, R"sql(
        ALTER TABLE notes ADD COLUMN pinned_utc TEXT;
        CREATE INDEX notes_pinned ON notes(notebook_id,pinned_utc) WHERE pinned_utc IS NOT NULL;
        ALTER TABLE anchors ADD COLUMN review_key INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE anchors ADD COLUMN due_utc TEXT;
        ALTER TABLE anchors ADD COLUMN interval_days REAL NOT NULL DEFAULT 0 CHECK(interval_days>=0);
        ALTER TABLE anchors ADD COLUMN ease REAL NOT NULL DEFAULT 2.5 CHECK(ease BETWEEN 1.3 AND 3.0);
        ALTER TABLE anchors ADD COLUMN reviews INTEGER NOT NULL DEFAULT 0 CHECK(reviews>=0);
        ALTER TABLE anchors ADD COLUMN lapses INTEGER NOT NULL DEFAULT 0 CHECK(lapses>=0);
        UPDATE anchors SET review_key=(random() & 0x3fffffffffffffff) | 1 WHERE question=1;
        CREATE INDEX anchors_due ON anchors(due_utc) WHERE question=1;
        CREATE INDEX spans_link ON spans(value) WHERE kind=3;
        ALTER TABLE revisions ADD COLUMN review TEXT NOT NULL DEFAULT '';
        INSERT INTO migrations VALUES(6,datetime('now'));
        PRAGMA user_version=6;
    )sql");
}

void upgradePhaseOne(sqlite3* db) {
    createBlockTables(db);
    createHistoryTables(db);
    addWritingSurface(db);
    organize(db);
    addReview(db);
    migrateBodies(db);
    verifyIndex(db);
    execute(db, R"sql(
        ALTER TABLE notes DROP COLUMN body_utf8;
        ALTER TABLE notes DROP COLUMN caret_u16;
        ALTER TABLE notes DROP COLUMN first_visible_line;
        INSERT INTO migrations VALUES (2, datetime('now'));
    )sql");
    verifyDatabase(db);
}

void createLibrary(sqlite3* db) {
    execute(db, R"sql(
        CREATE TABLE notebooks (id INTEGER PRIMARY KEY, title TEXT NOT NULL);
        INSERT INTO notebooks VALUES (1, 'Inbox');
        CREATE TABLE notes (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            notebook_id INTEGER NOT NULL REFERENCES notebooks(id),
            client_draft_id TEXT NOT NULL UNIQUE, derived_title TEXT NOT NULL,
            rev INTEGER NOT NULL, last_batch_id TEXT NOT NULL,
            activity INTEGER NOT NULL
        );
        CREATE INDEX notes_recent ON notes(activity DESC);
        CREATE TABLE migrations (version INTEGER PRIMARY KEY, applied_utc TEXT NOT NULL);
    )sql");
    createBlockTables(db);
    createHistoryTables(db);
    addWritingSurface(db);
    organize(db);
    addReview(db);
}
}

void backupPhaseOne(sqlite3* source, sqlite3* destination) {
    backupDatabase(source, destination, 1);
}

void backupDatabase(sqlite3* source, sqlite3* destination, int version, const std::function<bool()>& pace) {
    requireVersion(source, version);
    requireVersion(destination, 0);
    requireEmpty(destination);
    auto* backup = sqlite3_backup_init(destination, "main", source, "main");
    if (!backup) throw StoreError(sql::classify(sqlite3_errcode(destination)));
    constexpr int pages = 64;
    int copied = sqlite3_backup_step(backup, pace ? pages : -1);
    while (copied == SQLITE_OK && pace()) copied = sqlite3_backup_step(backup, pages);
    if (copied == SQLITE_OK) copied = SQLITE_INTERRUPT;
    const int finished = sqlite3_backup_finish(backup);
    if (copied != SQLITE_DONE) throw StoreError(sql::classify(copied));
    check(finished);
    // The checks read the whole copy, so they give way as well.
    struct Handler {
        sqlite3* db;
        ~Handler() { sqlite3_progress_handler(db, 0, nullptr, nullptr); }
    } handler{destination};
    if (pace) sqlite3_progress_handler(destination, 5000, [](void* data) {
        return (*static_cast<const std::function<bool()>*>(data))() ? 0 : 1;
    }, const_cast<std::function<bool()>*>(&pace));
    requireVersion(destination, version);
    verifyDatabase(destination);
    verifySchema(destination, version);
    if (version == libraryVersion) verifyDocuments(destination);
    if (version >= 5) verifyIndex(destination);
}

void migratePhaseOne(sqlite3* staging) {
    execute(staging, "PRAGMA foreign_keys=ON");
    Transaction transaction(staging);
    requireVersion(staging, 1);
    upgradePhaseOne(staging);
    transaction.commit();
}

void prepareRestoredLibrary(sqlite3* staging, int version) {
    execute(staging, "PRAGMA foreign_keys=ON");
    Transaction transaction(staging);
    requireVersion(staging, version);
    switch (version) {
    case 1: upgradePhaseOne(staging); break;
    case 2: createHistoryTables(staging); [[fallthrough]];
    case 3: addWritingSurface(staging); [[fallthrough]];
    case 4: organize(staging); [[fallthrough]];
    case 5: addReview(staging); break;
    case libraryVersion: break;
    default: throw StoreError(StoreProblem::invalid);
    }
    verifyDatabase(staging, true);
    verifySchema(staging, libraryVersion);
    // Current-version snapshots were decoded by backupDatabase before this step.
    if (version != libraryVersion) verifyDocuments(staging);
    transaction.commit();
}

void initializeLibrary(sqlite3* db) {
    check(sqlite3_busy_timeout(db, 400));
    const auto current = schemaVersion(db);
    if (current < 0 || current > libraryVersion) throw StoreError(StoreProblem::invalid);
    if (current == 0) requireEmpty(db);
    if (current > 0) verifySchema(db, static_cast<int>(current));
    execute(db, "PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL; PRAGMA cache_size=-2048; PRAGMA mmap_size=0");
    {
        Statement journal(db, "PRAGMA journal_mode=WAL");
        if (!journal.next() || journal.string(0) != "wal") throw StoreError(StoreProblem::access);
    }
    if (current == libraryVersion) return;

    Transaction transaction(db);
    switch (schemaVersion(db)) {
    case 0:
        requireEmpty(db);
        createLibrary(db);
        break;
    case 1:
        publishMigrationBackup(db, 1);
        upgradePhaseOne(db);
        verifyDocuments(db);
        break;
    case 2:
        publishMigrationBackup(db, 2);
        createHistoryTables(db);
        addWritingSurface(db);
        organize(db);
        addReview(db);
        verifyDatabase(db);
        verifyDocuments(db);
        break;
    case 3:
        publishMigrationBackup(db, 3);
        addWritingSurface(db);
        organize(db);
        addReview(db);
        verifyDatabase(db);
        verifyDocuments(db);
        break;
    case 4:
        publishMigrationBackup(db, 4);
        organize(db);
        addReview(db);
        verifyDatabase(db);
        verifyDocuments(db);
        break;
    case 5:
        publishMigrationBackup(db, 5);
        addReview(db);
        verifyDatabase(db);
        verifyDocuments(db);
        break;
    case libraryVersion:
        break;
    default:
        throw StoreError(StoreProblem::invalid);
    }
    transaction.commit();
}
}
