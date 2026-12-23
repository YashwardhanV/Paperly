"""U6 Version history: versions by day, what changed since, stepping through changes, restoring,
a busy library, a version that is gone, Quick Note and classic. Synthetic data only.
Usage: ui_versions.py Paperly.exe evidence-dir [journey] [edges] [quick] [classic] [screens]

Every part but classic needs focus, so it runs on a private desktop of the interactive station."""

import json
import sqlite3
import sys
import time
from contextlib import closing
from pathlib import Path

from capture import EDITOR, STATUS, Harness, find_window, get_item, logical, post, send, state, text, until
from ui_chrome import INBOX, VK_DOWN, VK_ESCAPE, VK_UP, accessible, command, marks, modern, press, press_held, seed_study
from ui_editor import EM_GETSEL, EM_SETSEL, grab, save, save_png, type_text, window_long, window_rect_of, window_visible
from ui_library import find_child, focus, size
from ui_study import list_rows

HISTORY, BOLD, UNDO, LIGHT, DARK, BM_CLICK, VK_F3, LB_GETCURSEL = 215, 281, 213, 227, 228, 0xF5, 0x72, 0x188
RETRY, NEW_NOTE, SWITCH_BACK, LIGHT_SUCCESS, LIGHT_DANGER = 204, 410, 328, 0x3E7A4F, 0xB3261E
LIST, TEXT, CLOSE, RESTORE, NEXT, TITLE, SUMMARY = 1, 2, 3, 4, 5, 6, 7
NOW = ["Collections Framework",
       "List, Set and Map are the core interfaces. ArrayList keeps order and allows duplicates; HashSet does not.",
       "Iterators let you walk any collection."]
EDITED = "List, Set and Map are the main interfaces. ArrayList keeps order and allows duplicates."
OLDER = [(1000, "Collections Framework"), (1001, EDITED), (1050, "Ask about TreeMap."), (1002, NOW[2])]


def query(h, sql, *values):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql, values).fetchall()


def seed(h, new=True):
    """Collections (note 10) gets three versions: today's is the text now, yesterday's differs, the oldest is one line."""
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE notes SET rev=5 WHERE id=10")
        db.execute("UPDATE revisions SET revision=4 WHERE note_id=10")
        db.execute("INSERT INTO block_identities VALUES(1050,10)")
        db.execute("DELETE FROM anchors WHERE note_id=10")  # The seeded versions have none.
        for number, age, lines in ((3, "-1 day", OLDER), (2, "-9 days", OLDER[:1])):
            db.execute("""INSERT INTO revisions(note_id,revision,created_utc,title,body_utf8,caret_u16,first_visible_u16,
                          legacy_first_visible_line,block_ids,spans,styles) VALUES(10,?,datetime('now',?),?,?,0,0,0,?,'',?)""",
                       (number, age, lines[0][1], "\n".join(line for _, line in lines), "".join(f"{i}:" for i, _ in lines),
                        "000" * len(lines)))
    if new:
        modern(h)


def start(h):
    seed(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "ready")
    return app, frame, editor


def open_page(h, app, frame):
    shown = len(marks(h, "VersionShown"))
    command(frame, HISTORY)
    until(lambda: len(marks(h, "VersionShown")) > shown, "a version is shown")
    page = find_child(frame, None, "Paperly.Versions", None)
    until(lambda: focus(app) == get_item(page, LIST), "focus in the list")
    return page


def body(page):
    return logical(text(get_item(page, TEXT)))


def pick(h, page, vk):
    shown = len(marks(h, "VersionShown"))
    press(get_item(page, LIST), vk)
    until(lambda: len(marks(h, "VersionShown")) > shown, "another version")


def enabled(control):
    return not send_style(control) & 0x08000000


def send_style(control):
    return window_long(control, -16)


def selection(control):
    value = send(control, EM_GETSEL, 0, 0)
    return value & 0xFFFF, value >> 16 & 0xFFFF


def closed(app, page, editor):
    until(lambda: not window_visible(page) and window_visible(editor) and focus(app) == editor, "closed")


def write(editor, value):
    """Types and waits for it: a sent command would overtake posted keys."""
    size_before = len(logical(text(editor)))
    type_text(editor, value)
    until(lambda: len(logical(text(editor))) == size_before + len(value), "typed")


