"""U6 Automatic backups: the day's copy, its settings, a missing folder, typing and Quick Note first,
closing half-way, classic, and typing latency on 10,000 notes. Synthetic data only.
Usage: ui_backup.py Paperly.exe evidence-dir [journey] [folder] [pauses] [classic] [screens] [benchmark]

The minute after launch is shortened through PAPERLY_TEST_BACKUP_DELAY, which only test profiles read."""

import ctypes as C
import json
import math
import os
import re
import sqlite3
import subprocess
import sys
import time
from contextlib import closing
from pathlib import Path

from capture import EDITOR, Harness, WM_COMMAND, find_window, get_item, logical, post, report_latency, send, state, text, until
from ui_chrome import VK_ESCAPE, accessible, command, marks, modern, press, seed_study
from ui_editor import EM_SETSEL, save_png, type_text, window_long, window_visible
from ui_library import find_child, focus, size
from ui_sheets import is_window

SETTINGS, DARK, LIGHT, SAVE, FINISH, WM_CHAR, WM_HOTKEY, BM_CLICK, VK_SPACE = 315, 228, 227, 201, 202, 0x102, 0x312, 0xF5, 0x20
TOGGLE, FOLDER, CHANGE, USUAL, STATUS_LINE, SECTION = 564, 565, 566, 568, 569, 574
OURS = re.compile(r"Paperly backup \d{4}-\d\d-\d\d \([\w-]+\)\.sqlite3$")


def delay(ms):
    os.environ["PAPERLY_TEST_BACKUP_DELAY"] = str(ms)


def setting(h, key):
    value = C.create_unicode_buffer(1024)
    C.windll.kernel32.GetPrivateProfileStringW("Editor", key, "", value, 1024, str(h.library / "writing.ini"))
    return value.value


def write_setting(h, key, value):
    assert C.windll.kernel32.WritePrivateProfileStringW("Editor", key, str(value), str(h.library / "writing.ini"))


def copies(folder):
    return sorted(p.name for p in folder.iterdir()) if folder.is_dir() else []


def intact(path, notes):
    with closing(sqlite3.connect(f"file:{path}?mode=ro", uri=True)) as db:
        assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        assert db.execute("SELECT count(*) FROM notes").fetchone() == (notes,), path


def seen(h, name, before=0, seconds=20):
    until(lambda: len(marks(h, name)) > before, name, seconds)


def start(h, seeded=True):
    if seeded:
        seed_study(h)
        modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "ready")
    return app, frame, editor


def settings(frame):
    if not (view := find_child(frame, None, "Paperly.Settings", None)) or not window_visible(view):
        command(frame, SETTINGS)
    view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings")
    until(lambda: window_visible(view), "Settings shown")
    page = next(p for p in iter_children(view) if get_item(p, TOGGLE))
    return view, page


def iter_children(parent):
    child = find_child(parent, None, None, None)
    while child:
        yield child
        child = find_child(parent, child, None, None)


def click(page, control):
    send(get_item(page, control), BM_CLICK, 0, 0)


