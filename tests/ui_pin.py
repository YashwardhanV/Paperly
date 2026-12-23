"""U6 Pin and Today: pinning from the list, the page and the row menu's command, the pinned group's own
order, Ctrl+D for today's note and its notebook, and the Today and Ribbons rows. Synthetic data only.
Usage: ui_pin.py Paperly.exe evidence-dir [pins] [today] [notebook] [refusals] [classic] [screens]

Every part but refusals and classic needs focus in the list, sheets or menus, so it runs on a private
desktop of the interactive station."""

from contextlib import closing
import ctypes as C
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, STATUS, Harness, bind, checked, get_item, logical, post, send, state, text, until, user
from ui_chrome import (INBOX, ROW_TRASH, VK_DOWN, VK_ESCAPE, VK_LEFT, VK_RETURN, VK_RIGHT, VK_UP, command, marks, modern,
                       press, press_held, row_text, rows, seed_study, selected)
from ui_editor import EM_SETSEL, caret, save, save_png, type_text, typed
from ui_library import (REMOVE_BOOK, accept, choose_place, find_child, focus, focused, inline_value, parts, select_title, sheet,
                        size, titles)

PIN, TODAY, ROW_PIN, SETTINGS, RETRY, NEW_NOTE, RENAME_BOOK = 325, 326, 456, 315, 204, 410, 412
LIGHT, DARK, SETTINGS_PAGE, JOURNAL_BUTTON, BM_CLICK, WM_COMMAND = 227, 228, 590, 534, 0xF5, 0x111
find_menu = bind(user, "FindWindowW", C.c_void_p, C.c_wchar_p, C.c_wchar_p)


def today():
    value = C.create_unicode_buffer(64)
    checked(C.windll.kernel32.GetDateFormatEx(None, 0, None, "ddd d MMM yyyy", value, 64, None))
    return value.value


def query(h, sql, *values):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql, values).fetchall()


def dated(h):
    """(notebook, body) of every live note titled with today's date."""
    return query(h, """SELECT b.title,(SELECT group_concat(text_utf8,'|') FROM blocks WHERE note_id=n.id) FROM notes n
                       JOIN notebooks b ON b.id=n.notebook_id WHERE n.manual_title=? AND n.deleted_utc IS NULL ORDER BY n.id""",
                 today())


def pinned(h):
    return [t for t, in query(h, "SELECT derived_title FROM notes WHERE pinned_utc IS NOT NULL ORDER BY sort_key")]


def ini(h, key):
    path = h.database.parent / "writing.ini"
    return C.windll.kernel32.GetPrivateProfileIntW("Editor", key, -99, str(path))


def write(editor, value):
    """Types and waits for it: a sent command would overtake posted keys."""
    size_before = len(logical(text(editor)))
    type_text(editor, value)
    until(lambda: len(logical(text(editor))) == size_before + len(value), "typed")


def start(h, seeded=True):
    if seeded:
        seed_study(h)
        modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    return app, frame, get_item(frame, EDITOR), *parts(frame)[1:]


def to_list(app, frame, notes):
    if focus(app) != notes:
        command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")


def go(app, frame, sidebar, notes, place):
    to_list(app, frame, notes)
    press(notes, VK_LEFT)
    until(lambda: focus(app) == sidebar, "sidebar focus")
    choose_place(app, sidebar, place)
    press(sidebar, VK_RIGHT)
    until(lambda: focus(app) == notes, "back to the list")


def says(frame, value):
    until(lambda: text(get_item(frame, STATUS)) == value, value)