def journey(h, results):
    app, frame, editor = start(h)
    page = open_page(h, app, frame)
    assert not window_visible(editor), "the page takes the note's place"

    # 1. Newest first, with the day, the time and the size against now.
    listed = list_rows(get_item(page, LIST))
    assert len(listed) == 3 and listed[0].startswith("Today ") and listed[0].endswith("Same length as now"), listed
    assert listed[1].startswith("Yesterday ") and listed[1].endswith("1 character longer than now"), listed
    assert listed[2].endswith("characters shorter than now"), listed
    assert text(get_item(page, SUMMARY)) == "No differences from the note now", text(get_item(page, SUMMARY))
    assert body(page) == "\n".join(NOW) and not enabled(get_item(page, NEXT)) and enabled(get_item(page, RESTORE))

    # 2. An older one shows what changed since: words in the paragraph, and a paragraph that is gone.
    pick(h, page, VK_DOWN)
    assert text(get_item(page, SUMMARY)) == "1 paragraph edited  \u00b7  1 removed since", text(get_item(page, SUMMARY))
    expected = ("Collections Framework\nList, Set and Map are the maincore interfaces. ArrayList keeps order and allows duplicates"
                "; HashSet does not.\nAsk about TreeMap.\n" + NOW[2])
    assert body(page) == expected, body(page)
    assert "1 paragraph edited" in accessible(get_item(page, TEXT))[0], accessible(get_item(page, TEXT))

    # 3. F3 selects each change and goes round.
    found = []
    for _ in range(4):
        seen = len(marks(h, "VersionChange"))
        press(focus(app), VK_F3)
        until(lambda: len(marks(h, "VersionChange")) > seen, "next change")
        a, b = selection(get_item(page, TEXT))
        found.append(expected[a:b])
    assert found == ["maincore", "; HashSet does not", "Ask about TreeMap.", "maincore"], found

    # 4. Keys that edit do not reach the note behind the page.
    for number in (BOLD, UNDO):
        command(frame, number)
    assert window_visible(page) and logical(text(editor)) == "\n".join(NOW)

    # 5. Esc closes without a change; restoring brings the version back as a new revision.
    press(focus(app), VK_ESCAPE)
    closed(app, page, editor)
    assert query(h, "SELECT rev FROM notes WHERE id=10") == [(5,)]
    page = open_page(h, app, frame)
    pick(h, page, VK_DOWN)
    post(get_item(page, RESTORE), BM_CLICK, 0, 0)
    closed(app, page, editor)
    until(lambda: logical(text(editor)) == "\n".join(line for _, line in OLDER), "restored")
    until(lambda: query(h, "SELECT rev FROM notes WHERE id=10") == [(6,)], "a new revision")

    # 6. What it replaced is a version too, and it goes back the same way.
    page = open_page(h, app, frame)
    assert len(list_rows(get_item(page, LIST))) == 4, list_rows(get_item(page, LIST))
    assert "1 added since" in text(get_item(page, SUMMARY)), text(get_item(page, SUMMARY))
    post(get_item(page, RESTORE), BM_CLICK, 0, 0)
    closed(app, page, editor)
    until(lambda: logical(text(editor)) == "\n".join(NOW), "undone")
    write(editor, "New ")
    save(h, frame)
    assert query(h, "SELECT derived_title FROM notes WHERE id=10") == [("New Collections Framework",)], "typing goes on"

    # 7. Unsaved words count as the note now.
    send(editor, EM_SETSEL, 0, 0)
    write(editor, "Very ")
    page = open_page(h, app, frame)
    assert body(page).startswith("Very New Collections"), body(page)[:40]
    h.close(app, frame)
    results["journey"] = "days, sizes, word and paragraph changes, F3, a read-only page, restore and back again"


