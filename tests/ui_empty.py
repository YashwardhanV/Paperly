"""U7 empty states (chrome=new): an empty notebook, Inbox, Ribbons and Trash with one action, the Sort button,
and a search with no results that offers a wider one. Synthetic data only.
Usage: ui_empty.py Paperly.exe evidence-dir"""

from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, WM_COMMAND, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import (INBOX, PALETTE_LIST, PALETTE_QUERY, VK_ESCAPE, VK_LEFT, VK_RETURN, accessible, command, modern, press,
                       row_text, rows, seed_study, selected)
from ui_editor import save_png, window_visible
from ui_library import choose_place, find_child, focus, parts, size, titles
from ui_palette import close_palette, open_palette, set_text

BM_CLICK, SORT_BUTTON = 0xF5, 327
LIGHT, DARK = 227, 228


def query(h, sql):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute(sql).fetchall()


def journey(h, results):
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("INSERT INTO notebooks(id,title,sort_key,appearance) VALUES(4,'Reading notes',4096,'0311')")
        db.execute("DELETE FROM anchors WHERE question=0")
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    view, sidebar, notes = parts(frame)
    editor = get_item(frame, EDITOR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)

    def empty():
        found = find_child(view, None, "Paperly.EmptyState", None)
        return found if found and window_visible(found) else None

    def place(name):
        if focus(app) == editor:
            command(frame, INBOX)
        until(lambda: focus(app) != editor, "the library has focus")
        if focus(app) != sidebar:
            press(focus(app), VK_LEFT)
        until(lambda: focus(app) == sidebar, "sidebar")
        choose_place(app, sidebar, name)

    def says(words):
        until(lambda: empty() and words in accessible(empty())[0], words)
        return get_item(empty(), 1)

    # 1. The Sort button in the Inbox header opens Sort Inbox (it did nothing before U7).
    place("Inbox")
    until(lambda: titles(app, notes) == ["Shopping"], "Inbox")
    assert not empty()
    send(get_item(view, SORT_BUTTON), BM_CLICK, 0, 0)
    until(lambda: (v := find_child(frame, None, "Paperly.SortInbox", None)) and window_visible(v), "Sort Inbox opens")
    command(frame, SORT_BUTTON)

    # 2. An empty notebook: its cover, and New note makes one there.
    place("Reading notes")
    button = says("Reading notes is empty")
    assert text(button) == "New note" and window_visible(button)
    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        time.sleep(0.4)
        save_png(frame, [], folder / f"empty-{theme}.png")
    command(frame, LIGHT)
    press(sidebar, VK_RETURN)
    until(lambda: focus(app) == button, "the keyboard reaches the button")
    press(button, VK_LEFT)
    until(lambda: focus(app) == sidebar, "and goes back")
    press(sidebar, VK_RETURN)
    until(lambda: focus(app) == button, "button")
    press(button, VK_RETURN)
    until(lambda: focus(app) == editor and logical(text(editor)) == "", "a new note")
    for ch in "First":
        post(editor, 0x102, ord(ch), 1)
    until(lambda: query(h, "SELECT notebook_id FROM notes WHERE derived_title='First'") == [(4,)], "saved in this notebook", 15)
    until(lambda: not empty() and titles(app, notes) == ["First"], "the list is back")

    # 3. Trash and Ribbons.
    place("Trash")
    button = says("Trash is empty")
    assert text(button) == "Open Inbox"
    send(button, BM_CLICK, 0, 0)
    until(lambda: not empty() and titles(app, notes) == ["Shopping"], "Inbox")
    place("Ribbons")
    button = says("No ribbons yet")
    assert not window_visible(button), "nothing to press"

    # 4. A search with no results offers one wider search.
    panel, query_box, listing = open_palette(frame)
    set_text(query_box, "ynthes")
    until(lambda: "Search for these exact characters" in rows(app, listing), "the offer")
    until(lambda: row_text(app, listing, selected(listing)) == "Search for these exact characters", "chosen")
    time.sleep(0.3)
    save_png(frame, [panel], folder / "search-light.png")
    press(query_box, VK_RETURN)
    until(lambda: any(v.startswith("Photosynthesis") for v in rows(app, listing)), "found as characters")
    assert "Search for these exact characters" not in rows(app, listing)
    set_text(query_box, "#java hotosynth")
    until(lambda: "Search all notebooks" in rows(app, listing), "the offer for a notebook")
    press(query_box, VK_RETURN)
    until(lambda: text(query_box) == "hotosynth" and any(v.startswith("Photosynthesis") for v in rows(app, listing)), "found elsewhere")
    set_text(query_box, "zzzz")
    until(lambda: any("No notes match" in v for v in rows(app, listing)), "nothing")
    assert not any(v.startswith("Search ") for v in rows(app, listing)), "no wider search is left"
    # A command that matches is still what Enter runs.
    close_palette(query_box)
    _, query_box, listing = open_palette(frame)
    set_text(query_box, "settings")
    until(lambda: any("No notes match" in v for v in rows(app, listing)), "no notes")
    until(lambda: "command" in row_text(app, listing, selected(listing)), "a command is chosen")
    press(query_box, VK_ESCAPE)
    results["empty"] = "Sort button, notebook, Trash, Ribbons, and a wider search"
    h.close(app, frame)


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    results = {}
    with Harness(exe, evidence, interactive_station=True, clipboard_free=True) as h:
        journey(h, results)
    (evidence / "ui-empty.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 empty state checks passed.")


if __name__ == "__main__":
    main()