def pins(h, results):
    app, frame, editor, sidebar, notes = start(h)
    collections, generics, streams = "Collections Framework", "Generics", "Streams and lambdas"

    # 1. Keyboard only: reach the row, pin it, and keep the keyboard on it.
    go(app, frame, sidebar, notes, "Java Notes")
    until(lambda: titles(app, notes) == [collections, generics, streams], "notebook order")
    select_title(app, notes, streams)
    press_held(frame, notes, ord("P"), lambda: titles(app, notes) == [streams, collections, generics], "pinned to the top",
               ctrl=True, alt=True)
    says(frame, "Note pinned")
    assert ", pinned" in row_text(app, notes, 0) and ", pinned" not in row_text(app, notes, 1), rows(app, notes)
    until(lambda: selected(notes) == 0 and focus(app) == notes, "the keyboard follows the row")
    results["Narrator row"] = row_text(app, notes, 0)

    # 2. The pinned group has its own order, and neither group crosses into the other.
    select_title(app, notes, generics)
    command(frame, ROW_PIN)
    until(lambda: titles(app, notes) == [generics, streams, collections], "two pins in notebook order")
    select_title(app, notes, streams)
    press_held(frame, notes, VK_UP, lambda: titles(app, notes) == [streams, generics, collections], "reorder pins",
               ctrl=True, shift=True)
    seen = len(marks(h, "LibraryViewUpdated"))
    select_title(app, notes, collections)
    press_held(frame, notes, VK_UP, lambda: len(marks(h, "LibraryViewUpdated")) > seen, "the first plain note stays",
               ctrl=True, shift=True)
    assert titles(app, notes) == [streams, generics, collections], titles(app, notes)

    # 3. The open note from the page, with text that is not saved yet.
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith(collections) and focus(app) == editor, "opened")
    send(editor, EM_SETSEL, 0, 0)
    write(editor, "Pinned ")
    press_held(frame, editor, ord("P"), lambda: len(pinned(h)) == 3, "the open note is pinned", ctrl=True, alt=True)
    says(frame, "Note pinned")
    write(editor, "twice ")
    save(h, frame)
    assert query(h, "SELECT derived_title FROM notes WHERE id=10") == [("Pinned twice " + collections,)], "no conflict after a pin"
    until(lambda: titles(app, notes)[0].startswith("Pinned twice"), "first by the notebook's order")
    assert focus(app) == editor
    command(frame, PIN)
    says(frame, "Note unpinned")

    # 4. Recent keeps its order and names the pins. A pin outlives a restart, and Trash and back.
    go(app, frame, sidebar, notes, "Recent")
    until(lambda: len(titles(app, notes)) == 6, "Recent")
    by_activity = [t for t, in query(h, "SELECT derived_title FROM notes ORDER BY activity DESC")]
    assert titles(app, notes) == by_activity, titles(app, notes)
    assert [", pinned" in value for value in rows(app, notes)].count(True) == 2, rows(app, notes)
    h.close(app, frame)
    app, frame, editor, sidebar, notes = start(h, False)
    go(app, frame, sidebar, notes, "Java Notes")
    until(lambda: titles(app, notes)[:2] == [streams, generics], "pins after a restart")
    select_title(app, notes, generics)
    command(frame, ROW_TRASH)
    until(lambda: generics not in titles(app, notes), "trashed")
    command(frame, 452)
    until(lambda: titles(app, notes)[:2] == [streams, generics], "Undo brings back the note and its pin")
    to_list(app, frame, notes)
    select_title(app, notes, streams)
    press_held(frame, notes, ord("P"), lambda: titles(app, notes)[0] == generics, "unpinned", ctrl=True, alt=True)
    h.close(app, frame)
    assert pinned(h) == [generics], pinned(h)
    results["pin"] = "Ctrl+Alt+P and the row command; pins first, ordered among themselves, kept by save, restart and Trash"


