"""U5 journey (chrome=new): the Study panel, revision on the page and spaced review. Synthetic data.

- journey: the panel's tabs, going to, renaming, detaching, reattaching and removing marks; revision
  in place by keyboard; Review with grades, a changed question, and a grade given just before closing.
- failures: grades and saves while another program locks the library.
- covers: 40 answers painted in the highlight colour. Until Reveal no pixel of that colour is on
  screen, at any scroll position, size, zoom or theme; one Reveal shows exactly one answer.
- session: 200 due questions in rounds of 30. No window holds an answer before its Reveal; then the
  typing and memory budgets.
- screens: PNG captures in light and dark.

Runs on a desktop of the interactive station, where PrintWindow reads real pixels.
Usage: ui_study.py Paperly.exe evidence-dir [journey] [failures] [covers] [session] [screens]"""

from collections import Counter
from contextlib import closing
import csv
import json
import math
import sqlite3
import sys
import time
from pathlib import Path

from capture import (EDITOR, STATUS, WM_CHAR, WM_COMMAND, WM_KEYDOWN, Harness, dialog_controls, get_item, logical, post,
                     report_latency, send, state, text, until)
from library_ui import focus, set_text
from ui_chrome import (LIBRARY_NOTES, LIBRARY_SIDEBAR, VK_DOWN, VK_ESCAPE, VK_RETURN, VK_RIGHT, accessible, command, marks,
                       modern, press, problem, row_text, rows, seed_study, selected)
from ui_editor import grab, save_png
from ui_library import choose_place, private_bytes
from ui_sheets import FIELD, dialogs, find_child, get_long, gone, sheet, shown, size, tap

VK_BACK, VK_SPACE, VK_LEFT, VK_DELETE, VK_F2 = 0x08, 0x20, 0x25, 0x2E, 0x71
STUDY, OUTLINE, REVISION, REVIEW, UNDO, SAVE = 421, 424, 425, 318, 213, 200
TAB = 900
REVEAL, CONTINUE, END, QUESTION, ANSWER, DETAIL, GRADE = 1, 5, 4, 20, 21, 22, 10
SLIP = 3000
LB_GETCOUNT, LB_GETCURSEL, LB_SETCURSEL, LB_GETTEXT, LB_GETTEXTLEN = 0x18B, 0x188, 0x186, 0x189, 0x18A
EM_SETSEL, WM_VSCROLL, WM_MOUSEWHEEL, BM_CLICK = 0xB1, 0x115, 0x20A, 0xF5
ES_READONLY = 0x800


def query(h, sql, *values):
    with closing(sqlite3.connect(f"file:{h.database}?mode=ro", uri=True)) as db:
        return db.execute(sql, values).fetchall()


def child(frame, kind):
    return find_child(frame, None, kind, None)


def panel(frame):
    return until(lambda: (lambda w: w if shown(w) else None)(child(frame, "Paperly.Study")), "Study panel")


def named(container, name):
    """A visible button whose accessible name starts with name."""
    for control, kind, _ in dialog_controls(container):
        if kind == "Button" and shown(control) and text(control).startswith(name):
            return control
    return None


def list_rows(control):
    import ctypes as C
    found = []
    for i in range(send(control, LB_GETCOUNT, 0, 0)):
        buffer = C.create_unicode_buffer(send(control, LB_GETTEXTLEN, i, 0) + 1)
        send(control, LB_GETTEXT, i, C.addressof(buffer))
        found.append(buffer.value)
    return found


def click(control):
    assert control, "button on screen"
    post(control, BM_CLICK, 0, 0)


def page(frame):
    return until(lambda: (lambda w: w if shown(w) else None)(child(frame, "Paperly.Review")), "Review page")


def keyed(h):
    """What the v6 migration does for real questions: a stable key on each."""
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("UPDATE anchors SET review_key=id+700000 WHERE question=1") if any(
            r[1] == "id" for r in db.execute("PRAGMA table_info(anchors)")) else \
            db.execute("UPDATE anchors SET review_key=note_id*1000+ordinal+1 WHERE question=1")
        db.execute("UPDATE anchors SET label='Question '||note_id||'.'||ordinal WHERE question=1")


