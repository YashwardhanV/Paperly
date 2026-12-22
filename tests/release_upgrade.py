"""Prove that blocked migration and future schema handling preserve synthetic notes."""
from contextlib import closing
from pathlib import Path
import sqlite3
import sys

from capture import Harness, state, terminate, wait_handle


def rows(path):
    with closing(sqlite3.connect(path.as_uri()+'?mode=ro', uri=True)) as db:
        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        return db.execute('PRAGMA user_version').fetchone()[0], db.execute(
            'SELECT * FROM notes ORDER BY id').fetchall()


def main(current, previous, evidence):
    with Harness(current, evidence) as h:
        h.library.mkdir(parents=True)
        with closing(sqlite3.connect(h.database)) as db, db:
            db.executescript(Path(__file__).with_name('fixtures').joinpath('phase_one.sql').read_text('utf8'))
            db.executemany("INSERT INTO notes VALUES (?,1,?,?,?,1,'seed',0,0,?)",
                           ((i, str(i), 'legacy '+str(i), 'legacy '+str(i), i) for i in range(100,10100)))
        original = rows(h.database)
        backup = h.database.with_name('notes.sqlite3.v1-backup')
        backup.mkdir()
        process = h.launch()
        frame = h.frame(process)
        state(frame, 'Inbox')
        # End only our isolated failed startup, then inspect the on-disk state.
        assert terminate(process.process, 1) and wait_handle(process.process, 5000) == 0
        assert rows(h.database) == original
        backup.rmdir()
        process = h.launch()
        frame = h.frame(process)
        state(frame, 'Saved to Inbox')
        h.close(process, frame)
        assert rows(backup) == original
        version, migrated = rows(h.database)
        assert version == 6 and len(migrated) == len(original[1])
        with closing(sqlite3.connect(h.database)) as db, db:
            assert db.execute('SELECT note_id,text_utf8 FROM blocks WHERE note_id>=100 ORDER BY note_id').fetchall() == [
                (i,'legacy '+str(i)) for i in range(100,10100)]
            db.execute('PRAGMA user_version=7')
        unknown = rows(h.database)
        for h.executable in (previous, current):
            process = h.launch()
            frame = h.frame(process)
            state(frame, 'newer version')
            assert terminate(process.process, 1) and wait_handle(process.process, 5000) == 0
            assert rows(h.database) == unknown
        print('Blocked upgrade preserved v1. Verified 10004-note v1 snapshot and v6 migration.')
        print('Previous and current editors refused synthetic v7 without changing notes or schema version.')


if __name__ == '__main__':
    if not __debug__ or len(sys.argv) != 4:
        sys.exit('Use python tests/release_upgrade.py CURRENT_EXE PREVIOUS_EXE FRESH_EVIDENCE')
    main(*(Path(p).resolve() for p in sys.argv[1:]))
