"""U6 Copy for AI (chrome=new): the open note, a selection, and a note copied from its row without
opening it. Titles, notebook and source lead the text, code is unchanged, and revision mode does not
copy covered answers. Synthetic data only, on a private window station with its own clipboard.
Usage: ui_copy.py Paperly.exe evidence-dir"""

from contextlib import closing
import json
import sqlite3
import sys
from pathlib import Path

from capture import EDITOR, WM_COMMAND, Harness, get_item, logical, send, state, text, until
from library_ui import focus
from ui_chrome import VK_END, VK_RETURN, command, marks, modern, press, seed_study
from ui_editor import BUBBLE, COPY_MARKDOWN, EM_SETSEL, NEW_PAGE, popup, save, type_text, typed
from ui_library import parts, select_title, size, titles

COPY_FOR_AI, ROW_COPY_MARKDOWN, ROW_COPY_FOR_AI, OPEN_ROW, REVISION, STATUS = 320, 454, 455, 409, 425, 103
SOURCE = "https://example.com/a_b_c?x=*1*"
CODE = "Map<String, Integer> m = new HashMap<>();\n\tm.put(\"a_b\", 2 * 3);  // # **not** formatting"


def prepare(h):
    """Generics gets a source and a code block; Streams gets a typed title."""
    seed_study(h)
    modern(h)
    with closing(sqlite3.connect(h.database)) as db, db:
        note = {title: n for n, title in db.execute("SELECT id,derived_title FROM notes")}
        db.execute("UPDATE notes SET source=? WHERE id=?", (SOURCE, note["Generics"]))
        first, second = CODE.split("\n")
        for i, line in enumerate((first, second)):
            block = 90000 + i
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8,kind) VALUES(?,?,?,?,'code')",
                       (block, note["Generics"], 900000 + i, line))
            db.execute("INSERT INTO block_identities VALUES(?,?)", (block, note["Generics"]))
        db.execute("UPDATE notes SET manual_title='My *streams*' WHERE id=?", (note["Streams and lambdas"],))
        body = {title: [row[0] for row in db.execute("SELECT text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key", (n,))]
                for title, n in note.items()}
    return body


def journey(h, results):
    body = prepare(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    size(frame, 1320, 820)
    _, _, notes = parts(frame)

    def copied(number):
        """The clipboard after a copy command, with a sentinel so an old copy cannot pass."""
        h.clipboard("nothing yet")
        send(frame, WM_COMMAND, number, 0)
        until(lambda: h.clipboard() != "nothing yet", f"copy {number}")
        return logical(h.clipboard())

    # The list cannot take focus on this station (IsWindowVisible is false), but it takes keys.
    until(lambda: "Generics" in titles(app, notes), "recent notes")

    # 1. From the row, as last saved. The open note stays open and nothing is written.
    before = logical(text(editor))
    with closing(sqlite3.connect(h.database)) as db:
        stored = list(db.execute("SELECT id,rev,activity FROM notes ORDER BY id"))
    select_title(app, notes, "Generics")
    ai = copied(ROW_COPY_FOR_AI)
    lead = f"# Generics\n\nNotebook: Java Notes \u00b7 Source: {SOURCE}\n\n"
    assert ai.startswith(lead) and ai.endswith("\n" + CODE + "\n```"), ai
    assert ai.count("Generics") == 1 + sum(line.count("Generics") for line in body["Generics"][1:]), ai
    plain = copied(ROW_COPY_MARKDOWN)
    assert plain.startswith("Generics\n") and "Notebook:" not in plain and CODE in plain, plain
    select_title(app, notes, "My *streams*")
    ai = copied(ROW_COPY_FOR_AI)
    assert ai.startswith("# My \\*streams\\*\n\nNotebook: Java Notes\n\nStreams and lambdas"), ai
    assert logical(text(editor)) == before, "copying a row opens nothing"
    with closing(sqlite3.connect(h.database)) as db:
        assert stored == list(db.execute("SELECT id,rev,activity FROM notes ORDER BY id")), "copying writes nothing"
    results["row"] = "title, notebook, source and code; the open note and the library are untouched"

    # 2. The open note, with an edit that is not saved yet, from the palette's command and its row.
    command(frame, NEW_PAGE)
    until(lambda: text(editor) == "" and focus(app) == editor, "new note")
    h.clipboard("nothing yet")
    command(frame, COPY_FOR_AI)
    until(lambda: text(get_item(frame, STATUS)) == "Nothing to copy.", "an empty note copies nothing")
    assert h.clipboard() == "nothing yet"
    type_text(editor, "Plan\nfirst step\nsecond")
    typed(editor, "Plan\nfirst step\nsecond", "text")
    whole = "# Plan\n\nNotebook: Inbox\n\nfirst step\nsecond"
    assert copied(COPY_FOR_AI) == whole, h.clipboard()
    save(h, frame)
    type_text(editor, "!")
    typed(editor, "Plan\nfirst step\nsecond!", "unsaved edit")
    assert copied(COPY_FOR_AI) == whole + "!", h.clipboard()

    # 3. A selection names its note. The bubble's button does the same.
    send(editor, EM_SETSEL, 5, 10)
    excerpt = "From: Plan \u00b7 Notebook: Inbox\n\nfirst"
    assert copied(COPY_FOR_AI) == excerpt, h.clipboard()
    command(frame, BUBBLE)
    until(lambda: popup("Paperly.Bubble"), "bubble")
    h.clipboard("nothing yet")
    press(editor, VK_END)  # The last button.
    press(editor, VK_RETURN)
    until(lambda: not popup("Paperly.Bubble"), "the bubble closes to copy")
    # The app tells this thread's window that it lost the clipboard, so wait in a send, not a poll.
    send(editor, 0, 0, 0)
    assert logical(h.clipboard()) == excerpt, h.clipboard()
    assert copied(COPY_MARKDOWN) == "first", "Copy as Markdown adds nothing"
    results["open note"] = "unsaved text, a selection, the bubble and an empty note"
    save(h, frame)

    # 4. Covered answers are not copied in revision. The save's refresh of the list comes first: without
    #    focus, which this station cannot give the list, it moves the selection back to the open note.
    def refreshed():
        trace = [mark for _, mark in marks(h, "")]
        return "LibraryViewUpdated" in trace[len(trace) - trace[::-1].index("SaveAcknowledged"):]
    until(refreshed, "the list after the save")
    select_title(app, notes, "Collections Framework")
    command(frame, OPEN_ROW)
    until(lambda: logical(text(editor)).startswith("Collections Framework"), "open the study note")
    command(frame, REVISION)
    h.clipboard("nothing yet")
    command(frame, COPY_FOR_AI)
    until(lambda: text(get_item(frame, STATUS)) == "End revision to work on the page.", "refused in revision")
    assert h.clipboard() == "nothing yet"
    command(frame, REVISION)
    results["revision"] = "refused while answers are covered"
    h.close(app, frame)


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    results = {}
    with Harness(exe, evidence / "journey") as h:
        journey(h, results)
    (evidence / "ui-copy.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for key, value in results.items():
        print(f"{key}: {value}")
    print("Copy for AI journey passed.")


if __name__ == "__main__":
    main()