def journey(h, results):
    seed_study(h)
    keyed(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    original = text(editor)

    # The panel: three tabs over one list.
    command(frame, STUDY)
    study = panel(frame)
    items = next(c for c, kind, _ in dialog_controls(study) if kind == "ListBox")
    until(lambda: focus(app) == items, "Study list focus")
    until(lambda: len(list_rows(items)) == 2, "two questions")
    assert list_rows(items)[0] == "Question 10.1, Not reviewed yet", list_rows(items)
    assert named(study, "Questions 2") and named(study, "Ribbons 1") and named(study, "Outline"), "tabs"
    assert accessible(items)[0] == "Questions", accessible(items)
    click(named(study, "Ribbons"))
    until(lambda: list_rows(items)[:1] and list_rows(items)[0].startswith("Mark"), "ribbon row")
    click(named(study, "Outline"))
    until(lambda: list_rows(items) == [], "no headings yet")
    click(named(study, "Questions"))
    until(lambda: len(list_rows(items)) == 2, "questions again")
    for i in range(3):
        assert get_item(study, TAB + i), "tab ids"

    # F2 renames, Enter goes there, Delete removes and Ctrl+Z brings it back.
    command(frame, STUDY)
    until(lambda: focus(app) == items, "back in the list")
    send(items, LB_SETCURSEL, 0, 0)
    post(items, WM_KEYDOWN, VK_F2, 1)
    box = sheet("Edit question")
    set_text(get_item(box, FIELD), "What are the core interfaces?")
    post(get_item(box, FIELD), WM_KEYDOWN, VK_RETURN, 1)
    gone(box, "Edit question closes")
    until(lambda: list_rows(items)[0].startswith("What are the core interfaces?"), "renamed")
    until(lambda: focus(app) == items, "focus back in the list")
    press(items, VK_RETURN)
    until(lambda: focus(app) == editor, "Enter goes to the paragraph")
    send(items, LB_SETCURSEL, 1, 0)
    command(frame, STUDY)
    until(lambda: focus(app) == items, "list focus")
    press(items, VK_DELETE)
    until(lambda: len(list_rows(items)) == 1, "question removed")
    command(frame, UNDO)
    until(lambda: len(list_rows(items)) == 2, "undo brings it back")

    # Deleting the paragraph detaches both; the card names one and reattaches at the caret.
    start = logical(original).index("\n") + 1
    end = logical(original).index("\n", start) + 1
    send(editor, EM_SETSEL, start, end)
    press(editor, VK_BACK)
    until(lambda: "ArrayList" not in text(editor), "answer deleted")
    attach = until(lambda: named(study, "Reattach to caret"), "placement card")
    assert all("Needs placement" in row for row in list_rows(items)), list_rows(items)
    send(editor, EM_SETSEL, start, start)
    click(attach)
    until(lambda: sum("Needs placement" in row for row in list_rows(items)) == 1, "one reattached")
    click(named(study, "Remove the mark that needs placement"))
    until(lambda: not named(study, "Reattach to caret"), "card gone")
    for _ in range(3):
        command(frame, UNDO)
    until(lambda: "ArrayList" in text(editor) and len(list_rows(items)) == 2 and
          not any("Needs placement" in row for row in list_rows(items)), "undo restores text and marks")
    command(frame, SAVE)
    until(lambda: query(h, "SELECT count(*) FROM anchors WHERE note_id=10 AND question=1 AND block_id IS NOT NULL") == [(2,)] and
          query(h, "SELECT label FROM anchors WHERE note_id=10 AND ordinal=1") == [("What are the core interfaces?",)], "saved")

    # Revision in place, by keyboard alone. The text does not change.
    before = text(editor)
    command(frame, REVISION)
    reveal = until(lambda: named(study, "Reveal answer to: What are the core interfaces?"), "revision question")
    until(lambda: focus(app) == reveal, "Reveal has focus")
    assert get_long(editor, -16) & ES_READONLY, "page is read-only"
    slip = get_item(frame, SLIP)
    assert shown(slip) and text(slip).startswith("Answer covered"), text(slip)
    assert not shown(get_item(child(frame, "Paperly.Library"), LIBRARY_NOTES)), "list snippets are out of sight"
    post(editor, 0x201, 1, 0x00100010)
    until(lambda: focus(app) == reveal, "clicking the page keeps focus on Reveal")
    send(editor, WM_CHAR, ord("x"), 1)
    assert text(editor) == before, "typing changed the page"
    tap(reveal, VK_SPACE)
    until(lambda: not shown(slip), "Space reveals")
    press(reveal, VK_RIGHT)
    until(lambda: text(reveal) == "Reveal answer to: Question 10.2" and shown(slip), "next question covers the shared paragraph again")
    press(reveal, VK_LEFT)
    until(lambda: not shown(slip), "back to the revealed one")
    press(reveal, VK_RIGHT)
    until(lambda: shown(slip), "forward")
    click(slip)
    until(lambda: not shown(slip) and text(reveal) == "Finish revision", "clicking the slip reveals")
    press(reveal, VK_ESCAPE)
    until(lambda: focus(app) == editor, "Esc returns to the page")
    assert not get_long(editor, -16) & ES_READONLY and text(editor) == before, "page is editable and unchanged"
    # A command that needs the page ends revision first.
    command(frame, REVISION)
    until(lambda: shown(get_item(frame, SLIP)), "revision again")
    command(frame, OUTLINE)
    until(lambda: not get_long(editor, -16) & ES_READONLY and focus(app) == items, "outline ends revision")

    # Review from the sidebar: six questions, never graded.
    library = child(frame, "Paperly.Library")
    sidebar = get_item(library, LIBRARY_SIDEBAR)
    until(lambda: any(r == "Review, 6 questions due" for r in rows(app, sidebar)), f"due count {rows(app, sidebar)}")
    command(frame, 203)  # Library list, then its sidebar.
    until(lambda: focus(app) == get_item(library, LIBRARY_NOTES), "note list")
    press(get_item(library, LIBRARY_NOTES), VK_LEFT)
    until(lambda: focus(app) == sidebar, "sidebar")
    choose_place(app, sidebar, "Review")
    review = page(frame)
    assert focus(app) == sidebar, "arrowing onto Review keeps focus in the sidebar"
    press(sidebar, VK_DOWN)
    until(lambda: not shown(review) and row_text(app, sidebar, selected(sidebar)).startswith("Trash,"), "arrowing on leaves Review")
    choose_place(app, sidebar, "Review")
    press(sidebar, VK_RETURN)
    until(lambda: shown(review) and focus(app) == get_item(review, REVEAL), "Enter starts the review")
    answer, question = get_item(review, ANSWER), get_item(review, QUESTION)
    assert not shown(editor), "the page is out of the way"
    expected = {0: (1, 2.3, 1), 1: (2, 2.5, 0), 2: (3, 2.5, 0), 3: (6, 2.6, 0)}
    for grade in range(4):
        assert text(answer) == "", "an answer before Reveal"
        asked = text(question)
        assert text(get_item(review, REVEAL)) == "Reveal answer to: " + asked
        press(get_item(review, REVEAL), ord("1") + grade)  # Not yet: nothing is graded before Reveal.
        tap(get_item(review, REVEAL), VK_SPACE)
        until(lambda: text(answer) and focus(app) == answer, "answer shown")
        press(answer, ord("1") + grade)
        until(lambda: text(question) != asked and text(answer) == "", "next question")
        days, ease, lapses = expected[grade]
        row = until(lambda: query(h, """SELECT interval_days,ease,lapses,reviews,
                                        round(julianday(datetime(due_utc,'localtime'))-julianday(date('now','localtime')))
                                        FROM anchors WHERE label=? AND reviews=1""", asked), "grade saved")
        assert row == [(days, ease, lapses, 1, days)], (grade, row)
    until(lambda: any(r == "Review, 2 questions due" for r in rows(app, sidebar)), "due count follows")
    # E changes the wording of a question in a note that is not open.
    press(get_item(review, REVEAL), ord("E"))
    box = sheet("Edit question")
    set_text(get_item(box, FIELD), "What do light reactions make?")
    post(get_item(box, FIELD), WM_KEYDOWN, VK_RETURN, 1)
    gone(box, "sheet closes")
    until(lambda: text(question) == "What do light reactions make?", "new wording")
    until(lambda: query(h, "SELECT count(*) FROM anchors WHERE label='What do light reactions make?'") == [(1,)], "wording saved")
    until(lambda: focus(app) == get_item(review, REVEAL), "focus back on Reveal")
    # Open note goes to the paragraph.
    click(named(review, "Open note"))
    until(lambda: text(editor).startswith("Photosynthesis") and not shown(review) and focus(app) == editor, "Open note")
    until(lambda: "Saved" in text(get_item(frame, STATUS)), "note settled")

    # The open note's own question: the grade reaches the document, and closing at once keeps it.
    command(frame, REVIEW)
    until(lambda: shown(review) and focus(app) == get_item(review, REVEAL), "Review by command")
    asked = text(question)
    tap(get_item(review, REVEAL), VK_SPACE)
    until(lambda: text(answer), "answer")
    press(answer, ord("3"))
    h.close(app, frame)
    assert query(h, "SELECT reviews,interval_days FROM anchors WHERE label=?", asked) == [(1, 3)], "grade lost on close"
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    until(lambda: text(editor).startswith("Photosynthesis"), "note reopened")
    # Editing and saving the note keeps its grades.
    send(editor, EM_SETSEL, 0, 0)
    send(editor, WM_CHAR, ord("X"), 1)
    command(frame, SAVE)
    until(lambda: query(h, "SELECT count(*) FROM notes WHERE derived_title LIKE 'XPhoto%'") == [(1,)], "edit saved")
    assert query(h, "SELECT reviews,interval_days FROM anchors WHERE label=?", asked) == [(1, 3)], "a save reset the grade"
    # The last question; then nothing is due and the page says when the next one is.
    command(frame, REVIEW)
    review = page(frame)
    question, answer = get_item(review, QUESTION), get_item(review, ANSWER)
    until(lambda: focus(app) == get_item(review, REVEAL), "last question")
    tap(get_item(review, REVEAL), VK_SPACE)
    until(lambda: text(answer), "last answer")
    press(answer, ord("4"))
    until(lambda: text(question) == "All done for today", "done")
    assert "The next question comes back tomorrow." in text(get_item(review, DETAIL)), text(get_item(review, DETAIL))
    press(get_item(review, END), VK_ESCAPE)
    until(lambda: not shown(review) and focus(app) == editor, "Esc ends Review")
    command(frame, REVIEW)
    until(lambda: shown(review) and text(question) == "Nothing is due", "empty state")
    command(frame, REVIEW)
    until(lambda: not shown(review), "closed")
    assert not dialogs(app), dialogs(app)
    h.close(app, frame)
    results["journey"] = "passed"
    print("Study panel, revision and Review journey passed.", flush=True)


def failures(h, results):
    """Another program holds the library: no grade is lost quietly, and a failed save stays in sight."""
    seed_study(h)
    keyed(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    command(frame, REVIEW)
    review = page(frame)
    question, answer = get_item(review, QUESTION), get_item(review, ANSWER)
    until(lambda: focus(app) == get_item(review, REVEAL), "review")
    first = text(question)
    with closing(sqlite3.connect(h.database, isolation_level=None)) as lock:
        lock.execute("BEGIN IMMEDIATE")
        tap(get_item(review, REVEAL), VK_SPACE)
        until(lambda: text(answer), "answer while locked")
        press(answer, ord("3"))
        until(lambda: text(question) != first, "the next question does not wait for the disk")
        library = child(frame, "Paperly.Library")
        sidebar = get_item(library, LIBRARY_SIDEBAR)
        until(lambda: "Review, 5 questions due" in rows(app, sidebar), "counted at once")
        until(lambda: "Review, 6 questions due" in rows(app, sidebar), "the failed grade is due again", 20)
        lock.execute("ROLLBACK")
    seen = []
    for _ in range(6):
        until(lambda: text(question) not in seen, "next question")
        seen.append(text(question))
        tap(get_item(review, REVEAL), VK_SPACE)
        until(lambda: text(answer), "answer")
        press(answer, ord("3"))
        until(lambda: text(answer) == "", "graded")
    assert seen[-1] == first, f"{first} did not come again: {seen}"
    until(lambda: query(h, "SELECT count(*) FROM anchors WHERE question=1 AND reviews=1") == [(6,)], "all grades saved")
    command(frame, REVIEW)
    until(lambda: focus(app) == editor, "page")
    with closing(sqlite3.connect(h.database, isolation_level=None)) as lock:
        lock.execute("BEGIN IMMEDIATE")
        send(editor, WM_CHAR, ord("Z"), 1)
        command(frame, REVIEW)
        until(lambda: "The library is busy" in problem(frame), "Retry in sight", 20)
        assert shown(editor) and not shown(review), "Review hides the page with the error"
        assert "Z" in text(editor), "text lost"
        lock.execute("ROLLBACK")
    command(frame, 204)
    state(frame, "Saved")
    h.close(app, frame)
    results["failures"] = "passed"
    print("Failed grade came again; failed save stayed in sight.", flush=True)


ANSWERS = 40


def seed_covers(h):
    """One note: a prompt line, then an answer paragraph that is highlighted from end to end."""
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    h.close(app, frame)
    lines = ["Covered answers"]
    for i in range(ANSWERS):
        lines += [f"Topic {i} in plain text", f"Answer {i} " + "hidden words that wrap over more than one line " * (1 + i % 5)]
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                      VALUES(10,1,'covers','Covered answers',1,'seed',99,1024)""")
        for j, line in enumerate(lines):
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)", (100 + j, 10, (j + 1) * 1024, line))
            if line.startswith("Answer"):
                db.execute("INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(?,0,?,2,'')", (100 + j, len(line)))
                db.execute("""INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context,review_key)
                              VALUES(10,?,?,0,1,?,'',?)""", (j // 2 - 1, 100 + j, f"Question {j // 2 - 1}", 5000 + j))
        db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) VALUES(10,100,0,100,0)")
        db.execute("""INSERT INTO revisions(note_id,revision,created_utc,title,body_utf8,caret_u16,first_visible_u16,
                      legacy_first_visible_line,block_ids,spans) VALUES(10,1,datetime('now'),'Covered answers',?,0,0,0,'','')""",
                   ("\n".join(lines),))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id=10")


def highlighted(control, colour):
    _, width, height, pixels = grab(control)
    data = bytes(pixels)
    total, at = 0, data.find(colour)
    while at >= 0:
        if at % 4 == 0:
            total += 1
        at = data.find(colour, at + 1)
        if total > 20000:
            break
    return total


def common_colours(frame):
    """The page's most common colours: the paper, then the answers' highlight."""
    pixels = bytes(grab(get_item(frame, EDITOR))[3])
    return Counter(pixels[i:i + 3] for i in range(0, len(pixels), 4 * 7)).most_common(8)


def covers(h, results):
    seed_covers(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    checks, scrolls = 0, 0
    for theme, number, rgb in (("light", 227, None), ("dark", 228, None)):
        size(frame, 1320, 820)
        command(frame, number)
        time.sleep(0.4)
        # The highlight is the second most common colour of the page after the paper.
        palette = common_colours(frame)
        colour = palette[1][0]
        base = highlighted(frame, colour)
        assert base > 4000, f"{theme}: no highlighted answers to hide: {palette}"
        for width, height, zoom in ((1320, 820, 0), (1000, 700, 2), (560, 620, 0), (420, 480, 0)):
            size(frame, width, height)
            for _ in range(zoom):
                command(frame, 238)
            command(frame, REVISION)
            until(lambda: get_long(editor, -16) & ES_READONLY, "revision")
            time.sleep(0.15)
            for step in range(24):
                found = highlighted(frame, colour)
                assert found == 0, f"{theme} {width}x{height}: {found} answer pixels at step {step}"
                checks += 1
                if step % 3 == 0:
                    post(editor, WM_MOUSEWHEEL, (-120 & 0xFFFF) << 16, 0)
                elif step % 3 == 1:
                    post(editor, WM_VSCROLL, 3, 0)
                else:
                    post(editor, WM_VSCROLL, 1, 0)
                scrolls += 1
            for _ in range(30):  # Pixels while it moves, not only at rest.
                post(editor, WM_VSCROLL, 0, 0)
                post(editor, WM_VSCROLL, 3, 0)
                assert highlighted(frame, colour) == 0, f"{theme} {width}x{height}: an answer flashed while scrolling"
                checks += 1
            study = panel(frame)
            button = named(study, "Reveal answer to: Question 0")
            press(button, VK_RIGHT)
            press(button, VK_LEFT)
            until(lambda: text(button).endswith("Question 0"), "first question")
            tap(button, VK_SPACE)
            until(lambda: highlighted(frame, colour) > 200, "Reveal shows the answer")
            revealed = highlighted(frame, colour)
            press(button, VK_RIGHT)
            until(lambda: text(button).endswith("Question 1"), "second question")
            press(button, VK_ESCAPE)
            until(lambda: not get_long(editor, -16) & ES_READONLY, "ended")
            time.sleep(0.1)
            command(frame, 240)
            results[f"covers {theme} {width}x{height}"] = {"revealed pixels": revealed}
    assert not dialogs(app)
    h.close(app, frame)
    results["covered frames checked"] = checks
    print(f"{checks} frames over {scrolls} scroll steps: no answer pixel before Reveal.", flush=True)


def session(h, results):
    """200 due questions over 20 notes."""
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    h.close(app, frame)
    with closing(sqlite3.connect(h.database)) as db, db:
        for n in range(20):
            note = 10 + n
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,1,?,?,1,'seed',?,?)""", (note, f"s{n}", f"Session {n}", 100 - n, 1024 * (n + 1)))
            body = [f"Session {n}"]
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,1024,?)", (note * 1000, note, body[0]))
            for q in range(10):
                body.append(f"SECRET {n}.{q} " + "the paragraph that answers it. " * 12)
                block = note * 1000 + q + 1
                db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)", (block, note, (q + 2) * 1024, body[-1]))
                db.execute("""INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context,review_key,
                              due_utc,interval_days,ease,reviews) VALUES(?,?,?,0,1,?,'',?,datetime('now',?),3,2.5,1)""",
                           (note, q, block, f"Prompt {n}.{q}", block, f"-{n * 10 + q + 1} minutes"))
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) VALUES(?,?,0,?,0)",
                       (note, note * 1000, note * 1000))
            db.execute("""INSERT INTO revisions(note_id,revision,created_utc,title,body_utf8,caret_u16,first_visible_u16,
                          legacy_first_visible_line,block_ids,spans) VALUES(?,1,datetime('now'),?,?,0,0,0,'','')""",
                       (note, body[0], "\n".join(body)))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id>=10")
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    editor = get_item(frame, EDITOR)
    command(frame, REVIEW)
    review = page(frame)
    reveal, question, answer = (get_item(review, i) for i in (REVEAL, QUESTION, ANSWER))
    until(lambda: focus(app) == reveal, "review")
    start, peak = private_bytes(app), 0
    seen, shows, grades = [], [], []
    for i in range(200):
        prompt = text(question)
        number = prompt.removeprefix("Prompt ")
        for control, _, _ in dialog_controls(review):
            assert "SECRET" not in text(control), f"an answer in a window before Reveal: {prompt}"
        seen.append(prompt)
        began = time.perf_counter()
        send(reveal, BM_CLICK, 0, 0)
        shows.append((time.perf_counter() - began) * 1000)
        assert text(answer).startswith(f"SECRET {number} "), (prompt, text(answer)[:40])
        began = time.perf_counter()
        send(get_item(review, GRADE + 2), BM_CLICK, 0, 0)
        grades.append((time.perf_counter() - began) * 1000)
        assert text(answer) == "" or not shown(answer), "the answer stays after a grade"
        if (i + 1) % 30 == 0 and i < 199:
            until(lambda: text(question) == "Round finished", "round end")
            assert f"{199 - i} still due today" in text(get_item(review, DETAIL)), text(get_item(review, DETAIL))
            send(get_item(review, CONTINUE), BM_CLICK, 0, 0)
            until(lambda: text(question).startswith("Prompt"), "next round")
        peak = max(peak, private_bytes(app)[0])
    assert len(set(seen)) == 200, f"{200 - len(set(seen))} questions came twice"
    ages = [int(p.split()[1].split(".")[0]) * 10 + int(p.split(".")[1]) for p in seen]
    assert ages == sorted(ages, reverse=True), "oldest due first"
    until(lambda: text(question) == "All done for today", "all done")
    until(lambda: query(h, "SELECT count(*) FROM anchors WHERE reviews=2 AND round(interval_days,1)=7.5") == [(200,)], "every grade on disk", 15)
    command(frame, REVIEW)
    until(lambda: focus(app) == editor, "back on the page")
    dispatch, paint = [], []
    send(editor, EM_SETSEL, 0, 0)
    for i in range(120):
        inputs = len(marks(h, "TypedPaint"))
        began = time.perf_counter()
        send(editor, WM_CHAR, ord("a") + i % 26, 0)
        dispatch.append((time.perf_counter() - began) * 1000)
        until(lambda: len(marks(h, "TypedPaint")) > inputs, "typed paint", 5)
        pair = [int(t) for t, name in marks(h, "Typed") if name in ("TypedInput", "TypedPaint")][-2:]
        paint.append((pair[1] - pair[0]) / 1000)
        time.sleep(0.02)
    time.sleep(1)
    end = private_bytes(app)
    h.close(app, frame)
    p95 = lambda values: round(sorted(values)[math.ceil(.95 * len(values)) - 1], 2)
    report_latency("Reveal, 200 questions", shows)
    report_latency("Grade to next question", grades)
    report_latency("Typing dispatch after the session", dispatch)
    report_latency("Typing input to paint after the session", paint)
    results["session"] = {"questions": 200, "reveal p95 ms": p95(shows), "grade p95 ms": p95(grades), "typing dispatch p95 ms": p95(dispatch),
                          "typing paint p95 ms": p95(paint), "private WS MiB start/peak/end":
                          [round(v / 2**20, 2) for v in (start[0], peak, end[0])]}
    with (h.evidence / "session.csv").open("w", encoding="utf-8", newline="") as out:
        csv.writer(out).writerows([("question", "reveal_ms", "grade_ms"), *zip(seen, shows, grades)])
    print(results["session"], flush=True)
    if "release" in str(h.executable).lower():
        assert p95(dispatch) <= 32 and p95(paint) <= 32, "typing budget"
        assert max(peak, end[0]) <= 50 * 2**20, "memory budget"


