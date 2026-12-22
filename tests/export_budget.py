"""Run on an isolated desktop with psutil available. No user data goes into the fixture."""
import time
import csv
import sqlite3
import sys
from contextlib import closing
from pathlib import Path
import psutil
from export_ui import start, ready, validate_epub
from library_ui import accept
from capture import (Harness, until, send, post, get_item, WM_COMMAND, WM_CLOSE, find_window, state, text,
                     W, user, C, Memory, memory_info, kernel, bind, close_handle)


def tree_sample(proc, children, seconds):
    open_process = bind(kernel, "OpenProcess", W.HANDLE, W.DWORD, W.BOOL, W.DWORD)
    data = []
    for p in [proc, *children]:
        handle = open_process(0x1010, False, p.pid)
        if not handle:
            if p.is_running():
                raise C.WinError(C.get_last_error())
            continue
        try:
            m = Memory()
            m.size = C.sizeof(m)
            if memory_info(handle, C.byref(m), m.size):
                data.append(m)
            elif p.is_running():
                raise C.WinError(C.get_last_error())
        finally:
            close_handle(handle)
    return (seconds, len(data), sum(x.private_commit for x in data), sum(x.working for x in data),
            sum(x.peak_pagefile for x in data), sum(x.private_working for x in data))


def seed(h):
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    h.close(app, frame)
    with closing(sqlite3.connect(h.database)) as db, db:
        for i in range(1, 101):
            title = f"Chapter {i:03}"
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                VALUES(?,1,?,?,1,'seed',?,?)""", (i, f"n{i}", title, i, 1024*i))
            lines = [title, "हिंदी · مرحبا · שלום · 🙂", "", "\treturn values[i]; "+"x"*300]
            lines += [("Writing a notebook with tagged questions and examples. "*8).strip()]*116
            n = 52428 + int(i <= 80)
            lines += ["z"*(n-len("\n".join(lines).encode())-1)]
            assert len("\n".join(lines).encode()) == n
            base = 1000*i
            db.executemany("INSERT INTO blocks(id,note_id,sort_key,text_utf8,kind) VALUES(?,?,?,?,?)",
                           [(base+j, i, (j+1)*1024, line, 'code' if j == 3 else 'paragraph') for j,line in enumerate(lines)])
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) "
                       "VALUES(?,?,0,?,0)", (i,base,base))
            db.execute("INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context) VALUES(?,0,?,0,1,'What is this?', '')", (i,base))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks")


def run(h):
    seed(h)
    app = h.launch()
    f = h.frame(app)
    state(f, "Saved to Inbox")
    proc = psutil.Process(app.pid)
    for fmt in [0,2,1]:
        v = start(f,fmt,1,study=2)
        begin = time.perf_counter()
        rows = []
        edited = False
        while not (user.IsWindowEnabled(W.HWND(get_item(v,1))) and any(
                key in text(get_item(v,421)) for key in ('UTF-8','PDF preview','Approximate'))):
            assert not find_window("#32770","Paperly export failed")
            start_time = time.perf_counter()
            assert start_time-begin < 240
            children = proc.children(recursive=True)
            rows.append(tree_sample(proc, children, start_time-begin))
            if fmt == 1 and children and not edited:
                with closing(sqlite3.connect(h.database)) as db, db:
                    db.execute("UPDATE notes SET sort_key=123456 WHERE id=1")
                    db.execute("UPDATE blocks SET text_utf8='Edited' WHERE id=1000")
                edited = True
            time.sleep(max(0, .05-(time.perf_counter()-start_time)))
        label = ready(v)
        rows.append(tree_sample(proc, proc.children(recursive=True), time.perf_counter()-begin))
        name = ['txt','pdf','epub'][fmt]
        with (h.evidence/(name+".csv")).open("w",newline="") as file:
            out = csv.writer(file)
            out.writerow(["seconds","processes","combined_private","combined_working_set","sum_peak_pagefile",
                          "combined_private_resident"])
            out.writerows(rows)
        peak = max(x[2] for x in rows)
        print(name, label, f"{len(rows)} samples, peak {peak/2**20:.2f} MiB, sum of high-water counters {max(x[4] for x in rows)/2**20:.2f} MiB",flush=True)
        root, = (h.library/"exports").glob("job-*")
        if fmt == 2:
            validate_epub(root/"result",100)
        if fmt == 1:
            assert edited
            with closing(sqlite3.connect(root/"job.db")) as db:
                assert db.execute("SELECT id FROM chapters ORDER BY seq").fetchall()==[(i,) for i in range(1,101)]
                assert db.execute("SELECT body FROM paragraphs WHERE chapter=1 AND seq=1").fetchone()==("Chapter 001",)
        accept(v,2)
        assert peak <= 220*2**20 and not proc.children() and any(x[1] >= 2 for x in rows)
    for quit_app in [False,True]:
        v = start(f,1,1)
        until(lambda: proc.children(), "PDF child", 10)
        time.sleep(.5)
        if quit_app:
            post(f, WM_CLOSE,0,0)
            q=until(lambda:find_window("#32770","Export in progress"),"quit prompt")
            post(q,WM_COMMAND,6,0)
            h.finished(app)
        else:
            accept(v,2)
            assert not proc.children()
        assert not list((h.library/"exports").iterdir())
    print("Concurrent changes, cancellation and shutdown passed.")


if __name__ == "__main__":
    with Harness(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()) as harness:
        run(harness)
