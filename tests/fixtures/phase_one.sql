-- Phase One's shipped schema, populated with an Inbox that has been edited and reopened.
BEGIN IMMEDIATE;
CREATE TABLE notebooks (
    id INTEGER PRIMARY KEY, title TEXT NOT NULL
);
INSERT INTO notebooks VALUES (1, 'Inbox');
CREATE TABLE notes (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    notebook_id INTEGER NOT NULL REFERENCES notebooks(id),
    client_draft_id TEXT NOT NULL UNIQUE,
    body_utf8 TEXT NOT NULL, derived_title TEXT NOT NULL,
    rev INTEGER NOT NULL, last_batch_id TEXT NOT NULL,
    caret_u16 INTEGER NOT NULL, first_visible_line INTEGER NOT NULL,
    activity INTEGER NOT NULL
);
CREATE INDEX notes_recent ON notes(activity DESC);
CREATE TABLE migrations (version INTEGER PRIMARY KEY, applied_utc TEXT NOT NULL);
INSERT INTO migrations VALUES (1, '2026-01-01 00:00:00');
PRAGMA user_version=1;

INSERT INTO notes VALUES
    (17, 1, 'draft-hindi', 'alpha' || char(10) || '📝हिंदी é' || char(9) || '  ' || char(10, 10),
        'alpha', 4, 'fourth-save', 8, 2, 105),
    (41, 1, 'draft-repeat', 'identical' || char(10) || 'identical' || char(10),
        'identical', 2, 'second-save', 20, 1, 400),
    (82, 1, 'draft-blank', ' ' || char(9), 'Untitled', 1, 'first-save', 2, 0, 75),
    (90, 1, 'draft-caret', '📝 emoji', '📝 emoji', 1, 'first-save', 1, 0, 55);
COMMIT;
