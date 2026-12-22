"""U6 smart paste (chrome=new): Markdown from an AI chat becomes blocks, Undo gives the plain text
back in one step, Copy as Markdown and paste back is identical in the library, and code, plain
copies, the plain command, the setting and classic all keep today's plain paste. Synthetic data
only, on a private window station with its own clipboard. Usage: ui_paste.py Paperly.exe evidence-dir"""

from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, WM_PASTE, Harness, get_item, logical, post, send, state, text, until
from library_ui import focus
from ui_chrome import command, marks, modern, press_held
from ui_editor import (AUTOFORMAT, COPY_MARKDOWN, DONE, EM_SETSEL, NEW_PAGE, PARAGRAPH, QUICK, REDO, UNDO, BM_CLICK, caret,
                       find_child, save, type_text, typed, window_visible)

COPY, PASTE, PASTE_CODE, PASTE_PLAIN = 207, 208, 243, 319
TOAST_TEXT, TOAST_ACTION = 1, 2

ANSWER = """## HashMap

Use **HashMap** for *speed* and `TreeMap` for order.

1. Pick a key
   - It must be immutable
2. Build it:

```java
Map<String, Integer> m = new HashMap<>();
\tm.put("a_b", 2 * 3);

// # **not** formatting
```

> Keep ==keys== small"""
SHOWN = """HashMap

Use HashMap for speed and `TreeMap` for order.

1. Pick a key
It must be immutable
2. Build it:

Map<String, Integer> m = new HashMap<>();
\tm.put("a_b", 2 * 3);

// # **not** formatting

Keep keys small"""
KINDS = ["heading2", "paragraph", "paragraph", "paragraph", "paragraph", "list", "paragraph", "paragraph", "code", "code",
         "code", "code", "paragraph", "quote"]


def content(h):
    """The newest note as stored: (kind, depth, text) per block and (block, from, to, kind) per span."""
    with closing(sqlite3.connect(h.database)) as db:
        columns = [row[1] for row in db.execute("PRAGMA table_info(blocks)")]
        note = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]
        picked = [c for c in columns if c not in ("id", "note_id", "sort_key")]
        rows = db.execute(f"SELECT id,{','.join(picked)} FROM blocks WHERE note_id=? ORDER BY sort_key", (note,)).fetchall()
        order = {row[0]: i for i, row in enumerate(rows)}
        spans = db.execute("""SELECT s.block_id,s.from_u16,s.to_u16,s.kind FROM spans s JOIN blocks b ON b.id=s.block_id
                              WHERE b.note_id=?""", (note,)).fetchall()
        return picked, [row[1:] for row in rows], sorted((order[b], f, t, k) for b, f, t, k in spans)


def kinds(h):
    picked, rows, _ = content(h)
    return [row[picked.index("kind")] for row in rows]


def toast(frame):
    found = find_child(frame, None, "Paperly.Toast", None)
    return found if found and window_visible(found) else None


def formatted(h):
    return len(marks(h, "SmartPaste"))


def new_note(app, frame):
    editor = get_item(frame, EDITOR)
    command(frame, NEW_PAGE)
    until(lambda: text(editor) == "" and focus(app) == editor, "empty new note")
    return editor


