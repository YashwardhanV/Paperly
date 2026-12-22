"""Phase 4 Windows UI journeys and reproducible 10,000-note benchmark."""
from capture import (C, W, Harness, EDITOR, STATUS, EM_GETSEL, EM_SETSEL, WM_COMMAND, WM_SETTEXT, WM_KEYDOWN,
                     SAVE, UNDO, user, checked, send, post, get_item, find_window, state, until, text,
                     bind, boolean, report_latency, logical)
from contextlib import closing
from pathlib import Path
import csv
import math
import sqlite3
import sys
import time


class Gui(C.Structure):
    _fields_ = [("size", W.DWORD), ("flags", W.DWORD)] + [(name, W.HWND) for name in
               ("active", "focus", "capture", "menu", "move", "caret")] + [("rect", W.RECT)]


def focus(process):
    gui = Gui()
    gui.size = C.sizeof(gui)
    checked(bind(user, "GetGUIThreadInfo", boolean, W.DWORD, C.POINTER(Gui))(process.tid, C.byref(gui)))
    return gui.focus


def set_text(control, value):
    buf = C.create_unicode_buffer(value)
    send(control, WM_SETTEXT, 0, C.addressof(buf))


def choose(frame, control, i):
    box = get_item(frame, control)
    assert send(box, 0x14e, i, 0) == i
    send(frame, WM_COMMAND, control + 65536, box)


def dialog(frame, command, caption):
    checked(post(frame, WM_COMMAND, command, 0))
    return until(lambda: find_window("#32770", caption), caption)


def accept(dlg, button=1):
    checked(post(dlg, WM_COMMAND, button, 0))
    until(lambda: not user.IsWindow(W.HWND(dlg)), "dialog close")


def prompt(frame, command, caption, value):
    dlg = dialog(frame, command, caption)
    set_text(checked(get_item(dlg, 331)), value)
    accept(dlg)


def count(frame):
    return send(get_item(frame, 405), 0x18b, 0, 0)


def wait_results(frame, n):
    until(lambda: count(frame) == n, f"{n} hits ({text(get_item(frame,408))})", 15)


def journey(h):
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    editor = get_item(frame, EDITOR)

    def command(number):
        send(frame, WM_COMMAND, number, 0)

    h.paste(frame, "Shopping\nBread and milk")
    command(SAVE)
    state(frame, "Saved to Inbox")
    prompt(frame, 411, "New notebook", "Courses")
    until(lambda: send(get_item(frame,401),0x146,0,0) == 4, "new notebook")
    prompt(frame, 414, "Rename note", "Daily list")
    state(frame, "Saved to Inbox")
    command(400)
    search = get_item(frame,402)
    set_text(search,"milk")
    wait_results(frame,1)
    assert focus(app) == search
    move = dialog(frame,415,"Move note")
    until(lambda: "ruled" in text(get_item(move,352)), "style preview")
    set_text(search,"mil")
    set_text(search,"milk")
    accept(move)
    until(lambda: "Courses" in text(get_item(frame,408)), "search after move")
    assert focus(app) == search
    choose(frame,401,3)
    command(410)
    state(frame,"New note")
    h.paste(frame,"Java\nAnswer 📝 C++ map::at\nend")
    send(editor,EM_SETSEL,0,0)
    command(251)
    send(editor,EM_SETSEL,5,5)
    prompt(frame,422,"Bookmark ribbon","Code")
    prompt(frame,423,"Margin question","Which method?")
    command(200)
    state(frame,"Saved to notebook")
    send(editor,EM_SETSEL,5,5)
    h.paste(frame,"x\n"*100)
    command(200)
    state(frame,"Saved to notebook")
    until(lambda: get_item(frame,600), "visible paragraph margin marker")
    command(421)
    assert send(get_item(frame,426),0x18b,0,0) == 2
    command(427)
    assert send(editor,EM_GETSEL,0,0) & 65535 == 205
    dlg = dialog(frame,425,"Revision mode   1 / 1")
    assert text(get_item(dlg,341)) == "Which method?" and not text(get_item(dlg,342))
    send(dlg,WM_COMMAND,343,0)
    assert text(get_item(dlg,342)) == "Answer 📝 C++ map::at"
    accept(dlg,2)
    command(424)
    command(427)
    assert send(editor,EM_GETSEL,0,0) == 0
    command(430)
    command(400)
    set_text(search,"milk")
    wait_results(frame,1)
    checked(post(search,WM_KEYDOWN,13,1))
    until(lambda: logical(text(editor)) == "Shopping\nBread and milk","open other note")
    until(lambda: send(editor,EM_GETSEL,0,0) == (23 << 16) + 19, "match destination")
    command(400)
    set_text(search,"bread")
    set_text(search,"milk")
    dlg = dialog(frame,216,"Paperly")
    set_text(search,"and")
    set_text(search,"milk")
    accept(dlg,6)
    until(lambda: "No matches" in text(get_item(frame,408)), "delete filter")
    assert focus(app) == search
    command(217)
    wait_results(frame,1)
    accept(dialog(frame,409,"Paperly Trash"),6)
    until(lambda: logical(text(editor)).startswith("Shopping"),"restore note")
    until(lambda: "No matches" in text(get_item(frame,408)), "restore filter")
    command(400)
    wait_results(frame,1)
    assert "Courses" in text(get_item(frame,408))
    h.close(app,frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame,"Saved to notebook")
    editor = get_item(frame,EDITOR)
    command(400)
    search = get_item(frame,402)
    choose(frame,403,2)
    set_text(search,"map::at")
    wait_results(frame,1)
    command(409)
    until(lambda: send(editor,EM_GETSEL,0,0) == (226 << 16) + 219, "literal UTF-16 selection")
    command(421)
    command(427)
    assert send(editor,EM_GETSEL,0,0) & 65535 == 205
    send(editor,EM_SETSEL,205,226)
    send(editor,0x00c2,1,C.addressof(C.create_unicode_buffer("")))
    command(SAVE)
    state(frame,"Saved to notebook")
    with closing(sqlite3.connect(h.database)) as db:
        assert db.execute("SELECT count(*) FROM anchors WHERE block_id IS NULL").fetchone()[0] == 2
    command(UNDO)
    command(SAVE)
    state(frame,"Saved to notebook")
    h.close(app,frame)
    with closing(sqlite3.connect(h.database)) as db:
        assert db.execute("SELECT count(*) FROM anchors WHERE block_id IS NOT NULL").fetchone()[0] == 2
    print("Notebook, title, move, live search, Trash, restore, outline, ribbon, revision mode and undo passed.")


