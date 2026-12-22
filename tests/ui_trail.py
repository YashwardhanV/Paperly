"""U6 Ctrl+Tab, back and forward: the last notes while Ctrl is held, Alt+Left and Alt+Right through the
notes of this session, new notes, Trash, unsaved text, the pages, Quick Note and classic. Synthetic data only.
Usage: ui_trail.py Paperly.exe evidence-dir [switch] [steps] [edges] [classic] [screens] [speed]

Every part but classic needs focus, so it runs on a private desktop of the interactive station."""

import json
import sys
import time
from contextlib import closing
from pathlib import Path
import sqlite3

from capture import EDITOR, STATUS, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import (VK_DOWN, VK_ESCAPE, VK_LEFT, VK_RETURN, VK_RIGHT, command, marks, modern, modifiers, press, press_held,
                       seed_study)
from ui_editor import EM_SETSEL, popup, save, save_png, scale, type_text, typed, window_visible
from ui_library import find_child, focus, size

VK_TAB, VK_CONTROL, WM_KEYUP = 0x09, 0x11, 0x101
BACK, FORWARD, SWITCH, NEW_NOTE, SETTINGS, SORT = 328, 329, 330, 410, 315, 327
LIGHT, DARK = 227, 228
COLLECTIONS, GENERICS, STREAMS, CELL, PHOTO, SHOPPING = ("Collections Framework", "Generics", "Streams and lambdas",
                                                         "Cell structure", "Photosynthesis", "Shopping")


def query(h, sql, *values):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql, values).fetchall()


def start(h, seeded=True):
    if seeded:
        seed_study(h)
        modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "ready")
    return app, frame, editor


def shows(app, editor, title):
    until(lambda: logical(text(editor)).split("\n")[0] == title and focus(app) == editor,
          f"{title} (have {logical(text(editor))[:30]!r})")


def menu():
    return popup("Paperly.NoteSwitcher")


def chosen(expected):
    until(lambda: text(menu()).startswith(expected + ", "), f"{expected} is chosen (have {text(menu())!r})")


def tab(frame, target, titles, release=True, shift=False):
    """Holds Ctrl, presses Tab once per title, each being the row it should reach, and lets go."""
    with modifiers(frame, ctrl=True, shift=shift):
        for title in titles:
            press(target, VK_TAB)
            until(lambda: menu() and window_visible(menu()), "the list is shown")
            chosen(title)
    if release:
        post(target, WM_KEYUP, VK_CONTROL, 1)
        until(lambda: not window_visible(menu()), "the list closes")


def alt(app, frame, editor, vk, title):
    press_held(frame, focus(app), vk, lambda: logical(text(editor)).split("\n")[0] == title, title, alt=True)
    shows(app, editor, title)


def status_is(frame, value):
    until(lambda: text(get_item(frame, STATUS)) == value, f"{value} (have {text(get_item(frame, STATUS))!r})")


def switch(h, results):
    app, frame, editor = start(h)
    shows(app, editor, COLLECTIONS)

    # 1. A new session: the latest notes of the library fill the list. The open note is first, the next one is chosen.
    tab(frame, editor, [GENERICS])
    shows(app, editor, GENERICS)

    # 2. One press goes back and forth between two notes, with unsaved text saved on the way.
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, "New ")
    until(lambda: logical(text(editor)).startswith("New Generics"), "typed")
    tab(frame, editor, [COLLECTIONS])
    shows(app, editor, COLLECTIONS)
    assert query(h, "SELECT derived_title FROM notes WHERE id=11") == [("New Generics",)]
    tab(frame, editor, ["New Generics"])
    shows(app, editor, "New Generics")

    # 3. More presses go further; Shift goes the other way and round the end.
    tab(frame, editor, [COLLECTIONS, STREAMS, CELL])
    shows(app, editor, CELL)
    tab(frame, editor, ["New Generics", COLLECTIONS])
    shows(app, editor, COLLECTIONS)
    tab(frame, editor, [SHOPPING], shift=True)
    shows(app, editor, SHOPPING)

    # 4. Esc and another key leave the page as it is; another key does its own work.
    tab(frame, editor, [COLLECTIONS], release=False)
    press(editor, VK_ESCAPE)
    until(lambda: not window_visible(menu()), "cancelled")
    post(editor, WM_KEYUP, VK_CONTROL, 1)
    time.sleep(0.3)
    shows(app, editor, SHOPPING)

    # 5. From the command list it stays open without Ctrl, for the arrows and Enter.
    command(frame, SWITCH)
    chosen(COLLECTIONS)
    press(editor, VK_DOWN)
    chosen(CELL)
    post(editor, WM_KEYUP, VK_CONTROL, 1)
    time.sleep(0.2)
    assert window_visible(menu()), "no Ctrl to let go of"
    press(editor, VK_RETURN)
    shows(app, editor, CELL)

    # 6. A click chooses a row.
    command(frame, SWITCH)
    chosen(SHOPPING)
    ratio = scale(frame)
    post(menu(), 0x202, 0, int(20 * ratio) | (int((4 + 34 * 2 + 17) * ratio) << 16))
    shows(app, editor, COLLECTIONS)
    h.close(app, frame)
    results["switch"] = "one press swaps two notes, more go further, Shift goes back, Esc cancels, a click opens"


