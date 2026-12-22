"""U6 checklists: made by typing and from the slash menu, ticked by the box, the keyboard and a
selection, one undo step each, kept across save and restart, and copied as Markdown. Classic shows
and ticks them too. Synthetic data only.
Usage: ui_tasks.py Paperly.exe evidence-dir [journey] [revision] [classic] [screens]

screens needs real painting, so it runs on a private desktop of the interactive station."""

import ctypes as C
from ctypes import wintypes as W
from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, STATUS, WM_KEYDOWN, Harness, get_item, logical, post, send, state, text, until
from ui_chrome import VK_RETURN, command, marks, modern, press, press_held, seed_study
from ui_editor import (COPY_MARKDOWN, EM_SETSEL, LIST, PARAGRAPH, REDO, UNDO, WM_LBUTTONDOWN, WM_LBUTTONUP, caret, grab,
                       new_note, popup, save, save_png, scale, style_name, toolbar, type_text, typed, window_rect_of)

TASK, TICK, NEST, REVISION, LIGHT, DARK, ZOOM_IN, ZOOM_RESET = 257, 321, 264, 425, 227, 228, 238, 240
WM_LBUTTONDBLCLK, EM_POSFROMCHAR = 0x203, 0xD6
OPEN, DONE = ("task", "{}"), ("task", '{"done":true}')


def stored(h):
    with closing(sqlite3.connect(h.database)) as db:
        note = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]
        return [((kind, attributes), line) for kind, attributes, line in db.execute(
            "SELECT kind,attr_json,text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key", (note,))]


def box(frame, editor, offset, depth=0):
    """The middle of the box beside the paragraph that starts at offset, in client pixels."""
    # With wParam as the position, EM_POSFROMCHAR packs the point into the result.
    middle = send(editor, EM_POSFROMCHAR, offset, 0)
    x, y = C.c_short(middle & 0xFFFF).value, C.c_short(middle >> 16 & 0xFFFF).value
    return int(x - 13 * scale(frame)), int(y + 15 * scale(frame))


def click(editor, at, message=WM_LBUTTONDOWN):
    post(editor, message, 1, at[1] << 16 | at[0])
    post(editor, WM_LBUTTONUP, 0, at[1] << 16 | at[0])


