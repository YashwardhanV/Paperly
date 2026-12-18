"""Counterbalanced Phase 6/7 diagnostic replay, with no per-input trace writes."""
import argparse
import csv
from contextlib import closing
import json
from pathlib import Path
import shutil
import sqlite3
import time

import psutil
from capture import (EDITOR, STATUS, WM_COMMAND, WM_CHAR, UNDO, SAVE, DONE, Harness, get_item, logical,
                     send, state, text, until, W, user)
from efficiency import environment, sample, stats, write_json
from library_ui import focus, set_text, wait_results
from motion_ui import show


def replay(h, source, records, build):
    h.library.mkdir(parents=True)
    shutil.copyfile(source, h.database)
    offset = len(records)
    for i in range(15):
        start = time.perf_counter()
        app = h.launch(trace=False)
        f = h.frame(app)
        state(f, 'Saved to Inbox')
        editor = get_item(f, EDITOR)
        send(editor, WM_CHAR, ord('X'), 1)
        normal = (time.perf_counter() - start)*1000
        assert text(editor).startswith('XCommon')
        send(f, WM_COMMAND, UNDO, 0)
        send(f, WM_COMMAND, SAVE, 0)
        state(f, 'Saved to Inbox')
        start = time.perf_counter()
        send(f, 0x312, 1, 0)
        until(lambda: text(f) == 'Quick Note - Paperly', 'capture')
        send(editor, WM_CHAR, ord('Y'), 1)
        assert text(editor) == 'Y'
        quick = (time.perf_counter() - start)*1000
        send(f, WM_COMMAND, UNDO, 0)
        send(f, WM_COMMAND, DONE, 0)
        until(lambda: text(f) == 'Paperly' and text(editor).startswith('Common'), 'return')
        show(f, 6)
        start = time.perf_counter()
        secondary = h.launch(trace=False)
        until(lambda: not user.IsIconic(W.HWND(f)), 'restore')
        send(editor, WM_CHAR, ord('Z'), 1)
        assert text(editor).startswith('ZCommon')
        resume = (time.perf_counter() - start)*1000
        h.finished(secondary)
        send(f, WM_COMMAND, UNDO, 0)
        assert text(editor).startswith('Common')
        records.append(dict(build=build, run=i, normal=normal, hotkey=quick, resume=resume))
        if i != 14:
            h.close(app, f)
    wait_results(f, 50)
    modules = {Path(x.path).name: x.rss for x in psutil.Process(app.pid).memory_maps()
               if x.path.lower().endswith(('.dll','.exe'))}
    write_json(h.evidence/'modules.json', modules)
    assert not any(x.lower().startswith(('pdfium','libpango','libcairo','libzip')) for x in modules)
    send(f, WM_COMMAND, 400, 0)
    search = get_item(f, 402)
    measurements = []
    for i in range(16):
        for kind, term in [('broad','Common'),('rare',f'group{i}'),('switch',f'Switch{i%2+1}')]:
            if kind == 'switch':
                set_text(search, term)
                wait_results(f, 1)
            before = sample(app)
            begin = time.perf_counter()
            if kind == 'switch':
                send(f, WM_COMMAND, 409, 0)
                until(lambda: text(get_item(f, STATUS)) == 'Saved to Inbox' and focus(app) == editor, 'editable')
            else:
                set_text(search, term)
                wait_results(f, 25)
            elapsed = (time.perf_counter()-begin)*1000
            after = sample(app)
            if kind == 'switch':
                assert logical(text(editor)).startswith(term)
            else:
                assert term in text(get_item(f, 408))
            row = dict(action=kind, run=i, ms=elapsed, **{k:after[k]-before[k] for k in
                ('reads','read_bytes','writes','write_bytes','cpu_ms','faults')},
                commit=after['commit'], resident=after['resident'])
            measurements.append(row)
            if i:
                records[offset + i - 1][kind] = elapsed
    h.close(app, f)
    write_json(h.evidence/'actions.json', measurements)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ['baseline','candidate','fixture','out']:
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit('Assertions required')
    out = args.out.resolve()
    out.mkdir(parents=True)
    with closing(sqlite3.connect(args.fixture.resolve().as_uri()+'?mode=ro', uri=True)) as db:
        assert db.execute('SELECT count(*) FROM notes').fetchone() == (10000,)
    records = []
    for n, build in enumerate(['baseline','candidate','candidate','baseline']):
        exe = getattr(args,build).resolve()
        folder = out/f'{n}-{build}'
        with Harness(exe, folder, clipboard_free=True) as h:
            write_json(folder/'host.json', environment(exe))
            replay(h, args.fixture, records, build)
        print(n, build, flush=True)
    with (out/'times.csv').open('w', newline='') as output:
        writer = csv.DictWriter(output, fieldnames=records[0])
        writer.writeheader()
        writer.writerows(records)
    report = {key: {metric:stats([r[metric] for r in records if r['build'] == key])
              for metric in ('normal','hotkey','resume','broad','rare','switch')}
              for key in ('baseline','candidate')}
    write_json(out/'comparison.json', report)
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