def steps(h, results):
    app, frame, editor = start(h)
    command(frame, BACK)
    status_is(frame, "No earlier note in this session")
    tab(frame, editor, [GENERICS])
    shows(app, editor, GENERICS)
    tab(frame, editor, [COLLECTIONS, STREAMS])
    shows(app, editor, STREAMS)

    # 1. Back and forward, with the caret where it was.
    alt(app, frame, editor, VK_LEFT, GENERICS)
    send(editor, EM_SETSEL, 3, 3)
    alt(app, frame, editor, VK_LEFT, COLLECTIONS)
    command(frame, BACK)
    status_is(frame, "No earlier note in this session")
    alt(app, frame, editor, VK_RIGHT, GENERICS)
    assert send(editor, 0xB0, 0, 0) & 0xFFFF == 3, "the caret is where it was"
    alt(app, frame, editor, VK_RIGHT, STREAMS)
    command(frame, FORWARD)
    status_is(frame, "No later note in this session")

    # 2. Two quick steps, the second while the first is still loading.
    post(frame, 0x111, BACK, 0)
    post(frame, 0x111, BACK, 0)
    shows(app, editor, COLLECTIONS)
    time.sleep(0.2)
    shows(app, editor, COLLECTIONS)

    # 3. Opening another note drops what was ahead. Whether Generics finished opening on the way
    # decides if it comes before Streams, so the fourth row is reached by its place.
    with modifiers(frame, ctrl=True):
        for place in (2, 3, 4):
            press(editor, VK_TAB)
            until(lambda: menu() and f", {place} of " in text(menu()), f"row {place}")
    post(editor, WM_KEYUP, VK_CONTROL, 1)
    shows(app, editor, CELL)
    command(frame, FORWARD)
    status_is(frame, "No later note in this session")
    alt(app, frame, editor, VK_LEFT, COLLECTIONS)

    # 4. From a new, empty page Back leads to the note before it. Once it is saved it is a step of its own.
    command(frame, NEW_NOTE)
    until(lambda: logical(text(editor)) == "", "new note")
    alt(app, frame, editor, VK_LEFT, COLLECTIONS)
    command(frame, NEW_NOTE)
    until(lambda: logical(text(editor)) == "", "new note")
    type_text(editor, "Fresh")
    typed(editor, "Fresh", "typed")
    alt(app, frame, editor, VK_LEFT, COLLECTIONS)
    alt(app, frame, editor, VK_RIGHT, "Fresh")
    assert query(h, "SELECT count(*) FROM notes WHERE derived_title='Fresh'") == [(1,)]
    h.close(app, frame)

    # 5. The steps belong to a session: a restart begins again.
    app, frame, editor = start(h, False)
    command(frame, BACK)
    status_is(frame, "No earlier note in this session")
    h.close(app, frame)
    results["steps"] = "Alt+Left and Alt+Right keep the caret; quick steps add up; a new note counts once saved"