def todays(h, results):
    app, frame, editor, sidebar, notes = start(h)
    title = today()

    # 1. The first use makes the notebook and the note, ready to type.
    whole = logical(text(editor))
    send(editor, EM_SETSEL, 0, 0)
    write(editor, "Unsaved ")
    press_held(frame, editor, ord("D"), lambda: dated(h) and logical(text(editor)) == "", "today's note", ctrl=True)
    assert [book for book, _ in dated(h)] == ["Journal"], dated(h)
    assert query(h, "SELECT derived_title FROM notes WHERE id=10")[0][0].startswith("Unsaved "), "the open note was saved first"
    until(lambda: titles(app, notes) == [title] and focus(app) == editor, "its notebook is shown")
    assert any(v.startswith("Journal, notebook, 1 note") for v in rows(app, sidebar)), rows(app, sidebar)
    write(editor, "Morning")
    save(h, frame)
    assert dated(h) == [("Journal", "Morning")], dated(h)

    # 2. Again from the note itself and from another one: the same note, caret at the end.
    send(editor, EM_SETSEL, 0, 0)
    press_held(frame, editor, ord("D"), lambda: caret(editor) == (7, 7), "caret at the end", ctrl=True)
    go(app, frame, sidebar, notes, "Java Notes")
    select_title(app, notes, "Generics")
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith("Generics"), "another note")
    press_held(frame, editor, ord("D"), lambda: logical(text(editor)) == "Morning" and caret(editor) == (7, 7),
               "today's note again", ctrl=True)
    write(editor, " run")
    typed(editor, "Morning run", "typing goes on at the end")
    save(h, frame)
    assert dated(h) == [("Journal", "Morning run")], dated(h)

    # 3. The Today row: arrows pass it, Enter opens it.
    go(app, frame, sidebar, notes, "Java Notes")
    select_title(app, notes, "Generics")
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith("Generics"), "another note")
    opened = len(marks(h, "TodayOpened"))
    to_list(app, frame, notes)
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Recent")
    until(lambda: len(titles(app, notes)) == 7, "Recent")
    press(sidebar, VK_UP)
    until(lambda: row_text(app, sidebar, focused(sidebar)).startswith("Today,"), "on the Today row")
    time.sleep(0.2)
    assert len(marks(h, "TodayOpened")) == opened and len(titles(app, notes)) == 7, "arrows open nothing"
    press(sidebar, VK_RETURN)
    until(lambda: logical(text(editor)) == "Morning run" and focus(app) == editor, "Enter opens today's note")
    until(lambda: titles(app, notes) == [title], "Journal is shown")

    # 4. In Trash it is not today's note any more.
    to_list(app, frame, notes)
    select_title(app, notes, title)
    command(frame, ROW_TRASH)
    until(lambda: not titles(app, notes), "trashed")
    command(frame, TODAY)
    until(lambda: dated(h) == [("Journal", "")] and logical(text(editor)) == "", "a new note for today")
    until(lambda: titles(app, notes) == [title], "listed")

    # 5. Ribbons lists the notes that hold one, and a new note there goes to Inbox.
    go(app, frame, sidebar, notes, "Ribbons")
    until(lambda: len(titles(app, notes)) == 2, "two notes with ribbons")
    assert titles(app, notes)[1] == "Cell structure" and any(v == "Ribbons, 2 notes" for v in rows(app, sidebar)), titles(app, notes)
    select_title(app, notes, "Cell structure")
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith("Cell structure"), "opened from Ribbons")
    assert len(titles(app, notes)) == 2, "Ribbons stays"
    command(frame, NEW_NOTE)
    until(lambda: logical(text(editor)) == "", "new note")
    write(editor, "From ribbons")
    save(h, frame)
    assert query(h, "SELECT notebook_id FROM notes WHERE derived_title='From ribbons'") == [(1,)]
    h.close(app, frame)
    assert whole
    results["today"] = "Ctrl+D saves the open note, makes Journal once, reopens the same note with the caret at the end"
    results["rows"] = "arrows pass Today, Enter opens it; Ribbons lists notes with one"


def notebook(h, results):
    app, frame, editor, sidebar, notes = start(h)

    # 1. Settings: the menu under the button chooses the notebook.
    def choose(downs, expected):
        post(frame, WM_COMMAND, SETTINGS, 0)
        view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings")
        button = until(lambda: get_item(get_item(view, SETTINGS_PAGE), JOURNAL_BUTTON), "the button")
        until(lambda: focus(app) != editor, "focus in Settings")
        before = text(button)
        post(button, BM_CLICK, 0, 0)
        until(lambda: find_menu("#32768", None), "the menu")
        for _ in range(downs):
            press(frame, VK_DOWN)
        press(frame, VK_RETURN)
        until(lambda: not find_menu("#32768", None) and ini(h, "journal") == expected, "chosen")
        press(focus(app), VK_ESCAPE)
        until(lambda: focus(app) == editor, "Settings closed")
        return before
    # Journal (created on first use), Inbox, Java Notes, Biology.
    choose(3, 2)
    command(frame, TODAY)
    until(lambda: [book for book, _ in dated(h)] == ["Java Notes"], "today's note in the chosen notebook")
    write(editor, "Lecture")
    save(h, frame)
    assert not query(h, "SELECT id FROM notebooks WHERE title='Journal'"), "no Journal made"

    # 2. Removing that notebook returns Today to Journal.
    go(app, frame, sidebar, notes, "Java Notes")
    post(frame, WM_COMMAND, REMOVE_BOOK, 0)
    accept(sheet("Remove notebook"), 6)
    until(lambda: ini(h, "journal") == 0, "the choice is forgotten")
    until(lambda: not any(v.startswith("Java Notes") for v in rows(app, sidebar)), "removed")
    command(frame, TODAY)
    until(lambda: [book for book, _ in dated(h)] == ["Inbox", "Journal"], f"Journal {dated(h)}")
    until(lambda: any(v.startswith("Journal, notebook, 1 note") for v in rows(app, sidebar)), "Journal shown")

    # 3. A renamed notebook is still Today's, also after a restart.
    journal, = query(h, "SELECT id FROM notebooks WHERE title='Journal'")[0]
    assert ini(h, "journal") == journal
    to_list(app, frame, notes)
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Journal")
    post(frame, WM_COMMAND, RENAME_BOOK, 0)
    inline_value(sidebar, "Diary & log")
    until(lambda: any(v.startswith("Diary & log, notebook") for v in rows(app, sidebar)), "renamed")
    h.close(app, frame)
    app, frame, editor, sidebar, notes = start(h, False)
    command(frame, TODAY)
    until(lambda: logical(text(editor)) == "" and titles(app, notes) == [today()], "the renamed notebook")
    assert [book for book, _ in dated(h)] == ["Inbox", "Diary & log"], dated(h)
    h.close(app, frame)
    results["notebook"] = "chosen in Settings; removing it falls back to Journal; a rename keeps it"