def journey(h, results):
    delay(1500)
    app, frame, editor = start(h)
    folder = h.library / "Backups"

    # 1. The day's copy is made without being asked, and Settings says when.
    seen(h, "BackupSaved")
    ready, begun = int(marks(h, "RestoredNoteEditable")[-1][0]), int(marks(h, "BackupStarted")[-1][0])
    assert begun - ready >= 1400000, "not before its time"
    made = copies(folder)
    assert len(made) == 1 and OURS.match(made[0]), made
    intact(folder / made[0], 6)
    assert abs(int(setting(h, "lastBackup")) - time.time()) < 60
    view, page = settings(frame)
    assert text(get_item(page, STATUS_LINE)).startswith("Last daily copy: today "), text(get_item(page, STATUS_LINE))
    assert text(get_item(page, FOLDER)) == str(folder)
    assert window_long(get_item(page, USUAL), -16) & 0x08000000, "the usual folder is in use"

    # 2. The switch by keyboard, kept in writing.ini.
    C.windll.user32.PostMessageW(frame, WM_COMMAND, 331, 0)
    until(lambda: focus(app) == get_item(page, TOGGLE), "the command goes to the switch")
    press(get_item(page, TOGGLE), VK_SPACE)
    C.windll.user32.PostMessageW(get_item(page, TOGGLE), 0x101, VK_SPACE, 0xC0000001)
    until(lambda: setting(h, "autoBackup") == "0", "off")
    press(focus(app), VK_ESCAPE)
    until(lambda: not window_visible(view), "Settings closed")
    h.close(app, frame)

    # 3. Off means off, and on again finds today's copy there.
    started = len(marks(h, "BackupStarted"))
    app, frame, editor = start(h, False)
    time.sleep(2.5)
    assert len(marks(h, "BackupStarted")) == started, "switched off"
    view, page = settings(frame)
    click(page, TOGGLE)
    seen(h, "BackupNotNeeded")
    assert copies(folder) == made, "one copy a day"
    h.close(app, frame)

    # 4. Yesterday's copy does not count for today.
    (folder / made[0]).rename(folder / re.sub(r"\d{4}-\d\d-\d\d", "2020-01-01", made[0]))
    saved = len(marks(h, "BackupSaved"))
    app, frame, editor = start(h, False)
    seen(h, "BackupSaved", saved)
    assert len(copies(folder)) == 2, copies(folder)
    h.close(app, frame)
    results["journey"] = "one checked copy a day, its time in Settings, the switch, and after a restart"


def folder(h, results):
    delay(1500)
    seed_study(h)
    modern(h)
    chosen = h.library / "D\u0935\u093e % drive"
    write_setting(h, "backupFolder", "".join(c if 0x20 <= ord(c) < 0x7f and c != "%" else f"%{ord(c):04x}" for c in str(chosen)))
    app, frame, editor = start(h, False)

    # 1. A chosen folder that is gone is said once, with a way to Settings, and is never made.
    seen(h, "BackupFailed")
    toast = until(lambda: find_child(frame, None, "Paperly.Toast", None), "toast")
    until(lambda: window_visible(toast), "the toast shows")
    assert text(get_item(toast, 1)) == "Today\u2019s backup was not made", text(get_item(toast, 1))
    assert focus(app) == editor, "typing goes on"
    send(get_item(toast, 2), BM_CLICK, 0, 0)
    until(lambda: (v := find_child(frame, None, "Paperly.Settings", None)) and window_visible(v), "the toast opens Settings")
    view, page = settings(frame)
    until(lambda: focus(app) == get_item(page, TOGGLE), "Settings opens at the backup")
    said = text(get_item(page, STATUS_LINE))
    assert "The folder is not there" in said and "No daily copy yet." in said, said
    assert text(get_item(page, FOLDER)) == str(chosen) and not chosen.exists() and not (h.library / "Backups").exists()

    # 2. Change folder opens the Windows dialog; Cancel changes nothing.
    post(get_item(page, CHANGE), BM_CLICK, 0, 0)
    dialog = until(lambda: find_window("#32770", "Choose a folder for daily backups"), "the folder dialog", 15)
    time.sleep(0.5)
    post(dialog, WM_COMMAND, 2, 0)
    until(lambda: not is_window(dialog), "cancelled", 10)
    assert text(get_item(page, FOLDER)) == str(chosen)

    # 3. When the folder is back, turning the switch off and on makes the copy there.
    chosen.mkdir()
    other = chosen / "someone else's.sqlite3"
    other.write_bytes(b"x")
    click(page, TOGGLE)
    click(page, TOGGLE)
    seen(h, "BackupSaved")
    assert len(copies(chosen)) == 2 and other.exists()
    until(lambda: text(get_item(page, STATUS_LINE)).startswith("Last daily copy: today"), "the problem is gone")

    # 4. The usual folder again: a copy goes there at once, and the focus stays on a button that works.
    C.windll.user32.PostMessageW(frame, WM_COMMAND, 331, 0)
    click(page, USUAL)
    seen(h, "BackupSaved", 1)
    assert setting(h, "backupFolder") == "" and len(copies(h.library / "Backups")) == 1 and len(copies(chosen)) == 2
    h.close(app, frame)
    results["folder"] = "a missing folder is said and not made, any script in its name, the dialog, and the usual one again"