def edges(h, results):
    app, frame, editor = start(h)
    page = open_page(h, app, frame)

    # 1. A version pruned while the page is open is said to be gone, and cannot be restored.
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("DELETE FROM revisions WHERE note_id=10 AND revision=3")
    pick(h, page, VK_DOWN)
    assert text(get_item(page, TITLE)) == "Version not available" and not enabled(get_item(page, RESTORE))
    pick(h, page, VK_DOWN)
    assert "2 added since" in text(get_item(page, SUMMARY)), text(get_item(page, SUMMARY))

    # 2. A busy library: the note stays, with Retry, and Retry restores.
    with closing(sqlite3.connect(h.database, isolation_level=None)) as db:
        db.execute("BEGIN IMMEDIATE")
        post(get_item(page, RESTORE), BM_CLICK, 0, 0)
        until(lambda: "busy" in text(get_item(frame, STATUS)), "refused", 12)
        db.execute("ROLLBACK")
    assert not window_visible(page) and logical(text(editor)) == "\n".join(NOW)
    command(frame, RETRY)
    until(lambda: logical(text(editor)) == NOW[0], "restored on Retry")

    # 3. The command closes the page, and so does opening another place or note.
    page = open_page(h, app, frame)
    command(frame, HISTORY)
    until(lambda: not window_visible(page) and window_visible(editor), "closed by its command")
    page = open_page(h, app, frame)
    command(frame, INBOX)
    until(lambda: not window_visible(page) and window_visible(editor), "closed by Inbox")
    page = open_page(h, app, frame)
    press_held(frame, focus(app), VK_ESCAPE, lambda: not window_visible(page), "Esc")

    # 4. A new note has no versions.
    command(frame, NEW_NOTE)
    until(lambda: not text(editor), "new note")
    command(frame, HISTORY)
    until(lambda: text(get_item(frame, STATUS)) == "Save a note to start version history.", "nothing to show")
    assert not window_visible(page)

    # 5. A small window keeps the list, the page and the buttons apart.
    command(frame, SWITCH_BACK)
    until(lambda: text(editor), "back")
    size(frame, 560, 520)
    page = open_page(h, app, frame)
    places = [window_rect_of(get_item(page, i)) for i in (LIST, TITLE, SUMMARY, TEXT, RESTORE)]
    for above, below in zip(places, places[1:]):
        assert above.bottom <= below.top, [(p.top, p.bottom) for p in places]
    assert places[3].bottom - places[3].top > 60, "room to read"
    h.close(app, frame)
    results["edges"] = "a pruned version, a busy library with Retry, closing, a new note and a small window"


def quick(h, results):
    seed(h)
    app = h.launch(quick=True)
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "ready")
    write(editor, "Call Asha")
    save(h, frame)
    send(editor, EM_SETSEL, 0, 0)
    write(editor, "Now ")
    save(h, frame)
    page = open_page(h, app, frame)
    assert body(page) == "Now Call Asha", body(page)
    press(focus(app), VK_ESCAPE)
    closed(app, page, editor)
    assert logical(text(editor)) == "Now Call Asha", "Esc closes the page, not Quick Note"
    h.close(app, frame)
    results["quick"] = "opens in Quick Note, and Esc goes back to it"


def classic(h, results):
    seed(h, new=False)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).startswith("Collections"), "classic opens")
    post(frame, 0x111, HISTORY, 0)
    until(lambda: find_window("#32768", None), "the menu of versions")
    assert not find_child(frame, None, "Paperly.Versions", None)
    post(frame, 0x1F, 0, 0)  # WM_CANCELMODE
    until(lambda: not find_window("#32768", None), "the menu closes")
    h.close(app, frame)
    results["classic"] = "keeps its menu"


def colours(control):
    _, _, _, data = grab(control)
    counts = {}
    for i in range(0, len(data), 4):
        pixel = data[i + 2] << 16 | data[i + 1] << 8 | data[i]
        counts[pixel] = counts.get(pixel, 0) + 1
    return counts


def screens(h, results):
    app, frame, _ = start(h)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    page = open_page(h, app, frame)
    pick(h, page, VK_DOWN)
    for theme, number, added, removed in (("light", LIGHT, LIGHT_SUCCESS, LIGHT_DANGER), ("dark", DARK, 0x7CC48F, 0xFFB4AB)):
        command(frame, number)
        time.sleep(0.4)
        seen = colours(get_item(page, TEXT))
        assert seen.get(added, 0) > 40 and seen.get(removed, 0) > 40, (theme, seen.get(added), seen.get(removed))
        save_png(frame, [], folder / f"versions-{theme}.png")
    command(frame, LIGHT)
    size(frame, 600, 560)
    time.sleep(0.4)
    assert send(get_item(page, LIST), 0x18E, 0, 0) == 1, "the chosen version stays in view"  # LB_GETTOPINDEX
    save_png(frame, [], folder / "versions-small.png")
    h.close(app, frame)
    results["screens"] = "added in green and removed in red, in light and dark, and a small window"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"journey": journey, "edges": edges, "quick": quick, "classic": classic, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name != "classic"
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-versions.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for name, value in results.items():
        print(f"{name}: {value}")
    print("Version history checks passed.")


if __name__ == "__main__":
    main()