def screens(h, results):
    seed_study(h)
    keyed(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    shots = []

    def shot(name):
        time.sleep(0.4)
        save_png(frame, [], folder / f"{name}.png")
        shots.append(f"{name}.png")

    for theme, number in (("light", 227), ("dark", 228)):
        size(frame, 1320, 820)
        command(frame, number)
        command(frame, STUDY)
        study = panel(frame)
        shot(f"1-questions-{theme}")
        value = logical(text(editor))
        start = value.index("\n") + 1
        send(editor, EM_SETSEL, start, value.index("\n", start) + 1)
        press(editor, VK_BACK)
        until(lambda: named(study, "Reattach to caret"), "card")
        shot(f"2-placement-{theme}")
        command(frame, UNDO)
        until(lambda: not named(study, "Reattach to caret"), "restored")
        command(frame, REVISION)
        until(lambda: shown(get_item(frame, SLIP)), "covered")
        shot(f"3-revision-{theme}")
        tap(focus(app), VK_SPACE)
        shot(f"4-revealed-{theme}")
        size(frame, 480, 620)
        shot(f"5-revision-narrow-{theme}")
        press(focus(app), VK_ESCAPE)
        size(frame, 1320, 820)
        command(frame, REVIEW)
        review = page(frame)
        shot(f"6-review-{theme}")
        send(get_item(review, REVEAL), BM_CLICK, 0, 0)
        shot(f"7-answer-{theme}")
        size(frame, 420, 420)
        shot(f"8-answer-small-{theme}")
        command(frame, REVIEW)
        until(lambda: not shown(review), "closed")
    h.close(app, frame)
    results["screens"] = shots


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["journey"]
    results = {}
    for name in runs:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            {"journey": journey, "failures": failures, "covers": covers, "session": session, "screens": screens}[name](h, results)
    (evidence / f"ui-study-{'-'.join(runs)}.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U5 study checks passed.")


if __name__ == "__main__":
    main()