def edges(h, results):
    app, frame, editor = start(h)
    tab(frame, editor, [GENERICS])
    shows(app, editor, GENERICS)
    tab(frame, editor, [COLLECTIONS, STREAMS])
    shows(app, editor, STREAMS)

    # 1. A note in Trash is passed over, by both.
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET deleted_utc=datetime('now') WHERE id=11")
    alt(app, frame, editor, VK_LEFT, COLLECTIONS)
    tab(frame, editor, [STREAMS, CELL])
    shows(app, editor, CELL)

    # 2. The pages close when a note is chosen, also the one behind them.
    command(frame, SETTINGS)
    page = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings")
    until(lambda: focus(app) != editor, "focus in Settings")
    tab(frame, focus(app), [COLLECTIONS])
    shows(app, editor, COLLECTIONS)
    assert not window_visible(page) and window_visible(editor)
    command(frame, SORT)
    page = until(lambda: find_child(frame, None, "Paperly.SortInbox", None), "Sort Inbox")
    until(lambda: focus(app) != editor, "focus in Sort Inbox")
    alt(app, frame, editor, VK_LEFT, CELL)
    assert not window_visible(page) and window_visible(editor)

    # 3. A library another program holds: the page and its text stay.
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, "Kept ")
    until(lambda: logical(text(editor)).startswith("Kept "), "typed")
    with closing(sqlite3.connect(h.database, isolation_level=None)) as db:
        db.execute("BEGIN IMMEDIATE")
        command(frame, BACK)
        until(lambda: text(get_item(frame, STATUS)).startswith("Inbox is busy"), "the failure is said", 30)
        db.execute("ROLLBACK")
    assert logical(text(editor)).startswith("Kept Cell structure")
    command(frame, 204)
    until(lambda: query(h, "SELECT derived_title FROM notes WHERE id=13") == [("Kept Cell structure",)], "saved by Retry", 15)
    h.close(app, frame)

    app = h.launch(quick=True)
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: text(editor) == "" and focus(app) == editor, "an empty Quick Note")
    type_text(editor, "Quick")
    typed(editor, "Quick", "typed")
    for number in (BACK, FORWARD, SWITCH):
        command(frame, number)
    with modifiers(frame, ctrl=True):
        press(editor, VK_TAB)
        time.sleep(0.2)
    assert not popup("Paperly.NoteSwitcher"), "Quick Note has no list"
    typed(editor, "Quick", "Quick Note stays")
    save(h, frame)
    h.close(app, frame)
    results["edges"] = "Trash is passed over, pages close, a busy library keeps the text, Quick Note has none of it"


def classic(h, results):
    seed_study(h)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).startswith(COLLECTIONS), "classic opens")
    for number in (BACK, FORWARD, SWITCH):
        command(frame, number)
    time.sleep(0.2)
    assert logical(text(editor)).startswith(COLLECTIONS) and not popup("Paperly.NoteSwitcher")
    h.close(app, frame)
    results["classic"] = "has none of the commands"


def screens(h, results):
    app, frame, editor = start(h)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        command(frame, SWITCH)
        chosen(GENERICS)
        time.sleep(0.4)
        save_png(frame, [menu()], folder / f"switcher-{theme}.png")
        press(editor, VK_ESCAPE)
        until(lambda: not window_visible(menu()), "closed")
    h.close(app, frame)
    results["screens"] = "the list in light and dark"


def speed(h, results):
    """The list on 10,000 notes: the key to the shown list, in the app's own trace."""
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.executemany("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,2,?,?,1,'seed',?,?)""",
                       [(n, f"many-{n}", f"Many {n}", -n, 1024 * n) for n in range(100, 10100)])
        db.executemany("INSERT INTO blocks(note_id,sort_key,text_utf8) VALUES(?,1024,?)", [(n, f"Many {n}") for n in range(100, 10100)])
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id>=100")
    modern(h)
    app, frame, editor = start(h, False)
    times = []
    for _ in range(30):
        begun = time.perf_counter()
        command(frame, SWITCH)  # Sent, so it returns when the list is up.
        times.append((time.perf_counter() - begun) * 1000)
        press(editor, VK_ESCAPE)
        until(lambda: not window_visible(menu()), "closed")
    h.close(app, frame)
    times.sort()
    results["speed"] = f"list on 10,000 notes, n=30: median {times[15]:.1f} ms, p95 {times[28]:.1f} ms, max {times[-1]:.1f} ms"
    assert times[28] < 100, results["speed"]


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"switch": switch, "steps": steps, "edges": edges, "classic": classic, "screens": screens, "speed": speed}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name != "classic"
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-trail.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for name, value in results.items():
        print(f"{name}: {value}")
    print("Ctrl+Tab, back and forward checks passed.")


if __name__ == "__main__":
    main()