def seed(h):
    app = h.launch()
    frame = h.frame(app)
    state(frame,"New note")
    h.close(app,frame)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("PRAGMA foreign_keys=ON")
        db.execute("BEGIN")
        db.execute("INSERT INTO notebooks(id,title,sort_key) VALUES(2,'Projects',2048)")
        for i in range(1,10001):
            title = f"Entry {i:05}"
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,1,?,?,1,'seed',?,?)""",(i,"seed-"+str(i),title,i,1024*i))
            if i < 3:
                chunks = [(f"Switch{i} " + "x"*53).ljust(63)] + ["Notebook text. ".ljust(63,"a")]*1023
                chunks[-1] += "!"
            else:
                header = f"Common 📝 हिंदी\tשלום group{i%100} item{i}"
                chunks = [header, "", "if (i) { map::at(); }".ljust(2046-len(header.encode()),"x")]
            base = i*2000
            db.executemany("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)",
                           [(base+j,i,(j+1)*1024,line) for j,line in enumerate(chunks)])
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) "
                       "VALUES(?,?,0,?,0)",(i,base,base))
            if i%100 == 0:
                db.execute("INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context) VALUES(?,0,?,0,1,'What is this?', '')",(i,base))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks")
        db.commit()
        with closing(sqlite3.connect(h.evidence/"benchmark.sqlite3")) as copy:
            db.backup(copy)


def benchmark(h):
    seed(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame,"Saved to Inbox")
    wait_results(frame,50)
    search = get_item(frame,402)
    editor = get_item(frame,EDITOR)
    send(frame,WM_COMMAND,400,0)
    times, switches = [], []
    with (h.evidence/"library-times.csv").open("w",encoding="utf8",newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["scenario","key","ms"])
        for i in range(31):
            term = "Common" if i%3 == 0 else f"group{i}"
            start = time.perf_counter()
            set_text(search,term)
            wait_results(frame,25)
            ms = (time.perf_counter()-start)*1000
            assert focus(app) == search
            assert term in text(get_item(frame,408)), text(get_item(frame,408))
            writer.writerow(["indexed",term,ms])
            if i:
                times.append(ms)
            else:
                print(f"First indexed search {ms:.2f} ms")
        choose(frame,403,2)
        for i in range(30):
            set_text(search,f"notfound{i}::")
        choose(frame,403,0)
        for i in range(30):
            set_text(search,f"group{i}")
        set_text(search,"item9999")
        wait_results(frame,1)
        assert "item9999" in text(get_item(frame,408)) and focus(app) == search
        time.sleep(.15)
        assert "item9999" in text(get_item(frame,408)) and count(frame)==1
        # Hold the writer briefly so query edits actually overlap each operation.
        # Neither the old results nor the previous location should be selectable.
        stale = 0
        for command, caption, button, expected in [(415,"Move note",1,"Projects"),(216,"Paperly",6,"No matches")]:
            dlg = dialog(frame,command,caption)
            with closing(sqlite3.connect(h.database)) as lock:
                lock.execute("BEGIN IMMEDIATE")
                accept(dlg,button)
                for j in range(20):
                    set_text(search,"Common" if j%2 == 0 else f"group{j}")
                    stale += int(count(frame) != 0)
                set_text(search,"item10000")
                lock.rollback()
            until(lambda: expected in text(get_item(frame,408)), "concurrent query and library change")
            assert focus(app) == search
            assert count(frame) == (1 if command == 415 else 0)
        print(f"Obsolete results during concurrent move and deletion: {stale}")
        assert stale == 0
        for i in range(30):
            term = f"Switch{i%2+1}"
            set_text(search,term)
            wait_results(frame,1)
            start = time.perf_counter()
            send(frame,WM_COMMAND,409,0)
            until(lambda: text(get_item(frame,STATUS)) == "Saved to Inbox" and focus(app)==editor,
                  "editable note")
            ms = (time.perf_counter()-start)*1000
            assert logical(text(editor)).startswith(term)
            switches.append(ms)
            writer.writerow(["switch",term,ms])
    h.close(app,frame)
    report_latency("Indexed search to 25 visible hits",times)
    report_latency("Switch to editable 64 KiB",switches)
    print("Rapid literal and indexed query replacement passed.")
    if "release" in str(h.executable).lower() or "phase-four" in str(h.executable).lower():
        for data, budget in [(times,200),(switches,180)]:
            assert sorted(data)[math.ceil(.95*len(data))-1] <= budget, data


if __name__ == "__main__":
    for run in (journey,benchmark):
        if len(sys.argv)>3 and sys.argv[3] != run.__name__:
            continue
        with Harness(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve()/run.__name__) as harness:
            run(harness)