def toggled(h):
    return len(marks(h, "TaskToggled"))


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = new_note(h, app, frame)
    _, tools = toolbar(frame)

    def lines(*expected):
        save(h, frame)
        assert stored(h) == list(expected), stored(h)

    def ticked(action, info):
        before = toggled(h)
        action()
        until(lambda: toggled(h) > before, info)

    # 1. Typed. Enter adds an open item, and "- [ ] " works as it does in Markdown.
    type_text(editor, "[ ] milk")
    typed(editor, "milk", "a typed box")
    assert style_name(tools).endswith("Checklist"), style_name(tools)
    type_text(editor, "\neggs")
    typed(editor, "milk\neggs", "the next item")
    command(frame, PARAGRAPH)
    command(frame, LIST)
    command(frame, TASK)
    lines((OPEN, "milk"), (OPEN, "eggs"))
    results["typing"] = "[ ] makes an item, Enter the next one"

    # 2. The keyboard, and one undo step.
    press_held(frame, editor, VK_RETURN, lambda: toggled(h) == 1, "Ctrl+Shift+Enter", ctrl=True, shift=True)
    assert logical(text(editor)) == "milk\neggs", "no new line"
    lines((OPEN, "milk"), (DONE, "eggs"))
    command(frame, UNDO)
    lines((OPEN, "milk"), (OPEN, "eggs"))
    command(frame, REDO)
    lines((OPEN, "milk"), (DONE, "eggs"))
    type_text(editor, "\nbread")
    typed(editor, "milk\neggs\nbread", "Enter after a done item")
    lines((OPEN, "milk"), (DONE, "eggs"), (OPEN, "bread"))
    results["keyboard"] = "Ctrl+Shift+Enter toggles in one undo step; the next item starts open"

    # 3. The box. The caret stays, the text beside it does not toggle, and a fast second click counts.
    send(editor, EM_SETSEL, 12, 12)
    ticked(lambda: click(editor, box(frame, editor, 0)), "a click on the first box")
    assert caret(editor) == (12, 12), caret(editor)
    lines((DONE, "milk"), (DONE, "eggs"), (OPEN, "bread"))
    ticked(lambda: click(editor, box(frame, editor, 0), WM_LBUTTONDBLCLK), "a fast second click")
    lines((OPEN, "milk"), (DONE, "eggs"), (OPEN, "bread"))
    before = toggled(h)
    x, y = box(frame, editor, 0)
    click(editor, (x + int(20 * scale(frame)), y))
    until(lambda: caret(editor)[0] < 5, "a click on the text moves the caret")
    assert toggled(h) == before, "a click on the text does not tick"
    command(frame, UNDO)
    lines((DONE, "milk"), (DONE, "eggs"), (OPEN, "bread"))
    results["box"] = "clicks toggle, the caret stays, the text is not part of the box"

    # 4. A selection: all done, then all open. Nesting.
    send(editor, EM_SETSEL, 0, 15)
    ticked(lambda: command(frame, TICK), "tick a selection")
    lines((DONE, "milk"), (DONE, "eggs"), (DONE, "bread"))
    ticked(lambda: command(frame, TICK), "untick a selection")
    lines((OPEN, "milk"), (OPEN, "eggs"), (OPEN, "bread"))
    send(editor, EM_SETSEL, 10, 10)
    command(frame, NEST)
    ticked(lambda: command(frame, TICK), "tick a nested item")
    save(h, frame)
    command(frame, COPY_MARKDOWN)
    send(editor, 0, 0, 0)
    assert logical(h.clipboard()) == "- [ ] milk\n- [ ] eggs\n  - [x] bread", h.clipboard()
    results["selection"] = "several at once, nested, and copied as Markdown"

    # 5. The slash menu, and leaving the checklist.
    send(editor, EM_SETSEL, 15, 15)
    type_text(editor, "\n")
    typed(editor, "milk\neggs\nbread\n", "new line")
    command(frame, PARAGRAPH)
    type_text(editor, "/todo")
    until(lambda: popup("Paperly.Slash"), "slash menu")
    post(editor, WM_KEYDOWN, VK_RETURN, 1)
    typed(editor, "milk\neggs\nbread\n", "the slash command is removed")
    type_text(editor, "tea")
    typed(editor, "milk\neggs\nbread\ntea", "typing after the slash menu")
    expected = [(OPEN, "milk"), (OPEN, "eggs"), (DONE, "bread"), (OPEN, "tea")]
    lines(*expected)
    before = toggled(h)
    command(frame, PARAGRAPH)
    command(frame, TICK)
    assert toggled(h) == before, "a plain paragraph has nothing to tick"
    command(frame, UNDO)
    results["slash"] = "/todo makes an item"

    # 6. Restart. The state is on the page again, as one more click shows.
    save(h, frame)
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    typed(editor, "milk\neggs\nbread\ntea", "the note reopens")
    assert stored(h) == expected, stored(h)
    ticked(lambda: click(editor, box(frame, editor, 10)), "untick the nested item")
    expected[2] = (OPEN, "bread")
    lines(*expected)
    h.close(app, frame)
    results["restart"] = "done items stay done"


def seed_tasks(h):
    seed_study(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        note, = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()
        last, = db.execute("SELECT max(sort_key) FROM blocks WHERE note_id=?", (note,)).fetchone()
        rows = [("Ask the tutor about iterators, and write the answer in the margin of the page before the next class, "
                 "so that it is there when the question comes back", 0, "{}"),
                ("Read chapter 11", 0, '{"done":true}'), ("Do the odd exercises", 1, '{"done":true}'),
                ("Do the even exercises", 1, "{}"), ("Book the exam", 0, "{}")]
        for i, (line, depth, attributes) in enumerate(rows):
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8,kind,depth,attr_json) VALUES(?,?,?,?,'task',?,?)",
                       (91000 + i, note, last + 1024 * (i + 1), line, depth, attributes))
            db.execute("INSERT INTO block_identities VALUES(?,?)", (91000 + i, note))


