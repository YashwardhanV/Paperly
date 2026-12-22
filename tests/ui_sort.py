"""U6 Sort Inbox: one Inbox note at a time, filed, pinned, trashed or skipped with one key, the
suggested notebook, undo, a new notebook, the open note, a busy library and many notebooks.
Synthetic data only.
Usage: ui_sort.py Paperly.exe evidence-dir [keys] [opened] [many] [refusals] [classic] [screens]

Every part but classic needs focus or sheets, so it runs on a private desktop of the interactive station."""

from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, STATUS, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import INBOX, VK_ESCAPE, VK_LEFT, VK_RIGHT, accessible, command, marks, modern, press, press_held, rows, seed_study
from ui_editor import EM_SETSEL, save, save_png, type_text, window_visible
from ui_library import accept, choose_place, find_child, focus, parts, select_title, sheet, size, titles

SORT, WM_COMMAND, BM_CLICK, VK_DELETE = 327, 0x111, 0xF5, 0x2E
LIGHT, DARK = 227, 228
CLOSE, PIN, TRASH, SKIP, UNDO, AGAIN, TITLE, DETAIL, TILE = 2, 3, 4, 5, 6, 7, 8, 9, 20
EXTRA = [("Wildcard question", ["Wildcard question", "How do wildcards relate to type parameters?"]),
         ("Organelle quiz", ["Organelle quiz", "The nucleus and mitochondria, for Monday."]),
         ("Phone bill", ["Phone bill", "Pay it before Friday."])]


def query(h, sql, *values):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql, values).fetchall()