def refusals(h, results):
    app, frame, editor, _, notes = start(h)
    # A library another program holds: nothing is lost, and Ctrl+D works again afterwards.
    whole = logical(text(editor))
    with closing(sqlite3.connect(h.database, isolation_level=None)) as db:
        db.execute("BEGIN IMMEDIATE")
        command(frame, TODAY)
        until(lambda: text(get_item(frame, STATUS)) not in ("Saved", "Saving…", ""), "the failure is said", 30)
        said = text(get_item(frame, STATUS))
        db.execute("ROLLBACK")
    assert logical(text(editor)) == whole and not dated(h), "the page stays"
    command(frame, RETRY)
    until(lambda: query(h, "SELECT id FROM notebooks WHERE title='Journal'"), "Retry makes the notebook", 15)
    until(lambda: any(v.startswith("Journal") for v in rows(app, parts(frame)[1])), "listed")
    command(frame, TODAY)
    until(lambda: [book for book, _ in dated(h)] == ["Journal"], "today's note")
    # An empty new note has nothing to pin.
    command(frame, NEW_NOTE)
    until(lambda: logical(text(editor)) == "", "new note")
    command(frame, PIN)
    says(frame, "Write or name this note first.")
    write(editor, "Pin me")
    typed(editor, "Pin me", "typed")
    command(frame, PIN)
    until(lambda: pinned(h) == ["Pin me"], "a new note is saved, then pinned")
    h.close(app, frame)

    app = h.launch(quick=True)
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: text(editor) == "", "an empty Quick Note")
    write(editor, "Quick")
    command(frame, TODAY)
    command(frame, PIN)
    typed(editor, "Quick", "Quick Note stays")
    save(h, frame)
    h.close(app, frame)
    assert pinned(h) == ["Pin me"] and len(dated(h)) == 1
    results["refusals"] = f"a busy library says “{said}” and keeps the page; Quick Note has neither command"


def classic(h, results):
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET pinned_utc=datetime('now') WHERE id=12")
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).startswith("Collections"), "classic opens")
    command(frame, TODAY)
    command(frame, PIN)
    send(editor, EM_SETSEL, 0, 0)
    write(editor, "Edited ")
    save(h, frame)
    h.close(app, frame)
    assert not dated(h) and pinned(h) == ["Streams and lambdas"] and ini(h, "journal") == -99
    results["classic"] = "has neither command, keeps pins, writes no new setting"


def screens(h, results):
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET pinned_utc=datetime('now') WHERE id IN (11,12)")
    modern(h)
    app, frame, editor, sidebar, notes = start(h, False)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    go(app, frame, sidebar, notes, "Java Notes")
    until(lambda: titles(app, notes)[0] == "Generics", "pins")
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        time.sleep(0.4)
        save_png(frame, [], folder / f"pins-{theme}.png")
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Today")
    time.sleep(0.3)
    save_png(frame, [], folder / "today-row-dark.png")
    command(frame, TODAY)
    until(lambda: dated(h), "today's note")
    command(frame, LIGHT)
    time.sleep(0.4)
    save_png(frame, [], folder / "today-light.png")
    size(frame, 1000, 700)
    time.sleep(0.4)
    save_png(frame, [], folder / "rail-light.png")
    size(frame, 1320, 820)
    post(frame, WM_COMMAND, SETTINGS, 0)
    view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings")
    until(lambda: focus(app) != editor, "Settings focus")
    C.windll.user32.PostMessageW(C.c_void_p(get_item(view, 571)), BM_CLICK, 0, 0)
    time.sleep(0.4)
    save_png(frame, [], folder / "settings-light.png")
    h.close(app, frame)
    results["screens"] = "pins in light and dark, the Today row, today's note, the narrow sidebar and Settings"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"pins": pins, "today": todays, "notebook": notebook, "refusals": refusals, "classic": classic, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name not in ("refusals", "classic")
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-pin.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for key, value in results.items():
        print(f"{key}: {value}")
    print("Pin and Today checks passed.")


if __name__ == "__main__":
    main()
