"""U7 undo toasts (chrome=new): a moved note, a removed notebook and a trashed note come back from
the toast, by its button and by Ctrl+Z in the library. Synthetic data only.
Usage: ui_undo.py Paperly.exe evidence-dir"""

from contextlib import closing
import json
import sqlite3
import sys
from pathlib import Path

from capture import EDITOR, WM_COMMAND, Harness, checked, get_item, logical, post, send, state, text, until
from library_ui import accept, focus
from ui_chrome import INBOX, ROW_MOVE, VK_LEFT, VK_RETURN, VK_RIGHT, command, modern, press, press_held, seed_study, window_visible
from ui_library import REMOVE_BOOK, choose_place, find_child, parts, select_title, sheet, size, titles

BM_CLICK = 0xF5
TRASH_NOTE, MOVE_PAGE = 216, 415
IDNO, IDYES = 7, 6


def library(h):
    """Where every note is: the notebooks in order, and each note's place and Trash state."""
    with closing(sqlite3.connect(h.database)) as db:
        return (db.execute("SELECT id,title,sort_key,appearance FROM notebooks ORDER BY sort_key").fetchall(),
                db.execute("SELECT id,notebook_id,sort_key,deleted_utc IS NULL FROM notes ORDER BY id").fetchall())


def journey(h, results):
    seed_study(h)
    modern(h)
    # Quick Note opens in the notebook that is removed below.
    book = next(row[0] for row in library(h)[0] if row[1] == "Java Notes")
    (h.library / "writing.ini").write_text(f"[Editor]\nchrome=new\nwelcomed=1\nquickBook={book}\n", encoding="utf-16")

    def quick_book(expected):
        def kept():
            try:
                lines = (h.library / "writing.ini").read_text(encoding="utf-16").splitlines()
            except PermissionError:  # Paperly is writing it.
                return False
            return f"quickBook={expected}" in lines
        until(kept, f"Quick Note opens in {expected}")

    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    size(frame, 1320, 820)
    _, sidebar, notes = parts(frame)
    start = library(h)

    def toast():
        found = find_child(frame, None, "Paperly.Toast", None)
        return found if found and window_visible(found) else None

    def told(words):
        shown = until(toast, f"toast: {words}")
        until(lambda: text(get_item(shown, 1)) == words, f"{words}, not {text(get_item(shown, 1))}")
        assert text(get_item(shown, 2)) == "Undo"
        return shown

    def click_undo(words):
        send(get_item(told(words), 2), BM_CLICK, 0, 0)

    def put_back(info):
        until(lambda: library(h) == start, info)
        until(lambda: not toast(), "the toast goes with its undo")

    def place(name):
        command(frame, INBOX)
        if focus(app) != notes:
            command(frame, INBOX)
        until(lambda: focus(app) == notes, "list focus")
        press(notes, VK_LEFT)
        until(lambda: focus(app) == sidebar, "sidebar focus")
        choose_place(app, sidebar, name)

    def rows_of(name, expected):
        place(name)
        press(sidebar, VK_RIGHT)
        until(lambda: titles(app, notes) == expected, f"{name} rows")

    java = ["Collections Framework", "Generics", "Streams and lambdas"]

    # 1. A row moved to another notebook, and Ctrl+Z in the list.
    rows_of("Java Notes", java)
    select_title(app, notes, "Generics")
    checked(post(frame, WM_COMMAND, ROW_MOVE, 0))
    accept(sheet("Move note"))
    told("Moved \u201cGenerics\u201d to Inbox")
    until(lambda: titles(app, notes) == [java[0], java[2]], "moved out")
    until(lambda: focus(app) == notes, "focus back in the list")
    press_held(frame, notes, ord("Z"), lambda: titles(app, notes) == java, "undo the move", ctrl=True)
    put_back("the note is back in its old place")

    # 2. The open note moved from the editor, and the toast's button.
    select_title(app, notes, "Collections Framework")
    press(notes, VK_RETURN)
    until(lambda: focus(app) == editor and logical(text(editor)).startswith("Collections"), "open note")
    checked(post(frame, WM_COMMAND, MOVE_PAGE, 0))
    accept(sheet("Move note"))
    click_undo("Moved \u201cCollections Framework\u201d to Inbox")
    put_back("the open note is back")
    assert logical(text(editor)).startswith("Collections")

    # 3. A notebook whose notes went to Inbox, while one of them is open. Its next save stays right.
    place("Java Notes")
    checked(post(frame, WM_COMMAND, REMOVE_BOOK, 0))
    accept(sheet("Remove notebook"), IDYES)
    told("Removed \u201cJava Notes\u201d")
    assert len(library(h)[0]) == len(start[0]) - 1
    quick_book(0)
    click_undo("Removed \u201cJava Notes\u201d")
    put_back("the notebook and its order are back")
    quick_book(book)

    # 4. A notebook whose notes went to Trash: the open one is opened again.
    place("Java Notes")
    checked(post(frame, WM_COMMAND, REMOVE_BOOK, 0))
    accept(sheet("Remove notebook"), IDNO)
    told("Removed \u201cJava Notes\u201d")
    until(lambda: not logical(text(editor)).startswith("Collections"), "another note is shown")
    click_undo("Removed \u201cJava Notes\u201d")
    put_back("nothing is left in Trash")
    until(lambda: logical(text(editor)).startswith("Collections"), "the open note is open again")
    state(frame, "Saved")

    # 5. The open note to Trash without a question.
    checked(post(frame, WM_COMMAND, TRASH_NOTE, 0))
    until(lambda: not logical(text(editor)).startswith("Collections"), "trashed")
    click_undo("Moved \u201cCollections Framework\u201d to Trash")
    until(lambda: logical(text(editor)).startswith("Collections"), "restored")
    put_back("the note left Trash")

    results["undo"] = "row move (Ctrl+Z), open note move, notebook to Inbox, notebook to Trash, trash (button)"
    h.close(app, frame)
    assert library(h) == start


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    results = {}
    with Harness(exe, evidence, interactive_station=True, clipboard_free=True) as h:
        journey(h, results)
    (evidence / "ui-undo.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 undo journey passed.")


if __name__ == "__main__":
    main()