def add_notes(h, notes, first=30, book=1):
    with closing(sqlite3.connect(h.database)) as db, db:
        for n, (title, blocks) in enumerate(notes, start=first):
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,?,?,?,1,'seed',?,?)""", (n, book, f"seed-{n}", title, 100 - n, 1024 * n))
            db.executemany("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)",
                           [(n * 100 + j, n, (j + 1) * 1024, line) for j, line in enumerate(blocks)])
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) "
                       "VALUES(?,?,0,?,0)", (n, n * 100, n * 100))
            db.execute("""INSERT INTO revisions(note_id,revision,created_utc,title,body_utf8,caret_u16,first_visible_u16,
                          legacy_first_visible_line,block_ids,spans) VALUES(?,1,datetime('now','-2 hours'),?,?,0,0,0,'','')""",
                       (n, title, "\n".join(blocks)))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id>=?", (first,))


def place_of(h, title):
    """(notebook id, in Trash, pinned, sort key)"""
    return query(h, "SELECT notebook_id,deleted_utc IS NOT NULL,pinned_utc IS NOT NULL,sort_key FROM notes WHERE derived_title=?",
                 title)[0]


def start(h, extra=EXTRA):
    seed_study(h)
    add_notes(h, extra)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    return app, frame, get_item(frame, EDITOR)


def open_sort(h, app, frame):
    before = len(marks(h, "SortOpen"))
    command(frame, SORT)
    until(lambda: len(marks(h, "SortOpen")) > before, "Sort Inbox opens")
    page = find_child(frame, None, "Paperly.SortInbox", None)
    until(lambda: focus(app) == get_item(page, 1), "focus in the note")
    return page


def on_card(page, title):
    until(lambda: text(get_item(page, TITLE)) == title, f"{title} is shown (have {text(get_item(page, TITLE))})")


def key(app, vk):
    press(focus(app), vk)


def tiles(page):
    return [text(get_item(page, TILE + i)) for i in range(12) if window_visible(get_item(page, TILE + i))]


def keys(h, results):
    app, frame, editor = start(h)
    page = open_sort(h, app, frame)
    _, sidebar, notes = parts(frame)
    assert not window_visible(editor) and not window_visible(notes), "the page takes the list's and the note's place"

    # 1. The first note, without its title in the text, and the notebooks by number.
    on_card(page, "Shopping")
    assert logical(text(get_item(page, 1))) == "Bread, milk, coffee beans.", text(get_item(page, 1))
    assert tiles(page) == ["Move to Java Notes, key 1", "Move to Biology, key 2", "New notebook…, key N"], tiles(page)
    assert accessible(get_item(page, 1))[0] == "Shopping"

    # 2. Skip leaves it, and the suggestion is the notebook with similar notes.
    key(app, VK_RIGHT)
    on_card(page, "Wildcard question")
    until(lambda: tiles(page)[0] == "Move to Java Notes, key 1, suggested", "Java is suggested")
    assert not tiles(page)[1].endswith("suggested")
    before = place_of(h, "Wildcard question")
    key(app, ord("1"))
    on_card(page, "Organelle quiz")
    assert place_of(h, "Wildcard question")[0] == 2
    until(lambda: tiles(page)[1] == "Move to Biology, key 2, suggested", "Biology is suggested")
    assert not tiles(page)[0].endswith("suggested")

    # 3. Undo brings the note back to its own place in Inbox; a second one undoes the skip.
    press_held(frame, focus(app), ord("Z"), lambda: text(get_item(page, TITLE)) == "Wildcard question", "undo a move", ctrl=True)
    assert place_of(h, "Wildcard question") == before, place_of(h, "Wildcard question")
    press_held(frame, focus(app), ord("Z"), lambda: text(get_item(page, TITLE)) == "Shopping", "undo a skip", ctrl=True)
    key(app, VK_RIGHT)
    on_card(page, "Wildcard question")

    # 4. P pins and stays; the pin goes with the note.
    key(app, ord("P"))
    until(lambda: text(get_item(page, PIN)) == "Unpin, key P", "pinned")
    key(app, ord("1"))
    on_card(page, "Organelle quiz")
    assert place_of(h, "Wildcard question")[:3] == (2, 0, 1)

    # 5. Del trashes, and undo restores.
    key(app, VK_DELETE)
    on_card(page, "Phone bill")
    assert place_of(h, "Organelle quiz")[1] == 1
    time.sleep(0.3)
    assert not any("suggested" in tile for tile in tiles(page)), "nothing is like this note"
    press_held(frame, focus(app), ord("Z"), lambda: text(get_item(page, TITLE)) == "Organelle quiz", "undo Trash", ctrl=True)
    assert place_of(h, "Organelle quiz")[:2] == (1, 0)

    # 6. A held key files one note only.
    post(focus(app), 0x100, ord("2"), 1)
    post(focus(app), 0x100, ord("2"), 1 | 1 << 30)
    on_card(page, "Phone bill")
    time.sleep(0.3)
    assert place_of(h, "Phone bill")[0] == 1 and place_of(h, "Organelle quiz")[0] == 3

    # 7. The end says what was left; going through it again ends on an empty Inbox.
    key(app, VK_DELETE)
    on_card(page, "That was the last note")
    assert text(get_item(page, DETAIL)) == "1 note is still in Inbox.", text(get_item(page, DETAIL))
    until(lambda: focus(app) == get_item(page, AGAIN), "the button has focus")
    post(get_item(page, AGAIN), BM_CLICK, 0, 0)
    on_card(page, "Shopping")
    until(lambda: focus(app) == get_item(page, 1), "focus in the note again")
    key(app, ord("2"))
    on_card(page, "Inbox is empty")
    press_held(frame, focus(app), ord("Z"), lambda: text(get_item(page, TITLE)) == "Shopping", "undo from the end", ctrl=True)
    until(lambda: focus(app) == get_item(page, 1), "focus follows")
    key(app, ord("2"))
    on_card(page, "Inbox is empty")

    # 8. Esc returns to the page, and the lists agree.
    key(app, VK_ESCAPE)
    until(lambda: focus(app) == editor and window_visible(editor) and not window_visible(page), "closed")
    until(lambda: any(v.startswith("Inbox") for v in rows(app, sidebar)) and not titles(app, notes), "Inbox is listed empty")
    assert query(h, "SELECT count(*) FROM notes WHERE notebook_id=1 AND deleted_utc IS NULL") == [(0,)]
    h.close(app, frame)
    results["keys"] = "1-9, P, Del, Right, Ctrl+Z and Esc; suggestions from similar notes; undo restores place and Trash"


def opened(h, results):
    app, frame, editor = start(h)
    _, sidebar, notes = parts(frame)

    # 1. The open note is in Inbox, with text that is not saved yet.
    command(frame, INBOX)
    until(lambda: "Shopping" in titles(app, notes), "Inbox")
    select_title(app, notes, "Shopping")
    press(notes, 0x0D)
    until(lambda: logical(text(editor)).startswith("Shopping") and focus(app) == editor, "opened")
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, "Weekly ")
    until(lambda: logical(text(editor)).startswith("Weekly Shopping"), "typed")
    page = open_sort(h, app, frame)
    on_card(page, "Weekly Shopping")

    # 2. Filing it keeps the page behind it whole: typing goes on in its new notebook.
    key(app, ord("2"))
    on_card(page, "Wildcard question")
    key(app, VK_ESCAPE)
    until(lambda: focus(app) == editor, "closed")
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, "Big ")
    until(lambda: logical(text(editor)).startswith("Big Weekly Shopping"), "typed on")
    save(h, frame)
    assert place_of(h, "Big Weekly Shopping")[0] == 3, "saved without a conflict"

    # 3. N makes a notebook and files the note there; cancelling does nothing.
    page = open_sort(h, app, frame)
    on_card(page, "Wildcard question")
    key(app, ord("N"))
    sheet("New notebook")
    until(lambda: focus(app) != get_item(page, 1), "sheet focus")
    press(focus(app), VK_ESCAPE)
    until(lambda: focus(app) == get_item(page, 1), "cancelled")
    assert place_of(h, "Wildcard question")[0] == 1 and len(tiles(page)) == 3
    key(app, ord("N"))
    panel = sheet("New notebook")
    field = until(lambda: get_item(panel, 331), "the name field")
    until(lambda: focus(app) == field, "sheet focus")
    type_text(field, "Exams")
    until(lambda: text(field) == "Exams", "the name is typed")
    accept(panel, 1)
    on_card(page, "Organelle quiz")
    assert query(h, "SELECT b.title FROM notes n JOIN notebooks b ON b.id=n.notebook_id WHERE n.id=30") == [("Exams",)]
    until(lambda: any(t.startswith("Move to Exams, key 3") for t in tiles(page)), "the new notebook has a key")

    # 4. The open note goes to Trash from here: closing shows another one.
    refreshed = len(marks(h, "LibraryViewUpdated"))
    key(app, VK_ESCAPE)
    until(lambda: focus(app) == editor and len(marks(h, "LibraryViewUpdated")) > refreshed, "closed")
    command(frame, INBOX)
    until(lambda: titles(app, notes) == ["Organelle quiz", "Phone bill"], "Inbox")
    select_title(app, notes, "Organelle quiz")
    press(notes, 0x0D)
    until(lambda: logical(text(editor)).startswith("Organelle") and focus(app) == editor, "opened from Inbox")
    current = "Organelle quiz"
    page = open_sort(h, app, frame)
    on_card(page, current)
    key(app, VK_DELETE)
    until(lambda: place_of(h, current)[1] == 1 and text(get_item(page, TITLE)) != current, "trashed")
    time.sleep(0.3)
    assert focus(app) == get_item(page, 1), "the hidden empty page does not take the keyboard"
    press_held(frame, focus(app), ord("Z"), lambda: text(get_item(page, TITLE)) == current, "undo", ctrl=True)
    key(app, VK_DELETE)
    until(lambda: text(get_item(page, TITLE)) != current, "trashed again")
    key(app, VK_ESCAPE)
    until(lambda: logical(text(editor)) and not logical(text(editor)).startswith(current), "another note is shown")
    state(frame, "Saved")
    h.close(app, frame)
    assert place_of(h, current)[1] == 1
    results["opened"] = "unsaved text is saved first; the open note is filed, trashed and restored; N makes a notebook"


def many(h, results):
    seed_study(h)
    add_notes(h, EXTRA)
    with closing(sqlite3.connect(h.database)) as db, db:
        for n in range(4, 13):
            db.execute("INSERT INTO notebooks(id,title,sort_key,appearance) VALUES(?,?,?,'0111')", (n, f"Book {n}", 1024 * n))
        # Biology becomes the eleventh notebook, past the nine keys.
        db.execute("UPDATE notebooks SET sort_key=99999 WHERE id=3")
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    page = open_sort(h, app, frame)
    assert len(tiles(page)) == 11 and tiles(page)[-1] == "Other notebook…, key M", tiles(page)
    key(app, VK_RIGHT)
    on_card(page, "Wildcard question")
    key(app, VK_RIGHT)
    on_card(page, "Organelle quiz")
    until(lambda: "Move to Biology, key 0, suggested" in tiles(page), "a far notebook is offered as 0")
    key(app, ord("0"))
    on_card(page, "Phone bill")
    assert place_of(h, "Organelle quiz")[0] == 3
    key(app, ord("M"))
    field = until(lambda: get_item(sheet("Move note"), 351), "the filter")
    until(lambda: focus(app) == field, "the filter has focus")
    type_text(field, "Biology")
    until(lambda: text(field) == "Biology", "filtered")
    press(field, 0x0D)
    on_card(page, "That was the last note")
    assert place_of(h, "Phone bill")[0] == 3
    h.close(app, frame)
    results["many"] = "nine keys, 0 for a farther suggestion, M for the full list"


def refusals(h, results):
    app, frame, editor = start(h)
    page = open_sort(h, app, frame)
    on_card(page, "Shopping")
    with closing(sqlite3.connect(h.database, isolation_level=None)) as db:
        db.execute("BEGIN IMMEDIATE")
        key(app, ord("1"))
        time.sleep(4)
        db.execute("ROLLBACK")
    assert text(get_item(page, TITLE)) == "Shopping" and place_of(h, "Shopping")[0] == 1, "the note stays"
    key(app, ord("1"))
    on_card(page, "Wildcard question")
    assert place_of(h, "Shopping")[0] == 2
    # A note that left Inbox some other way is passed over.
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET notebook_id=2 WHERE derived_title='Organelle quiz'")
    key(app, ord("1"))
    on_card(page, "Phone bill")
    # Ctrl+Alt+P means the note on the page, not the one behind it.
    command(frame, 325)
    until(lambda: place_of(h, "Phone bill")[2] == 1, "pinned from the command")
    # A click on Inbox, or the command again, closes the page.
    command(frame, SORT)
    until(lambda: not window_visible(page) and focus(app) == editor, "closed by its command")
    h.close(app, frame)

    app = h.launch(quick=True)
    frame = h.frame(app)
    command(frame, SORT)
    time.sleep(0.2)
    assert not find_child(frame, None, "Paperly.SortInbox", None), "Quick Note has no Sort Inbox"
    h.close(app, frame)
    results["refusals"] = "a busy library leaves the note and the key works again; a note moved elsewhere is passed over"


def classic(h, results):
    seed_study(h)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).startswith("Collections"), "classic opens")
    command(frame, SORT)
    time.sleep(0.2)
    assert not find_child(frame, None, "Paperly.SortInbox", None)
    h.close(app, frame)
    results["classic"] = "has no Sort Inbox"


def screens(h, results):
    app, frame, _ = start(h)
    _, sidebar, notes = parts(frame)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    command(frame, LIGHT)
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    press(notes, VK_LEFT)
    until(lambda: focus(app) == sidebar, "sidebar focus")
    choose_place(app, sidebar, "Inbox")
    until(lambda: len(titles(app, notes)) == 4, "Inbox")
    time.sleep(0.4)
    save_png(frame, [], folder / "inbox-light.png")
    page = open_sort(h, app, frame)
    key(app, VK_RIGHT)
    until(lambda: "suggested" in tiles(page)[0], "suggested")
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        time.sleep(0.4)
        save_png(frame, [], folder / f"sort-{theme}.png")
    command(frame, LIGHT)
    size(frame, 760, 560)
    time.sleep(0.4)
    save_png(frame, [], folder / "sort-small.png")
    size(frame, 1320, 820)
    for vk in (ord("1"), ord("2"), VK_DELETE):
        before = text(get_item(page, TITLE))
        key(app, vk)
        until(lambda: text(get_item(page, TITLE)) != before, "next")
    time.sleep(0.4)
    save_png(frame, [], folder / "end-light.png")
    h.close(app, frame)
    results["screens"] = "Inbox, the page in light and dark, a small window and the end"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"keys": keys, "opened": opened, "many": many, "refusals": refusals, "classic": classic, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name != "classic"
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-sort.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for name, value in results.items():
        print(f"{name}: {value}")
    print("Sort Inbox checks passed.")


if __name__ == "__main__":
    main()
