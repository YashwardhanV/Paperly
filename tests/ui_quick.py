"""U7 Quick Note (chrome=new): the notebook in its title bar, typing while a note moves, Keep on top, Open in
Paperly, the notebook Settings chooses, and a chosen notebook that is removed. Synthetic data only.
Usage: ui_quick.py Paperly.exe evidence-dir [place|open|settings|screens ...]"""

from contextlib import closing as closed
import ctypes as C
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import DONE, EDITOR, WM_CLOSE, WM_COMMAND, Harness, find_window, get_item, post, state, text, until
from ui_chrome import VK_DOWN, VK_ESCAPE, VK_RETURN, accessible, command, modern, press, seed_study
from ui_editor import save_png, type_text, window_rect_of, window_visible
from ui_library import find_child, focus, size

QUICK, INBOX, SETTINGS = 201, 203, 315
BOOK, OPEN, TOP = 333, 334, 335
SETTINGS_PAGE, QUICK_BOOK = 590, 536
BM_CLICK, GWL_EXSTYLE, WS_EX_TOPMOST = 0xF5, -20, 8


def query(h, sql, *values):
    with closed(sqlite3.connect(h.database)) as db:
        return db.execute(sql, values).fetchall()


def book_id(h, name):
    return query(h, "SELECT id FROM notebooks WHERE title=?", name)[0][0]


def place_of(h, title):
    found = query(h, "SELECT k.id,k.title FROM notes n JOIN notebooks k ON k.id=n.notebook_id JOIN titles t ON t.id=n.id WHERE t.title=? AND n.deleted_utc IS NULL", title)
    return found[0] if found else None


def books(h):
    return [row[0] for row in query(h, "SELECT id FROM notebooks ORDER BY sort_key,id")]


def ini(h, key):
    try:
        lines = (h.library / "writing.ini").read_text(encoding="utf-16").replace(" ", "").splitlines()
    except PermissionError:  # Paperly is writing it.
        return None
    return next((line.split("=")[1] for line in lines if line.startswith(key + "=")), None)


def topmost(frame):
    return bool(C.windll.user32.GetWindowLongW(C.c_void_p(frame), GWL_EXSTYLE) & WS_EX_TOPMOST)


def quick(h):
    app = h.launch(quick=True)
    frame = h.frame(app)
    until(lambda: get_item(frame, BOOK) and window_visible(get_item(frame, BOOK)), "the notebook button")
    state(frame, "New note")
    return app, frame, get_item(frame, EDITOR)


def pick(h, frame, button, book):
    """Chooses book from the menu below button."""
    post(button, BM_CLICK, 0, 0)
    until(lambda: find_window("#32768", None), "the menu")
    for _ in range(books(h).index(book) + 1):
        press(frame, VK_DOWN)
    press(frame, VK_RETURN)
    until(lambda: not find_window("#32768", None), "menu closed")


def place(h, results):
    seed_study(h)
    modern(h)
    app, frame, editor = quick(h)
    java = book_id(h, "Java Notes")
    button = get_item(frame, BOOK)
    assert accessible(button)[0] == "Notebook: Inbox", accessible(button)
    # Before anything is written: the note starts there.
    pick(h, frame, button, java)
    until(lambda: accessible(button)[0] == "Notebook: Java Notes", "named")
    until(lambda: focus(app) == editor, "back to the page")
    state(frame, "New note \u00b7 Java Notes")
    type_text(editor, "Quick one")
    state(frame, "Saved to Java Notes")
    assert place_of(h, "Quick one")[0] == java
    # A saved note moves, and what is typed meanwhile is kept.
    pick(h, frame, button, 1)
    type_text(editor, " and more words typed at once")
    until(lambda: accessible(button)[0] == "Notebook: Inbox", "moved")
    until(lambda: text(editor) == "Quick one and more words typed at once", f"typing kept: {text(editor)!r}")
    state(frame, "Saved to Inbox")
    until(lambda: (place_of(h, text(editor)) or [0])[0] == 1, "in Inbox")
    # Only Close in the title bar; Keep on top is a switch.
    assert not topmost(frame)
    command(frame, TOP)
    until(lambda: topmost(frame), "on top")
    command(frame, TOP)
    until(lambda: not topmost(frame), "not on top")
    post(frame, WM_COMMAND, DONE, 0)
    h.finished(app)
    assert ini(h, "quickBook") == "0", "choosing for one note does not change the default"
    results["place"] = "starts in or moves to the chosen notebook; typing during the move is kept; Keep on top"


