"""U7 save banner (chrome=new): a library another program holds, a note changed on disk, a long wait, the page that
covers the paper, focus mode, Quick Note and a narrow window. Synthetic data only.
Usage: ui_banner.py Paperly.exe evidence-dir [errors|quick|screens ...]"""

from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, STATUS, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import VK_ESCAPE, command, modern, press, problem, seed_study
from ui_editor import EM_SETSEL, save_png, type_text, window_rect_of, window_visible
from ui_library import find_child, focus, size

BM_CLICK, VK_F6 = 0xF5, 0x75
SAVE, RETRY, COPY = 200, 204, 205
SETTINGS, LIGHT, DARK = 315, 227, 228
ACTION = 3


def banner(frame):
    found = find_child(frame, None, "Paperly.Banner", None)
    return found if found and window_visible(found) else None


def shown(frame, words):
    until(lambda: words in problem(frame), f"{words!r}, not {problem(frame)!r}", 20)
    return banner(frame)


def query(h, sql):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql).fetchall()


def busy(h):
    db = sqlite3.connect(h.database, isolation_level=None)
    db.execute("BEGIN IMMEDIATE")
    return db


def typed_note(h, app, frame, words):
    editor = get_item(frame, EDITOR)
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, words)
    until(lambda: logical(text(editor)).startswith(words), "typed")
    command(frame, SAVE)
    return editor


def errors(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    page = window_rect_of(get_item(frame, EDITOR))

    # 1. Busy: the reason, above the paper, and it stays through a Retry that fails.
    lock = busy(h)
    editor = typed_note(h, app, frame, "Kept ")
    box = shown(frame, "Couldn\u2019t save. The library is busy.")
    assert "Your text is safe in this window" in problem(frame)
    assert text(get_item(frame, STATUS)) == "Not saved"
    assert not window_visible(get_item(frame, RETRY)) and not window_visible(get_item(frame, COPY)), "the footer has no buttons"
    assert window_rect_of(box).bottom <= window_rect_of(editor).top, "above the paper"
    assert focus(app) == editor, "typing goes on"
    type_text(editor, "more ")
    until(lambda: logical(text(editor)).startswith("Kept more "), "typed on")
    # F6 reaches it, Escape goes back.
    press(editor, VK_F6)
    time.sleep(0.1)
    for _ in range(6):
        if focus(app) == get_item(box, ACTION):
            break
        press(focus(app), VK_F6)
        time.sleep(0.1)
    assert focus(app) == get_item(box, ACTION), "F6 reaches Retry"
    press(focus(app), VK_ESCAPE)
    until(lambda: focus(app) == editor, "Escape goes back to the page")
    post(get_item(box, ACTION), BM_CLICK, 0, 0)
    until(lambda: text(get_item(box, ACTION)) == "Retrying\u2026", "says it is trying")
    assert banner(frame), "the banner stays while it tries"
    until(lambda: text(get_item(box, ACTION)) == "Retry", "failed again", 20)
    assert banner(frame)

    # 2. A page over the paper starts below it.
    command(frame, SETTINGS)
    settings = until(lambda: (v := find_child(frame, None, "Paperly.Settings", None)) and window_visible(v) and v, "Settings", 10)
    assert banner(frame) and window_rect_of(banner(frame)).bottom <= window_rect_of(settings).top, "above Settings"
    command(frame, SETTINGS)
    until(lambda: not window_visible(settings), "Settings closed")

    # 3. Solved: Retry saves, the banner goes and the page has its place again.
    lock.execute("ROLLBACK")
    lock.close()
    post(get_item(box, ACTION), BM_CLICK, 0, 0)
    until(lambda: not banner(frame), "the banner goes when it is saved", 20)
    state(frame, "Saved")
    after = window_rect_of(editor)
    assert (after.top, after.bottom) == (page.top, page.bottom), "the page is back in its place"
    assert query(h, "SELECT count(*) FROM blocks WHERE text_utf8 LIKE 'Kept more %'") == [(1,)]

    # 4. Changed on disk: Keep both makes a new note, and the other one stays.
    count = h.counts()
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET rev=rev+1 WHERE id=(SELECT note_id FROM blocks WHERE text_utf8 LIKE 'Kept more %')")
    typed_note(h, app, frame, "Mine ")
    box = shown(frame, "This note changed on disk.")
    assert text(get_item(box, ACTION)) == "Keep both"
    post(get_item(box, ACTION), BM_CLICK, 0, 0)
    until(lambda: not banner(frame) and h.counts() == count + 1, "both notes are kept", 20)
    state(frame, "Saved")
    assert logical(text(editor)).startswith("Mine Kept more ")
    h.close(app, frame)
    results["errors"] = "busy with Retry, F6 and Escape, Settings below it, solved, changed on disk with Keep both"


def quick(h, results):
    modern(h)
    app = h.launch(quick=True)
    frame = h.frame(app)
    size(frame, 480, 340)
    editor = get_item(frame, EDITOR)
    lock = busy(h) if h.database.is_file() else None
    until(h.database.is_file, "database")
    lock = lock or busy(h)
    type_text(editor, "A thought")
    until(lambda: text(editor) == "A thought", "typed")
    command(frame, SAVE)
    box = shown(frame, "The library is busy")
    page, area = window_rect_of(editor), window_rect_of(box)
    assert area.bottom <= page.top and page.bottom - page.top >= 40, "the page keeps room"
    lock.execute("ROLLBACK")
    lock.close()
    post(get_item(box, ACTION), BM_CLICK, 0, 0)
    until(lambda: not banner(frame), "saved", 20)
    state(frame, "Saved")
    assert h.counts() == 1
    h.close(app, frame)
    results["quick"] = "in the smallest window, with room to write"


def screens(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    lock = busy(h)
    typed_note(h, app, frame, "Kept ")
    shown(frame, "The library is busy")
    for name, theme, width in (("light", LIGHT, 1320), ("dark", DARK, 1320), ("narrow", LIGHT, 520)):
        command(frame, theme)
        size(frame, width, 820)
        time.sleep(0.4)
        save_png(frame, [], folder / f"banner-{name}.png")
    lock.execute("ROLLBACK")
    lock.close()
    command(frame, RETRY)
    until(lambda: not banner(frame), "saved", 20)
    h.close(app, frame)
    results["screens"] = "light, dark and narrow"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"errors": errors, "quick": quick, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            runs[name](h, results)
        print(f"{name}: {results[name]}", flush=True)
    (evidence / "ui-banner.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 banner checks passed.")


if __name__ == "__main__":
    main()