def enlarge(h, notes=400, size_each=40000):
    """Notes with text of their own, so that a copy takes many steps."""
    seed_study(h)
    modern(h)
    import random
    words = random.Random(3)
    with closing(sqlite3.connect(h.database)) as db, db:
        for n in range(1000, 1000 + notes):
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,2,?,?,1,'seed',?,?)""", (n, f"seed-{n}", f"Large {n}", n - 2000, 1024 * n))
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,1024,?)",
                       (n * 100, n, " ".join(f"{words.getrandbits(40):x}" for _ in range(size_each // 11))))
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) VALUES(?,?,0,?,0)",
                       (n, n * 100, n * 100))
            db.execute("INSERT INTO block_identities VALUES(?,?)", (n * 100, n))
    return notes + 6


def pauses(h, results):
    delay(1200)
    notes = enlarge(h)
    folder = h.library / "Backups"
    app, frame, editor = start(h, False)
    send(editor, EM_SETSEL, 0, 0)

    # 1. While keys come, it waits; what is typed is saved meanwhile. Then it finishes.
    began = time.monotonic()
    typed = 0
    while time.monotonic() - began < 6:
        type_text(editor, "x")
        typed += 1
        time.sleep(0.1)
    assert marks(h, "BackupStarted") and not marks(h, "BackupSaved"), "it waits for the keyboard"
    assert not [n for n in copies(folder) if OURS.match(n)], copies(folder)
    until(lambda: logical(text(editor)).startswith("x" * typed + "Collections"), "typed")
    with closing(sqlite3.connect(h.database)) as db:
        until(lambda: db.execute("SELECT derived_title FROM notes WHERE id=10").fetchone()[0].startswith("xxxx"), "saved while it waits")

    # 2. Quick Note stops it, and leaves nothing behind. It starts over afterwards.
    post(frame, WM_HOTKEY, 1, 0)
    until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note opens")
    seen(h, "BackupStopped")
    assert copies(folder) == [], copies(folder)
    started = len(marks(h, "BackupStarted"))
    time.sleep(3)
    assert len(marks(h, "BackupStarted")) == started, "never beside Quick Note"
    command(frame, FINISH)
    until(lambda: text(frame) == "Paperly", "back to the note")
    seen(h, "BackupSaved", 0, 60)
    made = copies(folder)
    assert len(made) == 1 and OURS.match(made[0]), made
    intact(folder / made[0], notes)
    h.close(app, frame)

    # 3. Closing half-way: Paperly ends at once and leaves nothing, and the next start makes the copy.
    (folder / made[0]).unlink()
    before = len(marks(h, "BackupStarted"))
    app, frame, editor = start(h, False)
    while len(marks(h, "BackupStarted")) == before:
        type_text(editor, "y")
        time.sleep(0.05)
    began = time.monotonic()
    h.close(app, frame)
    took = time.monotonic() - began
    assert took < 3 and copies(folder) == [], (took, copies(folder))
    app, frame, editor = start(h, False)
    seen(h, "BackupSaved", 1, 60)
    h.close(app, frame)
    results["pauses"] = "waits for typing, stops for Quick Note and for closing, leaves nothing half-made"


def classic(h, results):
    delay(500)
    seed_study(h)
    app, frame, editor = start(h, False)
    time.sleep(2)
    assert not marks(h, "BackupStarted") and not (h.library / "Backups").exists()
    h.close(app, frame)
    results["classic"] = "makes no daily copy"


def screens(h, results):
    delay(500)
    app, frame, editor = start(h)
    seen(h, "BackupSaved")
    size(frame, 1320, 900)
    shots = h.evidence / "shots"
    shots.mkdir(parents=True, exist_ok=True)
    view, page = settings(frame)
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        post(frame, WM_COMMAND, 331, 0)
        send(get_item(view, SECTION), BM_CLICK, 0, 0)
        time.sleep(0.4)
        save_png(frame, [], shots / f"backup-{theme}.png")
    command(frame, LIGHT)
    size(frame, 620, 640)
    send(get_item(view, SECTION), BM_CLICK, 0, 0)
    time.sleep(0.4)
    save_png(frame, [], shots / "backup-small.png")
    h.close(app, frame)
    results["screens"] = "Settings in light, dark and a small window"


def p95(values):
    return round(sorted(values)[math.ceil(.95 * len(values)) - 1], 2)


def benchmark(h, results):
    """Keys that land while a copy of 10,000 notes is under way, against the same keys without one."""
    from library_ui import seed as seed_benchmark
    seed_benchmark(h)
    modern(h)
    delay(1000)
    rows = {}
    folder = h.library / "Backups"
    def keys(app, frame, editor, count, dispatch, paint, finished):
        for _ in range(count):
            # Past the second of quiet, at a changing moment, so each key arrives while the copy is working.
            time.sleep(1.06 + 0.07 * (len(dispatch) % 6))
            if finished():
                return
            before = len(marks(h, "TypedPaint"))
            begin = time.perf_counter()
            send(editor, WM_CHAR, ord("a") + len(dispatch) % 26, 0)
            dispatch.append((time.perf_counter() - begin) * 1000)
            until(lambda: len(marks(h, "TypedPaint")) > before, "typed paint", 5)
            pair = [int(t) for t, name in marks(h, "Typed") if name in ("TypedInput", "TypedPaint")][-2:]
            paint.append((pair[1] - pair[0]) / 1000)

    # Few keys fit in one copy, so "on" goes through as many copies as 40 keys take.
    for label, on in (("off", 0), ("on", 1)):
        write_setting(h, "autoBackup", on)
        dispatch, paint, runs = [], [], 0
        while len(dispatch) < 40:
            assert runs < 20, "a copy takes at least a few keys"
            runs += 1
            for name in copies(folder):
                (folder / name).unlink()
            started, saved = len(marks(h, "BackupStarted")), len(marks(h, "BackupSaved"))
            app, frame, editor = start(h, False)
            if on:
                seen(h, "BackupStarted", started)
            keys(app, frame, editor, 40 - len(dispatch), dispatch, paint, lambda: on and len(marks(h, "BackupSaved")) > saved)
            if on:
                seen(h, "BackupSaved", saved, 60)
            h.close(app, frame)
        rows[label] = {"keys": len(dispatch), "copies": runs if on else 0, "dispatch p95 ms": p95(dispatch), "dispatch max ms": round(max(dispatch), 2),
                       "paint p95 ms": p95(paint), "paint max ms": round(max(paint), 2)}
        report_latency(f"Typing dispatch, backup {label}", dispatch)
        report_latency(f"Typing input to paint, backup {label}", paint)
    # The same copy with nobody typing.
    for name in copies(folder):
        (folder / name).unlink()
    saved = len(marks(h, "BackupSaved"))
    app, frame, editor = start(h, False)
    seen(h, "BackupSaved", saved, 60)
    rows["copy seconds, undisturbed"] = round((int(marks(h, "BackupSaved")[-1][0]) - int(marks(h, "BackupStarted")[-1][0])) / 1e6, 2)
    h.close(app, frame)
    made = folder / copies(folder)[0]
    rows["size MiB"] = round(made.stat().st_size / 2**20, 1)
    # The validation a restore does.
    checker = h.executable.parents[2] / "tests" / "paperly_autobackup_test.exe"
    subprocess.run([str(checker), "restore", str(made)], check=True)
    results["benchmark"] = rows
    print(json.dumps(rows))
    assert rows["on"]["keys"] >= 40, rows
    if "release" in str(h.executable).lower():
        assert rows["on"]["dispatch p95 ms"] <= 32 and rows["on"]["paint p95 ms"] <= 32, rows


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"journey": journey, "folder": folder, "pauses": pauses, "classic": classic, "screens": screens, "benchmark": benchmark}
    results = {}
    for name in sys.argv[3:] or [r for r in runs if r != "benchmark"]:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            runs[name](h, results)
    (evidence / "ui-backup.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for name, value in results.items():
        print(f"{name}: {value}")
    print("Automatic backup checks passed.")


if __name__ == "__main__":
    main()