def revision(h, results):
    seed_tasks(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    before = stored(h)
    at = box(frame, editor, logical(text(editor)).index("Read chapter"))
    command(frame, REVISION)
    click(editor, at)
    command(frame, TICK)
    until(lambda: text(get_item(frame, STATUS)) == "End revision to work on the page.", "refused in revision")
    assert toggled(h) == 0
    command(frame, REVISION)
    click(editor, at)
    until(lambda: toggled(h) == 1, "ticking works again after revision")
    command(frame, UNDO)
    save(h, frame)
    assert stored(h) == before, stored(h)
    h.close(app, frame)
    results["revision"] = "boxes do not change while answers are covered"


def classic(h, results):
    seed_tasks(h)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).endswith("Book the exam"), "the note opens in classic")
    before = toggled(h)
    click(editor, box(frame, editor, logical(text(editor)).index("Read chapter")))
    until(lambda: toggled(h) > before, "classic ticks by the box")
    save(h, frame)
    assert (OPEN, "Read chapter 11") in stored(h) and (DONE, "Do the odd exercises") in stored(h), stored(h)
    h.close(app, frame)
    results["classic"] = "shows tasks and ticks them by the box"


def screens(h, results):
    """Reads the pixels of a box before and after a click, and while the page changes around it."""
    seed_tasks(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    offset = logical(text(editor)).index("Book the exam")

    def pixel(at):
        frame_rect, width, _, data = grab(frame)
        inner = window_rect_of(editor)
        i = ((inner.top - frame_rect.top + at[1]) * width + inner.left - frame_rect.left + at[0]) * 4
        return tuple(data[i:i + 3])

    for theme, number in (("light", LIGHT), ("dark", DARK)):
        command(frame, number)
        time.sleep(0.4)
        x, y = box(frame, editor, offset)
        probe = (x - int(4 * scale(frame)), y - int(3 * scale(frame)))
        empty = pixel(probe)
        save_png(frame, [], folder / f"tasks-{theme}.png")
        click(editor, (x, y))
        until(lambda: pixel(probe) != empty, f"the {theme} box fills")
        click(editor, (x, y))
        until(lambda: pixel(probe) == empty, f"the {theme} box empties")
        # A box must follow its line, and leave nothing behind.
        send(editor, EM_SETSEL, 0, 0)
        type_text(editor, "\n")
        until(lambda: box(frame, editor, offset + 1)[1] > y, "the page moves down")
        time.sleep(0.2)
        moved = grab(frame)[3]
        send(editor, 0x000B, 1, 0)  # WM_SETREDRAW
        C.windll.user32.InvalidateRect(W.HWND(editor), None, True)
        time.sleep(0.2)
        left = window_rect_of(editor).left - window_rect_of(frame).left
        width = grab(frame)[1]
        fresh = grab(frame)[3]
        top = window_rect_of(editor).top - window_rect_of(frame).top
        for row in range(top + int(40 * scale(frame)), top + y + int(60 * scale(frame))):
            start = (row * width + left) * 4
            end = start + int(26 * scale(frame)) * 4
            assert moved[start:end] == fresh[start:end], f"old pixels stayed beside the text at {row - top} in {theme}"
        command(frame, UNDO)
        until(lambda: box(frame, editor, offset)[1] == y, "the page moves back")
    command(frame, LIGHT)
    for _ in range(4):
        command(frame, ZOOM_IN)
    time.sleep(0.4)
    save_png(frame, [], folder / "tasks-zoomed.png")
    command(frame, ZOOM_RESET)
    h.close(app, frame)
    results["screens"] = "boxes fill, empty and follow their lines in light and dark"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"journey": journey, "revision": revision, "classic": classic, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        interactive = name == "screens"
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            runs[name](h, results)
    (evidence / "ui-tasks.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for key, value in results.items():
        print(f"{key}: {value}")
    print("Checklist checks passed.")


if __name__ == "__main__":
    main()