def opened(h, results):
    seed_study(h)
    modern(h)
    app, frame, editor = quick(h)
    size(frame, 480, 340)
    type_text(editor, "Opened note")
    state(frame, "Saved to Inbox")
    command(frame, TOP)
    until(lambda: topmost(frame), "on top")
    post(frame, WM_COMMAND, OPEN, 0)
    until(lambda: text(frame) == "Paperly", "the library window")
    until(lambda: text(editor) == "Opened note", "with this note")
    state(frame, "Saved")
    area = window_rect_of(frame)
    assert area.right - area.left > 700, "at the library's size"
    assert not topmost(frame) and not window_visible(get_item(frame, BOOK)) and not window_visible(get_item(frame, OPEN))
    # From the library, Quick Note comes and goes in the same window; Open in Paperly stays on the new note.
    command(frame, QUICK)
    until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note")
    type_text(editor, "Second quick")
    state(frame, "Saved to Inbox")
    command(frame, INBOX)
    until(lambda: text(frame) == "Paperly" and text(editor) == "Second quick", "Ctrl+O opens it too")
    command(frame, QUICK)
    until(lambda: text(frame) == "Quick Note - Paperly", "again")
    post(frame, WM_CLOSE, 0, 0)
    until(lambda: text(frame) == "Paperly" and text(editor) == "Second quick", "Close goes back")
    h.close(app, frame)
    # Quick Note keeps its own size for next time.
    app, frame, editor = quick(h)
    area = window_rect_of(frame)
    assert area.right - area.left < 700, "Quick Note is small again"
    h.close(app, frame)
    results["open"] = "opens this note at the library's size, from its own window and from the library's"


def settings(h, results):
    seed_study(h)
    modern(h)
    java = book_id(h, "Java Notes")
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    command(frame, SETTINGS)
    view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings")
    button = until(lambda: get_item(get_item(view, SETTINGS_PAGE), QUICK_BOOK), "the button")
    until(lambda: accessible(button)[0] == "Notebook for Quick Note: Inbox", "Inbox at first")
    pick(h, frame, button, java)
    until(lambda: ini(h, "quickBook") == str(java), "kept")
    until(lambda: accessible(button)[0] == "Notebook for Quick Note: Java Notes", "shown")
    press(focus(app), VK_ESCAPE)
    # From the library's window, and from its own.
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "Settings closed")
    command(frame, QUICK)
    state(frame, "New note \u00b7 Java Notes")
    type_text(editor, "From library")
    state(frame, "Saved to Java Notes")
    post(frame, WM_COMMAND, DONE, 0)
    until(lambda: text(frame) == "Paperly", "done")
    h.close(app, frame)
    app, frame, editor = quick(h)
    # Words typed at once still go there.
    type_text(editor, "On its own")
    state(frame, "Saved to Java Notes")
    h.close(app, frame)
    assert place_of(h, "From library")[0] == java and place_of(h, "On its own")[0] == java
    # A notebook that is gone: Inbox, without a problem.
    with closed(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET notebook_id=1 WHERE notebook_id=?", (java,))
        db.execute("DELETE FROM notebooks WHERE id=?", (java,))
    app, frame, editor = quick(h)
    state(frame, "New note \u00b7 Inbox")
    type_text(editor, "Safe")
    state(frame, "Saved to Inbox")
    h.close(app, frame)
    results["settings"] = "Settings chooses it, both kinds of Quick Note use it, a removed one falls back to Inbox"


def screens(h, results):
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    seed_study(h)
    for name, theme, width in (("light", 227, 480), ("dark", 228, 480), ("narrow", 227, 330), ("wide", 227, 760)):
        (h.library / "writing.ini").write_text(f"[Editor]\nchrome=new\nwelcomed=1\ntheme={theme}\n", encoding="utf-16")
        app, frame, editor = quick(h)
        size(frame, width, 340)
        type_text(editor, "Ask about the lab report")
        state(frame, "Saved to Inbox")
        if name == "dark":
            command(frame, TOP)
        time.sleep(0.4)
        save_png(frame, [], folder / f"quick-{name}.png")
        h.close(app, frame)
    results["screens"] = "light, dark with Keep on top, narrow and wide"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"place": place, "open": opened, "settings": settings, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            runs[name](h, results)
        print(f"{name}: {results[name]}", flush=True)
    (evidence / "ui-quick.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 Quick Note checks passed.")


if __name__ == "__main__":
    main()