def journey(h, results):
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    editor = get_item(frame, EDITOR)

    # 1. An answer from a chat becomes blocks, with a toast. One undo gives the plain text back,
    #    redo formats it again, and a second undo removes the paste.
    h.paste(frame, ANSWER)
    typed(editor, SHOWN, "formatted answer")
    assert formatted(h) == 1
    shown = until(lambda: toast(frame), "paste toast")
    assert text(get_item(shown, TOAST_TEXT)) == "Formatted from Markdown", text(get_item(shown, TOAST_TEXT))
    assert focus(app) == editor and caret(editor) == (len(SHOWN), len(SHOWN)), caret(editor)
    save(h, frame)
    assert kinds(h) == KINDS, kinds(h)
    command(frame, UNDO)
    typed(editor, ANSWER, "one undo gives the plain text")
    assert not toast(frame), "the toast goes with its undo"
    save(h, frame)
    assert set(kinds(h)) == {"paragraph"} and not content(h)[2], content(h)
    command(frame, REDO)
    typed(editor, SHOWN, "redo formats again")
    command(frame, UNDO)
    command(frame, UNDO)
    typed(editor, "", "a second undo removes the paste")
    results["answer"] = "14 paragraphs in 5 roles; undo to plain text, redo, undo the paste"

    # 2. The toast's own Undo does the same, and typing dismisses the toast.
    h.paste(frame, ANSWER)
    shown = until(lambda: toast(frame), "toast again")
    send(get_item(shown, TOAST_ACTION), BM_CLICK, 0, 0)
    typed(editor, ANSWER, "Undo in the toast")
    until(lambda: focus(app) == editor, "focus back on the page")
    command(frame, REDO)
    typed(editor, SHOWN, "redo after the toast")
    command(frame, UNDO)
    command(frame, UNDO)
    h.paste(frame, ANSWER)
    until(lambda: toast(frame), "toast before typing")
    type_text(editor, "!")
    typed(editor, SHOWN + "!", "typing after the paste")
    assert not toast(frame), "typing dismisses the toast: its Undo would mean something else"
    times = []
    for _ in range(20):
        command(frame, NEW_PAGE)
        until(lambda: text(editor) == "" and focus(app) == editor, "empty note to time")
        h.clipboard(ANSWER.replace("\n", "\r\n"))
        started = time.perf_counter()
        send(editor, WM_PASTE, 0, 0)
        times.append((time.perf_counter() - started) * 1000)
        typed(editor, SHOWN, "timed paste")
    slowest = sorted(times)[18]  # p95 of 20
    results["one answer"] = f"p95 {slowest:.1f} ms over 20 pastes, dispatch only"
    if "release" in str(h.executable).lower():
        assert slowest <= 150, times
    type_text(editor, "!")
    typed(editor, SHOWN + "!", "typing after the timed pastes")
    results["toast"] = "Undo button and Ctrl+Z agree; the next edit dismisses it"

    # 3. Copy as Markdown and paste back into a new note: the same rows in the library.
    type_text(editor, "\n")
    typed(editor, SHOWN + "!\n", "last line")
    command(frame, PARAGRAPH)
    type_text(editor, "Literal *stars")
    save(h, frame)
    original = content(h)
    command(frame, COPY_MARKDOWN)
    until(lambda: h.clipboard().startswith("## HashMap\r\n"), "copied Markdown")
    copied = h.clipboard()
    editor = new_note(app, frame)
    command(frame, PASTE)
    typed(editor, SHOWN + "!\nLiteral *stars", "pasted back")
    save(h, frame)
    assert content(h) == original, (copied, content(h), original)
    # A single marked phrase has no structure, but Paperly's own Markdown always formats.
    word = SHOWN.index("speed")
    send(editor, EM_SETSEL, word, word + 5)
    command(frame, COPY_MARKDOWN)
    until(lambda: h.clipboard() == "_speed_", "one marked word copied")
    editor = new_note(app, frame)
    command(frame, PASTE)
    typed(editor, "speed", "one marked word")
    save(h, frame)
    assert content(h)[2] == [(0, 0, 5, 0)], content(h)
    results["round trip"] = f"{len(original[1])} blocks and {len(original[2])} spans identical in the library"

    # 4. Plain stays plain: the command, code blocks, plain copies made in Paperly, code with
    #    comments, one marker, and the setting turned off.
    two = "# one\n# two"
    count = formatted(h)

    def stays(how, value=two):
        page = new_note(app, frame)
        how(page, value)
        typed(page, value, "plain paste")
        assert formatted(h) == count and not toast(frame), value

    def put(page, value):
        h.paste(frame, value)

    def plain(page, value):
        h.clipboard(value.replace("\n", "\r\n"))
        command(frame, PASTE_PLAIN)

    def plain_keys(page, value):
        h.clipboard(value.replace("\n", "\r\n"))
        press_held(frame, page, ord("V"), lambda: text(page) != "", "Ctrl+Shift+Alt+V", ctrl=True, shift=True, alt=True)

    def in_code(page, value):
        command(frame, 256)
        h.paste(frame, value)

    def as_code(page, value):
        h.clipboard(value.replace("\n", "\r\n"))
        command(frame, PASTE_CODE)

    def own_copy(page, value):
        as_code(page, value)
        typed(page, value, "code to copy")
        send(page, EM_SETSEL, 0, len(value))
        command(frame, COPY)
        page = new_note(app, frame)
        command(frame, PASTE)

    stays(plain)
    stays(plain_keys)
    stays(in_code)
    stays(as_code)
    stays(own_copy)
    stays(put, "import os\n# read\nx = 1\n# write\ny = 2")
    stays(put, "# one line only")
    stays(put, "```\n```")
    command(frame, AUTOFORMAT)
    stays(put)
    command(frame, AUTOFORMAT)
    results["plain"] = "Paste plain text, code blocks, Paste as code, copies from Paperly, commented code, one marker, setting off"

    # 5. In the middle of a paragraph the code keeps its own lines, and the page matches the model.
    editor = new_note(app, frame)
    type_text(editor, "before after")
    typed(editor, "before after", "sentence")
    send(editor, EM_SETSEL, 7, 7)
    h.paste(frame, "```\nx = 1\n```")
    typed(editor, "before \nx = 1\nafter", "code between the halves")
    save(h, frame)
    assert kinds(h) == ["paragraph", "code", "paragraph"], kinds(h)
    send(editor, EM_SETSEL, 7, 13)
    h.paste(frame, "- a\n- b")
    typed(editor, "before \na\nb\nafter", "a list over the code")
    command(frame, UNDO)
    command(frame, UNDO)
    typed(editor, "before \nx = 1\nafter", "the code is back")
    save(h, frame)
    assert kinds(h) == ["paragraph", "code", "paragraph"], kinds(h)
    results["places"] = "splits a paragraph around code; replaces a selection and undoes"

    # 6. A long answer takes the bulk path; undo and redo still work.
    times = 330
    editor = new_note(app, frame)
    started = time.perf_counter()
    h.paste(frame, "\n".join([ANSWER] * times))
    elapsed = (time.perf_counter() - started) * 1000
    long = "\n".join([SHOWN] * times)
    typed(editor, long, "long answer")
    assert len(long) > 64 * 1024, len(long)
    command(frame, UNDO)
    typed(editor, "\n".join([ANSWER] * times), "long answer, plain")
    command(frame, REDO)
    typed(editor, long, "long answer again")
    save(h, frame)
    assert kinds(h) == KINDS * times
    results["long answer"] = f"{len(long)} characters pasted and formatted in {elapsed:.0f} ms"

    # 7. Quick Note formats too, also when the paste waits for the previous note to save.
    editor = new_note(app, frame)
    type_text(editor, "unsaved")
    typed(editor, "unsaved", "edit before Quick Note")
    with closing(sqlite3.connect(h.database, isolation_level=None)) as lock:
        lock.execute("BEGIN IMMEDIATE")
        post(frame, 0x111, QUICK, 0)
        time.sleep(0.1)
        h.paste(frame, ANSWER)
        time.sleep(0.1)
        assert text(frame) == "Paperly" and logical(text(editor)) == "unsaved", "the paste waits for the save"
        lock.execute("ROLLBACK")
    until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note", 10)
    typed(editor, SHOWN, "the waiting paste is formatted")
    assert toast(frame), "toast in Quick Note"
    save(h, frame)
    assert kinds(h) == KINDS, kinds(h)
    command(frame, DONE)
    until(lambda: text(frame) == "Paperly", "back from Quick Note")
    assert not toast(frame), "the toast stays with its note"
    results["Quick Note"] = "a paste that waited for a locked save is formatted"
    save(h, frame)
    h.close(app, frame)


def classic(h, results):
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    h.paste(frame, ANSWER)
    typed(get_item(frame, EDITOR), ANSWER, "classic pastes plain text")
    h.close(app, frame)
    assert h.latest_content()[0] == ANSWER, h.latest_content()
    results["classic"] = "Ctrl+V pastes the characters as before"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    results = {}
    for name, run in (("journey", journey), ("classic", classic)):
        with Harness(exe, evidence / name) as h:
            run(h, results)
    (evidence / "ui-paste.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for key, value in results.items():
        print(f"{key}: {value}")
    print("Smart paste journey passed.")


if __name__ == "__main__":
    main()
