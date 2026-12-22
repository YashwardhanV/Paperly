"""U6 note links: made by typing [[, from the slash menu and from a selection, opened with Ctrl+click,
Enter and the "Linked from" strip, and kept when the note they lead to is renamed or moved. A link to
a note in Trash says so. Copied as Markdown and pasted back they are links again. Synthetic data only.
Usage: ui_links.py Paperly.exe evidence-dir [journey] [library] [refusals] [classic] [screens]

library and screens need sheets and real painting, so they run on a private desktop of the interactive station."""

from contextlib import closing
import ctypes as C
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, STATUS, WM_KEYDOWN, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import (INBOX, ROW_MOVE, ROW_TRASH, VK_DOWN, VK_ESCAPE, VK_RETURN, VK_TAB, command, marks,
                       modern, modifiers, press, seed_study)
from ui_editor import (COPY_MARKDOWN, EM_SETSEL, REDO, UNDO, WM_LBUTTONDOWN, WM_LBUTTONUP, caret, new_note, popup, save,
                       save_png, scale, type_text, typed)
from ui_library import accept, find_child, focus, parts, select_title, sheet, size, titles

LINK, UNLINK, OPEN_LINK, UNDO_TRASH, LIGHT, DARK, LEAVE, REVISION = 322, 323, 324, 452, 227, 228, 242, 425
EM_POSFROMCHAR, WM_PASTE, WM_COMMAND, WM_CHAR, BM_CLICK, MK_CONTROL, VK_BACK = 0xD6, 0x302, 0x111, 0x102, 0xF5, 8, 8


def links(h):
    """(paragraph, linked text, note it leads to) for the newest note."""
    with closing(sqlite3.connect(h.database)) as db:
        note, = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()
        rows = db.execute("""SELECT b.text_utf8,s.from_u16,s.to_u16,s.value FROM spans s JOIN blocks b ON b.id=s.block_id
                             WHERE b.note_id=? AND s.kind=3 ORDER BY b.sort_key,s.from_u16""", (note,)).fetchall()
        # The seeded text is ASCII, so UTF-16 offsets are string offsets.
        return [(line, line[a:b], int(value)) for line, a, b, value in rows]


def note_id(h, title):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute("SELECT id FROM notes WHERE derived_title=?", (title,)).fetchone()[0]


def menu():
    window = popup("Paperly.LinkMenu")
    return text(window) if window else ""


def click_link(frame, editor, offset, control=True):
    at = send(editor, EM_POSFROMCHAR, offset, 0)
    x = C.c_short(at & 0xFFFF).value + int(3 * scale(frame))
    y = C.c_short(at >> 16 & 0xFFFF).value + int(12 * scale(frame))
    post(editor, WM_LBUTTONDOWN, 1 | (MK_CONTROL if control else 0), y << 16 | x)
    post(editor, WM_LBUTTONUP, MK_CONTROL if control else 0, y << 16 | x)


def strip(frame):
    window = find_child(frame, None, "Paperly.Backlinks", None)
    return window if window and C.windll.user32.GetWindowLongW(C.c_void_p(window), -16) & 0x10000000 else None


def strip_names(frame):
    window = strip(frame)
    names, child = [], None
    while window:
        child = find_child(window, child, "Button", None)
        if not child:
            break
        if C.windll.user32.GetWindowLongW(C.c_void_p(child), -16) & 0x10000000:
            names.append(text(child))
    return names


