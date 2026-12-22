"""Phase 5 Windows motion and input tests. Use only an isolated harness profile."""
from contextlib import closing
from pathlib import Path
import csv
import math
import sqlite3
import sys
import time

from capture import (C, W, Harness, Memory, EDITOR, STATUS, SAVE, EM_SETSEL, EM_GETSEL, WM_CHAR,
                     WM_COMMAND, WM_KEYDOWN, bind, boolean, checked, get_item, get_menu, get_submenu,
                     get_menu_state, get_menu_count, get_rect, memory_info, move_window, post, report_latency,
                     send, state, text, until, user)
from library_ui import choose, focus, wait_results


find_child = bind(user, "FindWindowExW", W.HWND, W.HWND, W.HWND, W.LPCWSTR, W.LPCWSTR)
resources = bind(user, "GetGuiResources", W.DWORD, W.HANDLE, W.DWORD)
show = bind(user, "ShowWindow", boolean, W.HWND, C.c_int)
TEST = 0x8000 + 15


def seed(h):
    app = h.launch(quick=True)
    frame = h.frame(app)
    state(frame, "New note")
    h.close(app, frame)
    assert "FX." not in h.trace.read_text()
    with closing(sqlite3.connect(h.database)) as db, db:
        for i in range(1, 11):
            title = f"Page {i}"
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,1,?,?,1,'seed',?,?)""", (i, "seed-" + str(i), title, i, 1024*i))
            head = i * 20000
            lines = [title, "destination"] if i != 9 else [title, "destination"] + ["a"*104]*10000
            db.executemany("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)",
                           [(head+j, i, (j+1)*1024, line) for j, line in enumerate(lines)])
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) "
                       "VALUES(?,?,0,?,0)", (i, head, head))
            db.execute("INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context) VALUES(?,0,?,0,0,'Here','')", (i, head+1))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks")


def sample(app):
    m = Memory()
    m.size = C.sizeof(m)
    checked(memory_info(app.process, C.byref(m), m.size))
    return m.private_commit, resources(app.process, 0), resources(app.process, 1)


def inspect_trace(h, cycles):
    rows = {}
    with h.trace.open() as f:
        for pid, _, entry in csv.reader(f):
            if not entry.startswith("FX."):
                continue
            _, gen, target, kind, event, number = entry.split(".")
            group = rows.setdefault((pid, gen, target, kind), {})
            group.setdefault(event, []).append(int(number))
    painted = [r for r in rows.values() if "allocated" in r]
    assert len(painted) >= cycles
    for row in painted:
        assert row["estimate"] == row["allocated"] and 0 < row["allocated"][0] <= 12*2**20, row
        assert row.get("retained") == [0] and row.get("timer") == [0], row
    effects = {key[3] for key, r in rows.items() if "paint" in r}
    assert effects == {"Focus", "Sidebar", "Create", "Turn", "Locate", "Highlight", "Cover"}, effects
    for expected in ["reverse", "done", "input", "device", "skipped", "settings", "dpi"]:
        assert any(expected in r for r in rows.values()), expected
    first = [r for r in painted if "input" in r and len(r.get("paint", [])) == 1]
    final_switches = list(rows.items())[-cycles:]
    assert all(key[3] == "Turn" and "input" in row and len(row.get("paint", [])) == 1
               for key, row in final_switches), "Expected typing during the first frame of each switch"
    turns = [r["done"][0]/1000 for key, r in rows.items() if key[3] == "Turn" and "done" in r]
    report_latency("Completed turns (ms)", turns)
    paints = [p/1000 for r in painted for p in r.get("paint", [])]
    report_latency("Effect paint (ms)", paints)
    report_latency("Completed effect duration (ms)", [r["done"][0]/1000 for r in painted if "done" in r])
    print(f"{len(painted)} allocations, peak {max(r['allocated'][0] for r in painted)} bytes, "
          f"{len(first)} first-frame input cancellations. All released with zero bytes and no timer. "
          f"Missed intervals: {sum(sum(r.get('miss', [])) for r in painted)}.")
    if "debug" not in str(h.executable).lower():
        assert sorted(paints)[math.ceil(.95*len(paints))-1] <= 4


def run(h, cycles, trace=True):
    seed(h)
    app = h.launch(trace=trace)
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    state(frame, "Saved to Inbox")
    wait_results(frame, 10)
    results = checked(get_item(frame, 405))

    def command(number):
        send(frame, WM_COMMAND, number, 0)

    def overlay():
        return find_child(frame, None, "Paperly.Motion", None)

    def finish():
        until(lambda: not overlay(), "motion cleanup", 1)

    def select(i):
        assert send(results, 0x186, i-1, 0) == i-1
        command(409)

    def opened(i, full=True):
        until(lambda: text(get_item(frame, STATUS)) == "Saved to Inbox" and focus(app) == editor,
              f"editable page {i}")
        head = C.create_unicode_buffer(128)
        send(editor, 0x000D, len(head), C.addressof(head))
        assert head.value.splitlines()[0].endswith(f"Page {i}"), head.value
        if full and not overlay():
            until(overlay, "first frame", .2)
        assert bool(overlay()) == full, (i, h.trace.read_text()[-700:])

    def navigate(i, full=True):
        wait_results(frame, 10)
        select(i)
        opened(i, full)

    def type_char(c):
        start = time.perf_counter()
        send(editor, WM_CHAR, ord(c), 1)
        ms = (time.perf_counter()-start)*1000
        assert not overlay() and focus(app) == editor
        return ms

    command(291)
    choose(frame, 401, 2)  # Inbox order stays stable after edits.
    wait_results(frame, 10)
    finish()
    navigate(1)
    assert send(overlay(), 0x84, 0, 0) == -1  # HTTRANSPARENT
    finish()
    navigate(2)
    type_char("Z")
    assert text(editor).startswith("ZPage 2")
    command(SAVE)
    state(frame, "Saved to Inbox")
    wait_results(frame, 10)
    # Queue six selections and a character behind one held write.
    with closing(sqlite3.connect(h.database)) as lock:
        lock.execute("BEGIN IMMEDIATE")
        type_char("Y")
        for i in [1, 3, 4, 5, 6, 7]:
            select(i)
        send(editor, WM_CHAR, ord("Q"), 1)
        lock.rollback()
    until(lambda: text(editor).startswith("QPage 7"), "last of six rapid switches")
    assert focus(app) == editor
    command(SAVE)
    state(frame, "Saved to Inbox")
    with closing(sqlite3.connect(h.database)) as db:
        assert db.execute("SELECT text_utf8 FROM blocks WHERE id=40000").fetchone()[0] == "ZYPage 2"
        assert db.execute("SELECT text_utf8 FROM blocks WHERE id=140000").fetchone()[0] == "QPage 7"
    navigate(9)
    finish()
    assert len(text(editor)) > 2**20
    navigate(8)
    send(editor, 0x20a, 0xff880000, 0)  # wheel / precision touchpad scroll
    assert not overlay()
    navigate(1)
    send(editor, 0x201, 1, 0x00080008)
    send(editor, 0x202, 0, 0x00080008)
    assert not overlay()
    navigate(3)
    show(frame, 6)
    assert not overlay()
    show(frame, 9)
    navigate(4)
    rect = W.RECT()
    checked(get_rect(frame, C.byref(rect)))
    checked(move_window(frame, rect.left, rect.top, 1010, 550, True))
    assert not overlay()
    navigate(5)
    send(frame, TEST, 2, 0)  # WM_DPICHANGED with an in-process RECT
    assert not overlay()
    navigate(6)
    send(frame, 0x1a, 0x1042, 0)  # WM_SETTINGCHANGE
    assert not overlay()
    navigate(7)
    send(frame, TEST, 0, 0)
    assert not overlay()
    navigate(8, False)
    type_char("D")
    assert text(editor).startswith("DPage 8")
    command(291)
    send(frame, TEST, 1, 0)
    navigate(1, False)
    navigate(3)
    finish()
    for mode in [291, 292, 293]:
        command(mode)
        full = mode == 291
        navigate(mode - 287, full)
        finish()
        send(editor, EM_SETSEL, 0, 4)
        command(282)
        assert bool(overlay()) == full
        finish()
        command(213)
        command(SAVE)
        state(frame, "Saved to Inbox")
        original = send(editor, EM_GETSEL, 0, 0)
        checked(post(editor, WM_KEYDOWN, 0x7A, 1))
        until(lambda: not get_menu(frame) and (not full or overlay()), "focus mode")
        assert bool(overlay()) == full
        finish()
        command(241)
        assert bool(overlay()) == full
        finish()
        assert send(editor, EM_GETSEL, 0, 0) == original
        command(420)
        assert bool(overlay()) == full
        finish()
        command(400)
        assert bool(overlay()) == full
        finish()
        command(421)
        command(427)
        assert bool(overlay()) == full
        finish()
        assert send(editor, EM_GETSEL, 0, 0) & 65535 == 7
        command(430)
        command(410)
        state(frame, "New note")
        assert bool(overlay()) == full and focus(app) == editor
        finish()
        choose(frame, 401, 2)
        wait_results(frame, 10)
        finish()

    command(291)
    choose(frame, 401, 2)
    wait_results(frame, 10)
    finish()
    navigate(1)
    finish()
    # Warm both direction and edit paths before measuring retained allocations.
    navigate(2)
    type_char("W")
    command(SAVE)
    state(frame, "Saved to Inbox")
    wait_results(frame, 10)
    finish()
    before = sample(app)
    times = []
    with (h.evidence / "switches.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["iteration", "note", "input_ms", "commit_bytes", "gdi", "user"])
        expected = {}
        for step in range(cycles):
            target = 1 + (step % 8)
            navigate(target)
            prior = text(editor)
            c = chr(65 + step % 26)
            ms = type_char(c)
            times.append(ms)
            after = text(editor)
            assert len(after) == len(prior) + 1 and after.count(c) == prior.count(c) + 1
            if target in expected:
                assert prior == expected[target]
            expected[target] = after
            if not trace:
                checked(move_window(frame, rect.left, rect.top, 1010 + (step % 2)*20, 550, True))
                show(frame, 6)
                assert not overlay()
                show(frame, 9)
                assert focus(app) == editor and text(editor) == after
            command(SAVE)
            state(frame, "Saved to Inbox")
            wait_results(frame, 10)
            writer.writerow([step+1, target, ms, *sample(app)])
    time.sleep(.3)
    after = sample(app)
    assert not overlay()
    assert after[1] <= before[1] + 2 and after[2] <= before[2] + 2, (before, after)
    report_latency("First-frame WM_CHAR dispatch (ms)", times)
    print(f"{cycles} switches with edits, private commit/GDI/USER before {before}, after {after}.")
    command(292)
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved to Inbox")
    view = get_submenu(get_menu(frame), 3)
    menu = get_submenu(view, get_menu_count(view)-1)
    assert get_menu_state(menu, 292, 0) & 8 and get_menu_state(menu, 291, 0) != 0xffffffff
    assert text(get_item(frame, EDITOR)) == expected[target]
    h.close(app, frame)
    if trace:
        inspect_trace(h, cycles)


def endurance(h, previous):
    """Run the installed copy on the preceding version's schema with real timer expirations."""
    installed = h.executable
    h.executable = previous
    seed(h)
    old = h.launch()
    frame = h.frame(old)
    state(frame, "Saved to Inbox")
    h.paste(frame, "Upgrade check ")
    send(frame, WM_COMMAND, SAVE, 0)
    state(frame, "Saved to Inbox")
    h.close(old, frame)
    h.executable = installed
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved to Inbox")
    editor = get_item(frame, EDITOR)
    assert text(editor).startswith("Upgrade check Page 10")
    assert len(list(h.library.glob("*.v5-backup"))) == 1  # The library came from a v5 build.
    wait_results(frame, 10)
    send(frame, WM_COMMAND, 291, 0)
    choose(frame, 401, 2)
    wait_results(frame, 10)
    results = checked(get_item(frame, 405))

    def active():
        return find_child(frame, None, "Paperly.Motion", None)

    until(lambda: not active(), "header")
    before = sample(app)
    with (h.evidence / "endurance.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["iteration", "note", "elapsed_ms", "commit_bytes", "gdi", "user"])
        for i in range(200):
            index = i % 8
            start = time.perf_counter()
            assert send(results, 0x186, index, 0) == index
            # Alternate Enter and the native list double-click notification.
            if i % 2:
                send(frame, WM_COMMAND, 405 + (2 << 16), results)
            else:
                send(frame, WM_COMMAND, 242, 0)  # F6 to search
                search = get_item(frame, 402)
                assert focus(app) == search
                checked(post(search, WM_KEYDOWN, 0x28, 1))
                until(lambda: focus(app) == results, "keyboard result focus")
                checked(post(results, WM_KEYDOWN, 13, 1))
            until(active, "turn started")
            until(lambda: not active(), "turn finished")
            assert focus(app) == editor and text(editor).splitlines()[0] == f"Page {index+1}"
            writer.writerow([i+1, index+1, (time.perf_counter()-start)*1000, *sample(app)])
    after = sample(app)
    h.close(app, frame)
    with h.trace.open() as f:
        events = [row[2].split(".") for row in csv.reader(f) if ".Turn." in row[2]]
    def values(name):
        return [int(row[-1]) for row in events if row[-2] == name]
    assert len(values("done")) == 200
    assert values("allocated") == values("estimate") and max(values("allocated")) <= 12*2**20
    assert values("retained") == values("timer") == [0]*200
    assert after[1] <= before[1]+2 and after[2] <= before[2]+2, (before, after)
    paints = [v/1000 for v in values("paint")]
    turns = [v/1000 for v in values("done")]
    report_latency("Uninterrupted turns (ms)", turns)
    report_latency("Paint (ms)", paints)
    assert sorted(paints)[math.ceil(.95*len(paints))-1] <= 4
    assert sorted(turns)[189] <= 190
    print(f"Upgrade and 200 completed turns passed. Peak {max(values('allocated'))} bytes, "
          f"zero retained bytes and timers. Missed intervals {sum(values('miss'))}. "
          f"Private commit/GDI/USER before {before}, after {after}.")


if __name__ == "__main__":
    with Harness(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()) as harness:
        if len(sys.argv) > 3 and sys.argv[3] == "--endurance":
            endurance(harness, Path(sys.argv[4]).resolve())
        elif len(sys.argv) > 3 and sys.argv[3] == "--no-trace":
            run(harness, 200, trace=False)
        else:
            run(harness, int(sys.argv[3]) if len(sys.argv) > 3 else 200)
