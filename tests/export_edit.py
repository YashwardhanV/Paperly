"""Complete and cancel selected-note exports while saving a different note."""
from contextlib import closing
from pathlib import Path
import sqlite3
import sys
import time

import psutil
from capture import (EDITOR, EM_SETSEL, SAVE, WM_CHAR, WM_COMMAND, Harness, find_window, get_item,
                     logical, send, state, text, until, W, user)
from efficiency import conditions, document, sample, write_json
from export_budget import seed
from export_ui import ready, validate_epub
from library_ui import accept, choose, dialog


def run(h):
    seed(h)
    with closing(sqlite3.connect(h.database)) as db:
        expected = document(db, 100)
    app = h.launch()
    frame = h.frame(app)
    state(frame, 'Saved to Inbox')
    proc = psutil.Process(app.pid)
    editor = get_item(frame, EDITOR)
    assert logical(text(editor)) == expected
    records = []
    for i, cancel in enumerate([True, False]*3):
        before = sample(app)
        env = conditions()
        setup = dialog(frame, 221, 'Export from Paperly')
        until(lambda: text(get_item(setup, 414)), 'selected notes')
        choose(setup, 401, 2)
        choose(setup, 402, 1 if cancel else 2)
        notes = get_item(setup, 403)
        send(notes, 0x185, 1, -1)
        send(notes, 0x185, 0, 99)
        send(setup, WM_COMMAND, 403+65536, notes)
        assert text(get_item(setup, 414)).startswith('99 selected.')
        accept(setup, 1)
        view = until(lambda: find_window('#32770', 'Paperly export'), 'preview')
        until(lambda: proc.children(), 'busy helper', 15)
        assert user.IsWindowEnabled(W.HWND(editor))
        send(editor, EM_SETSEL, 0, 0)
        letters = f'Edit{i}'
        start = time.perf_counter()
        for letter in letters:
            send(editor, WM_CHAR, ord(letter), 1)
        dispatch = (time.perf_counter()-start)*1000
        expected = letters + expected
        assert logical(text(editor)) == expected
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, 'Saved to Inbox')
        assert h.latest_content()[0] == expected
        if cancel:
            assert proc.children(), 'expected a running PDF job'
        else:
            ready(view, 60)
            job, = (h.library/'exports').glob('job-*')
            with closing(sqlite3.connect(job/'job.db')) as db:
                assert db.execute('SELECT id FROM chapters ORDER BY seq').fetchall() == [(x,) for x in range(1,100)]
            markup = validate_epub(job/'result', 99)
            assert 'Edit0' not in markup
        accept(view, 2)
        until(lambda: not proc.children() and not list((h.library/'exports').iterdir()), 'job cleanup')
        records.append(dict(cancelled=cancel, dispatch_ms=dispatch, before=before, after=sample(app),
                            conditions=env))
        write_json(h.evidence/'jobs.json', records)
        print(i, cancel, dispatch, flush=True)
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame, 'Saved to Inbox')
    assert logical(text(get_item(frame, EDITOR))) == expected
    h.close(app, frame)
    print('All six edits survived reopen, no children or job files retained.')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    with Harness(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), clipboard_free=True) as harness:
        run(harness)