def starts(editor, value, info):
    until(lambda: logical(text(editor)).startswith(value), info)


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    generics, collections = note_id(h, "Generics"), note_id(h, "Collections Framework")
    editor = new_note(h, app, frame)

    # 1. Typing [[ searches titles, Enter links, and one undo gives the typed text back.
    type_text(editor, "See [[")
    until(lambda: " of " in menu(), "[[ lists recent notes")
    type_text(editor, "gen")
    until(lambda: menu() == "Generics, Java Notes, 1 of 1", "typing filters the list")
    assert focus(app) == editor, "the list never takes focus"
    press(editor, VK_RETURN)
    typed(editor, "See Generics", "Enter inserts the title")
    assert not menu()
    command(frame, UNDO)
    typed(editor, "See [[gen", "one undo")
    command(frame, REDO)
    typed(editor, "See Generics", "redo")
    save(h, frame)
    assert links(h) == [("See Generics", "Generics", generics)], links(h)
    # Enter right after the last letter, before any rows could arrive.
    type_text(editor, " or [[gen")
    press(editor, VK_RETURN)
    typed(editor, "See Generics or Generics", "Enter does not wait for the list")
    command(frame, UNDO)
    typed(editor, "See Generics or [[gen", "undone")
    send(editor, EM_SETSEL, 12, 21)
    type_text(editor, " and [[collections framework]]")
    typed(editor, "See Generics and Collections Framework", "]] after a title links it")
    type_text(editor, "\nif [[zzz")
    until(lambda: menu() == "No matching notes", "no match is said")
    press(editor, VK_RETURN)
    typed(editor, "See Generics and Collections Framework\nif [[zzz\n", "Enter with no match is a new line")
    type_text(editor, "[[")
    until(menu, "the list again")
    press(editor, VK_ESCAPE)
    until(lambda: not menu(), "Esc closes the list")
    type_text(editor, " -f x")
    assert not menu()
    whole = "See Generics and Collections Framework\nif [[zzz\n[[ -f x"
    typed(editor, whole, "brackets stay text")
    save(h, frame)
    first = "See Generics and Collections Framework"
    assert links(h) == [(first, "Generics", generics), (first, "Collections Framework", collections)], links(h)
    results["typing"] = "[[ finds a title; Enter, Tab and ]] link it; undo is one step; Esc and no match keep the text"

    # 2. The slash menu, and typing inside and after a link.
    type_text(editor, "\n/link")
    until(lambda: popup("Paperly.Slash"), "slash menu")
    press(editor, VK_RETURN)
    typed(editor, whole + "\n[[", "the slash item opens the list")
    until(lambda: " 1 of " in menu(), "the list from the slash menu")
    before = menu()
    press(editor, VK_DOWN)
    until(lambda: " 2 of " in menu() and menu() != before, "Down moves")
    chosen = menu().split(",")[0]
    press(editor, VK_TAB)
    typed(editor, f"{whole}\n{chosen}", "Tab inserts")
    command(frame, UNDO)
    command(frame, UNDO)
    typed(editor, whole + "\n/link", "undone")
    send(editor, EM_SETSEL, len(whole), len(whole) + 6)
    press(editor, VK_BACK)
    typed(editor, whole, "tidied")
    send(editor, EM_SETSEL, 7, 7)
    type_text(editor, "x")
    typed(editor, whole.replace("Gen", "Genx", 1), "typing inside a link")
    save(h, frame)
    assert links(h)[0][1:] == ("Genxerics", generics), links(h)
    command(frame, UNDO)
    typed(editor, whole, "typing undone")
    results["editing"] = "typing inside a link keeps one link"

    # 3. Ctrl+click, Enter inside a link and the strip open notes. A plain click only moves the caret.
    save(h, frame)
    click_link(frame, editor, 6, control=False)
    until(lambda: 4 < caret(editor)[0] < 9, "a plain click moves the caret")
    starts(editor, "See", "and opens nothing")
    with modifiers(frame, ctrl=True):
        click_link(frame, editor, 6)
        starts(editor, "Generics", "Ctrl+click opens")
    until(lambda: strip_names(frame) == ["Linked from See Generics and Collections Framework"], "the strip names the note")
    command(frame, LEAVE)
    until(lambda: text(focus(app)).startswith("Linked from See"), "F6 reaches the strip")
    press(focus(app), VK_ESCAPE)
    until(lambda: focus(app) == editor, "Esc returns to the page")
    command(frame, LEAVE)
    until(lambda: text(focus(app)).startswith("Linked from See"), "F6 again")
    press(focus(app), VK_RETURN)
    starts(editor, "See", "Enter on the strip opens the note")
    until(lambda: not strip(frame), "no strip without backlinks")
    send(editor, EM_SETSEL, 20, 20)
    press(editor, VK_RETURN)
    starts(editor, "Collections", "Enter inside a link opens it")
    until(lambda: strip(frame), "its strip")
    send(find_child(strip(frame), None, "Button", None), BM_CLICK, 0, 0)
    starts(editor, "See", "a click on the strip")
    assert logical(text(editor)) == whole, "opening changed nothing"
    results["opening"] = "Ctrl+click, Enter and Linked from; F6 and Esc reach and leave the strip"

    # 4. Rename the target. The page keeps its words, the link keeps its note.
    #    The list cannot take focus on this station (IsWindowVisible is false), but it takes keys.
    _, _, notes = parts(frame)
    with modifiers(frame, ctrl=True):
        click_link(frame, editor, 6)
        starts(editor, "Generics", "open the target")
    send(editor, EM_SETSEL, 0, 0)
    type_text(editor, "Java | [types] ")
    starts(editor, "Java | [types] Generics", "a new first line")
    save(h, frame)
    until(lambda: "Java | [types] Generics" in titles(app, notes), "renamed")
    send(until(lambda: find_child(strip(frame), None, "Button", None), "the strip"), BM_CLICK, 0, 0)
    starts(editor, "See", "back")
    command(frame, COPY_MARKDOWN)
    send(editor, 0, 0, 0)
    copied = logical(h.clipboard())
    assert copied.startswith(r"See [[Java \| \[types\] Generics|Generics]] and [[Collections Framework]]" + "\n"), copied
    send(editor, EM_SETSEL, 0, -1)
    send(editor, WM_PASTE, 0, 0)
    typed(editor, whole, "pasted back")
    save(h, frame)
    assert links(h) == [(first, "Generics", generics), (first, "Collections Framework", collections)], links(h)
    # The same text from anywhere else is only text.
    h.clipboard("# Notes\r\n- one\r\n- two\r\n\r\n[[Collections Framework]]")
    send(editor, EM_SETSEL, 0, -1)
    send(editor, WM_PASTE, 0, 0)
    typed(editor, "Notes\none\ntwo\n\n[[Collections Framework]]", "brackets from elsewhere stay text")
    command(frame, UNDO)
    command(frame, UNDO)
    typed(editor, whole, "paste undone")
    results["rename"] = "links stay; Copy as Markdown writes the new title and pastes back as links"

    # 5. Restart.
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    typed(editor, whole, "the note reopens")
    with modifiers(frame, ctrl=True):
        click_link(frame, editor, 6)
        starts(editor, "Java | [types] Generics", "a link works after a restart")
    until(lambda: strip(frame), "backlinks after a restart")
    h.close(app, frame)
    results["restart"] = "links and backlinks are there again"


def seed_links(h, count=1):
    """The newest note links to a live note and to one in Trash, and count notes link to it."""
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        newest, = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()
        line = "Read Generics after Old lecture"
        last, = db.execute("SELECT max(sort_key) FROM blocks WHERE note_id=?", (newest,)).fetchone()
        db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(92000,?,?,?)", (newest, last + 1024, line))
        db.execute("INSERT INTO block_identities VALUES(92000,?)", (newest,))
        target, = db.execute("SELECT id FROM notes WHERE derived_title='Generics'").fetchone()
        for n in range(count + 1):
            title = "Old lecture" if n == 0 else f"Week {n} & what to read before the class"
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key,deleted_utc)
                          VALUES(?,2,?,?,1,'seed',?,?,?)""",
                       (500 + n, f"link-{n}", title, n - 100, 90000 + n, "2026-01-01 00:00:00" if n == 0 else None))
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,1024,?)", (93000 + n, 500 + n, title))
            db.execute("INSERT INTO block_identities VALUES(?,?)", (93000 + n, 500 + n))
            if n:
                db.execute("INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(?,0,4,3,?)", (93000 + n, str(newest)))
        db.execute("INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(92000,5,13,3,?)", (str(target),))
        db.execute("INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(92000,20,31,3,'500')")
    return newest, target, line


def library(h, results):
    """What needs sheets: moving, Trash and linking a selection."""
    _, generics, line = seed_links(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    _, _, notes = parts(frame)
    at = logical(text(editor)).index(line)
    title = logical(text(editor)).split("\n")[0]
    old = (line, "Old lecture", 500)

    # 1. Move the target.
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    select_title(app, notes, "Generics")
    post(frame, WM_COMMAND, ROW_MOVE, 0)
    accept(sheet("Move note"))
    until(lambda: text(get_item(frame, STATUS)) == "Note moved", "moved")
    send(editor, EM_SETSEL, at + 7, at + 7)
    command(frame, OPEN_LINK)
    starts(editor, "Generics", "a link follows a moved note")
    until(lambda: f"Linked from {title}" in strip_names(frame), "the strip")

    # 2. Trash: backlinks leave with their note, the link says where it leads, and both come back.
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    select_title(app, notes, title)
    command(frame, ROW_TRASH)
    until(lambda: not strip(frame), "a note in Trash is not listed")
    command(frame, UNDO_TRASH)
    until(lambda: strip(frame), "listed again")
    send(find_child(strip(frame), None, "Button", None), BM_CLICK, 0, 0)
    starts(editor, title, "back by the strip")
    refreshed = len(marks(h, "LinksRefreshed"))
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    select_title(app, notes, "Generics")
    command(frame, ROW_TRASH)
    until(lambda: "Generics" not in titles(app, notes), "trashed")
    until(lambda: len(marks(h, "LinksRefreshed")) > refreshed, "the page asks about its links")
    send(editor, EM_SETSEL, at + 7, at + 7)
    command(frame, OPEN_LINK)
    until(lambda: "is in Trash" in text(get_item(frame, STATUS)), "a link to Trash says so")
    starts(editor, title, "and stays here")
    command(frame, UNDO_TRASH)
    until(lambda: "Generics" in titles(app, notes), "restored")
    results["move and trash"] = "links follow a moved note; a link to Trash explains itself; backlinks leave and return"

    # 3. A selection. Pressed again, the command removes the link.
    send(editor, EM_SETSEL, at, at + 4)
    post(frame, WM_COMMAND, LINK, 0)
    panel = sheet("Link to note")
    field = get_item(panel, 361)
    for c in "generi":
        post(field, WM_CHAR, ord(c), 1)
    until(lambda: text(field) == "generi", "typed in the sheet")
    accept(panel)
    until(lambda: len(marks(h, "LinksChanged")) == 1, "selection linked")
    linked, plain = [(line, "Read", generics), (line, "Generics", generics), old], [(line, "Generics", generics), old]

    def expect(value):
        save(h, frame)
        assert links(h) == value, links(h)
    expect(linked)
    command(frame, LINK)
    expect(plain)
    command(frame, UNDO)
    expect(linked)
    send(editor, EM_SETSEL, at + 1, at + 1)
    command(frame, UNLINK)
    expect(plain)
    h.close(app, frame)
    results["selection"] = "the sheet links it, the same command removes it, each one undo step"


def refusals(h, results):
    """Covered answers keep their links closed, and Quick Note makes none."""
    _, _, line = seed_links(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    whole = logical(text(editor))
    inside = whole.index(line) + 7
    until(lambda: strip(frame), "the strip")
    command(frame, REVISION)
    until(lambda: not strip(frame), "no strip in revision")
    with modifiers(frame, ctrl=True):
        click_link(frame, editor, inside)
        time.sleep(0.3)
    command(frame, OPEN_LINK)
    command(frame, LINK)
    assert logical(text(editor)) == whole and not marks(h, "LinkOpened") and not marks(h, "LinksChanged")
    command(frame, REVISION)
    until(lambda: strip(frame), "the strip after revision")
    with modifiers(frame, ctrl=True):
        click_link(frame, editor, inside)
        starts(editor, "Generics", "links open again after revision")
    h.close(app, frame)
    results["revision"] = "links under covers do not open"

    app = h.launch(quick=True)
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: text(editor) == "", "an empty Quick Note")
    type_text(editor, "[[gen")
    typed(editor, "[[gen", "typed")
    time.sleep(0.3)
    assert not menu() and not strip(frame), "no list in Quick Note"
    save(h, frame)
    h.close(app, frame)
    results["Quick Note"] = "[[ stays text"


def classic(h, results):
    _, target, line = seed_links(h)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).endswith(line), "the note opens in classic")
    end = len(logical(text(editor)))
    send(editor, EM_SETSEL, end, end)
    type_text(editor, " [[now")
    save(h, frame)
    assert links(h) == [(line + " [[now", "Generics", target), (line + " [[now", "Old lecture", 500)], links(h)
    assert not menu() and not strip(frame), "no new surfaces in classic"
    h.close(app, frame)
    results["classic"] = "shows links and keeps them through edits"


def screens(h, results):
    seed_links(h, 9)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    until(lambda: strip(frame), "the strip")
    names = strip_names(frame)
    assert names[0].startswith("Linked from Week") and names[-1].endswith("more notes link here"), names
    end = len(logical(text(editor)))
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        send(editor, EM_SETSEL, end, end)
        type_text(editor, " [[")
        until(lambda: " of " in menu(), "the list")
        time.sleep(0.4)
        save_png(frame, [popup("Paperly.LinkMenu")], folder / f"links-{theme}.png")
        press(editor, VK_ESCAPE)
        send(editor, EM_SETSEL, end, end + 3)
        press(editor, VK_BACK)
        until(lambda: len(logical(text(editor))) == end, "tidied")
    send(editor, EM_SETSEL, 0, 3)
    post(frame, WM_COMMAND, LINK, 0)
    panel = sheet("Link to note")
    time.sleep(0.4)
    save_png(frame, [panel], folder / "link-sheet-dark.png")
    press(panel, VK_ESCAPE)
    until(lambda: not popup("Paperly.Sheet"), "sheet closed")
    command(frame, LIGHT)
    size(frame, 640, 700)
    time.sleep(0.4)
    save_png(frame, [], folder / "links-narrow.png")
    h.close(app, frame)
    results["screens"] = "links, a struck link, the list and the strip in light, dark and a narrow window"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"journey": journey, "library": library, "refusals": refusals, "classic": classic, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name in ("library", "screens")
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-links.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for key, value in results.items():
        print(f"{key}: {value}")
    print("Note link checks passed.")


if __name__ == "__main__":
    main()
