"""U3 journey (chrome=new): the format toolbar, paper styles, format as you type, the slash menu,
the selection bubble, code block chips, margin chips, quiet saving and hiding the toolbar while
typing. Synthetic data. Usage: ui_editor.py Paperly.exe evidence-dir [journey|benchmark|screens]

The journey runs on a private window station with its own clipboard, so the copy checks own it.
The benchmark runs on a private desktop of the interactive station, where WM_PAINT arrives."""

import ctypes as C
from ctypes import wintypes as W
from contextlib import closing
import csv
import json
import math
import sqlite3
import sys
import time
from pathlib import Path

from capture import (EDITOR, STATUS, WM_CHAR, WM_KEYDOWN, Harness, bind, find_window, get_item, logical, move_window,
                     post, report_latency, send, state, text, until, user, window)
from library_ui import focus
from ui_chrome import (VK_ESCAPE, VK_LEFT, VK_RETURN, VK_RIGHT, accessible, command, marks, modern, modifiers,
                       seed_study, window_rect)

find_child = bind(user, "FindWindowExW", window, window, window, W.LPCWSTR, W.LPCWSTR)
dpi_for = bind(user, "GetDpiForWindow", W.UINT, window)
window_long = bind(user, "GetWindowLongW", C.c_long, window, C.c_int)
client_rect = bind(user, "GetClientRect", W.BOOL, window, C.POINTER(W.RECT))


def window_visible(control):
    """The window's own WS_VISIBLE bit: on this private window station nothing is on screen, so
    IsWindowVisible reports every window hidden."""
    return bool(control) and bool(window_long(control, -16) & 0x10000000)

TB_ISBUTTONENABLED, TB_ISBUTTONCHECKED, TB_ISBUTTONHIDDEN, TB_BUTTONCOUNT = 0x409, 0x40A, 0x40C, 0x418
EM_SETSEL, EM_GETSEL, BM_CLICK = 0xB1, 0xB0, 0xF5
WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_SYSKEYDOWN, WM_SYSKEYUP = 0x201, 0x202, 0x200, 0x104, 0x105
WM_IME_STARTCOMPOSITION, WM_IME_ENDCOMPOSITION, EM_REPLACESEL = 0x10D, 0x10E, 0xC2
VK_MENU, VK_OEM_PERIOD, VK_BACK = 0x12, 0xBE, 0x08
ROLE_SYSTEM_TOOLBAR, ROLE_SYSTEM_CHECKBUTTON = 0x16, 0x2C

# Command identifiers (src/win/commands.h).
SAVE, QUICK, DONE, UNDO, REDO, LEAVE, MORE = 200, 201, 202, 213, 214, 242, 245
PARAGRAPH, LIST, QUOTE, CODE = 250, 254, 255, 256
ITALIC, BOLD, HIGHLIGHT = 280, 281, 282
TOOLBAR, HIDE_TOOLBAR, AUTOFORMAT, PAPER = 300, 301, 302, 303
BUBBLE, COPY_MARKDOWN, COPY_CODE, DATE, OVERFLOW = 310, 311, 312, 313, 314
NEW_PAGE, RIBBON, QUESTION = 410, 422, 423
FORMAT_TOOLBAR, CODE_CHIP, FIRST_MARKER = 1, 800, 600
typing_pause = 1.5


def toolbar_window(frame):
    return find_child(frame, None, "Paperly.FormatBar", None)


def toolbar(frame):
    bar = until(lambda: toolbar_window(frame), "format toolbar")
    return bar, until(lambda: get_item(bar, FORMAT_TOOLBAR), "toolbar control")


def is_checked(control, command_id):
    return send(control, TB_ISBUTTONCHECKED, command_id, 0) != 0


def is_hidden(control, command_id):
    return send(control, TB_ISBUTTONHIDDEN, command_id, 0) != 0


def style_name(control):
    return accessible(control, 1)[0]


def type_text(editor, value):
    for character in value:
        if character == "\n":
            post(editor, WM_KEYDOWN, VK_RETURN, 1)
        else:
            post(editor, WM_CHAR, ord(character), 1)


def typed(editor, expected, info):
    return until(lambda: logical(text(editor)) == expected, f"{info}: {expected!r} (have {logical(text(editor))!r})")


def converted(h):
    return len(marks(h, "Autoformat"))


def caret(editor):
    value = send(editor, EM_GETSEL, 0, 0)
    return value & 0xFFFF, (value >> 16) & 0xFFFF


def acknowledged(h):
    return len(marks(h, "SaveAcknowledged"))


def save(h, frame):
    before = acknowledged(h)
    command(frame, SAVE)
    until(lambda: acknowledged(h) > before or "Saved" == text(get_item(frame, STATUS)), "save acknowledged", 10)
    time.sleep(0.05)


def blocks(h):
    with closing(sqlite3.connect(h.database)) as db:
        note = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]
        return db.execute("SELECT kind,text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key", (note,)).fetchall()


def spans(h):
    with closing(sqlite3.connect(h.database)) as db:
        note = db.execute("SELECT id FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]
        return db.execute("""SELECT b.text_utf8, s.from_u16, s.to_u16, s.kind FROM spans s JOIN blocks b ON b.id=s.block_id
                             WHERE b.note_id=? ORDER BY b.sort_key, s.from_u16""", (note,)).fetchall()


def appearance(h):
    with closing(sqlite3.connect(h.database)) as db:
        return db.execute("SELECT appearance FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]


def popup(name):
    found = find_window(name, None)
    return found if found and window_visible(found) else None


def scale(frame):
    return dpi_for(frame) / 96


def new_note(h, app, frame):
    editor = get_item(frame, EDITOR)
    command(frame, NEW_PAGE)
    until(lambda: text(editor) == "" and focus(app) == editor, "empty new note")
    return editor


def end_paragraph(frame, editor, value):
    """Enter, then a plain paragraph: a new line inherits the previous paragraph's role."""
    type_text(editor, "\n")
    typed(editor, value + "\n", "new line")
    command(frame, PARAGRAPH)


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    s = scale(frame)

    # 1. The toolbar arrives after the first paint, as a named toolbar of named buttons, and
    #    replaces the Format button. Margin questions and ribbons are 28 DIP owner-drawn chips.
    bar, tools = toolbar(frame)
    until(lambda: window_visible(bar), "toolbar visible")
    assert send(tools, TB_BUTTONCOUNT, 0, 0) == 19, send(tools, TB_BUTTONCOUNT, 0, 0)
    name, role = accessible(tools)
    assert name == "Formatting" and role == ROLE_SYSTEM_TOOLBAR, (name, role)
    bold_name, bold_role = accessible(tools, 3)
    # Bold, Italic, Highlight, List, Quote and Code are toggles: Narrator reads them as check buttons.
    assert bold_name == "Bold" and bold_role == ROLE_SYSTEM_CHECKBUTTON, (bold_name, bold_role)
    assert not window_visible(get_item(frame, MORE)), "Format button gives way to the toolbar"
    assert marks(h, "ToolbarCreated"), "ToolbarCreated mark"

    def margin_chips():
        found = []
        for i in range(16):
            chip = get_item(frame, FIRST_MARKER + i)
            if chip and window_visible(chip):
                rect = window_rect_of(chip)
                found.append((accessible(chip)[0], window_long(chip, -16) & 0xF, rect.right - rect.left))
        return found

    chips = until(margin_chips, "margin chips")
    assert chips and all(kind == 0xB and abs(width - 28 * s) <= 1 for _, kind, width in chips), chips
    assert any(n.startswith("Ribbon") or n.startswith("Question") for n, _, _ in chips), chips
    results["toolbar"] = f"'{name}' toolbar, 19 buttons, '{bold_name}' button; Format button hidden"
    results["margin chips"] = [n for n, _, _ in chips]

    # 2. Block shortcuts: "# " makes a heading; one Ctrl+Z restores the characters; redo reapplies.
    editor = new_note(h, app, frame)
    before = converted(h)
    type_text(editor, "# ")
    until(lambda: converted(h) > before, "heading shortcut")
    typed(editor, "", "heading shortcut")
    until(lambda: style_name(tools) == "Paragraph style, Heading 1", "toolbar shows Heading 1")
    command(frame, UNDO)
    typed(editor, "# ", "undo restores the characters")
    until(lambda: style_name(tools) == "Paragraph style, Paragraph", "toolbar shows Paragraph after undo")
    assert caret(editor) == (2, 2), caret(editor)
    command(frame, REDO)
    typed(editor, "", "redo reapplies")
    until(lambda: style_name(tools) == "Paragraph style, Heading 1", "Heading 1 after redo")
    type_text(editor, "Java notes")
    typed(editor, "Java notes", "typing in the heading")
    expected = "Java notes"
    for prefix, kind, toggle in (("## ", "heading2", None), ("- ", "list", LIST), ("> ", "quote", QUOTE)):
        end_paragraph(frame, editor, expected)
        type_text(editor, prefix + kind)
        expected += "\n" + kind
        typed(editor, expected, f"'{prefix}' shortcut")
        if toggle:
            until(lambda: is_checked(tools, toggle), f"{kind} button on")
    save(h, frame)
    kinds = [k for k, _ in blocks(h)]
    assert kinds == ["heading1", "heading2", "list", "quote"], kinds

    # 3. Inline shortcuts, with the toolbar following the selection.
    end_paragraph(frame, editor, expected)
    type_text(editor, "A **bold** _soft_ ==key== x_y_z")
    expected += "\nA bold soft key x_y_z"
    typed(editor, expected, "inline shortcuts")
    start = len(expected) - len("bold soft key x_y_z")
    send(editor, EM_SETSEL, start, start + 4)
    until(lambda: is_checked(tools, BOLD) and not is_checked(tools, ITALIC), "Bold shows on for bold text")
    send(editor, EM_SETSEL, start + 5, start + 9)
    until(lambda: is_checked(tools, ITALIC) and not is_checked(tools, BOLD), "Italic shows on")
    send(editor, EM_SETSEL, len(expected), len(expected))
    command(frame, UNDO)  # " x_y_z" typing
    command(frame, UNDO)  # ==key==
    typed(editor, expected[:-len(" key x_y_z")] + " ==key==", "one undo restores ==key==")
    command(frame, REDO)
    command(frame, REDO)
    typed(editor, expected, "redo reapplies the highlight")
    save(h, frame)
    found = [(t[a:b], kind) for t, a, b, kind in spans(h)]
    assert ("bold", 1) in found and ("soft", 0) in found and ("key", 2) in found, found
    results["shortcuts"] = "# ## - > headings, lists and quotes; **bold**, _italic_, ==highlight==; snake_case stays"

    # 4. ``` then Enter makes a code block; nothing converts inside it; the chip copies it.
    end_paragraph(frame, editor, expected)
    type_text(editor, "```python\n")
    expected += "\n"
    typed(editor, expected, "fence becomes a code paragraph")
    until(lambda: is_checked(tools, CODE), "Code button on")
    type_text(editor, "print('hi') # **x** /")
    expected += "print('hi') # **x** /"
    typed(editor, expected, "code stays literal")
    time.sleep(0.1)
    assert not popup("Paperly.Slash"), "no slash menu inside code"
    chip = until(lambda: get_item(frame, CODE_CHIP) if get_item(frame, CODE_CHIP) and
                 window_visible(get_item(frame, CODE_CHIP)) else None, "code chip")
    chip_name = accessible(chip)[0]
    assert chip_name == "Copy Python code", chip_name
    h.clipboard("before")
    send(chip, BM_CLICK, 0, 0)
    until(lambda: h.clipboard() == "print('hi') # **x** /", "code copied")
    until(lambda: focus(app) == editor, "focus back on the page after Copy")
    h.clipboard("before")
    command(frame, COPY_CODE)
    until(lambda: h.clipboard() == "print('hi') # **x** /", "Copy code block command")
    send(editor, EM_SETSEL, len(expected) - 5, len(expected) - 2)
    post(editor, WM_LBUTTONUP, 0, 0)
    time.sleep(0.15)
    assert not popup("Paperly.Bubble"), "no bubble inside code"
    send(editor, EM_SETSEL, len(expected), len(expected))
    results["code"] = f"``` + Enter converts, code stays literal, '{chip_name}' chip and command copy it"

    # 5. Slash menu: opens at the start of a paragraph, filters, applies, undoes, and Esc keeps a /.
    end_paragraph(frame, editor, expected)
    type_text(editor, "/")
    menu = until(lambda: popup("Paperly.Slash"), "slash menu")
    assert focus(app) == editor, "slash menu never takes focus"
    assert text(menu).startswith("Heading 1 (1 of"), text(menu)
    type_text(editor, "h2")
    until(lambda: text(menu) == "Heading 2 (1 of 1)", f"filtered to Heading 2: {text(menu)}")
    post(editor, WM_KEYDOWN, VK_RETURN, 1)
    typed(editor, expected + "\n", "slash removes /h2")
    until(lambda: style_name(tools) == "Paragraph style, Heading 2" and not popup("Paperly.Slash"), "slash applied")
    command(frame, UNDO)
    typed(editor, expected + "\n/h2", "undo restores /h2")
    command(frame, REDO)
    typed(editor, expected + "\n", "redo reapplies the slash command")
    command(frame, PARAGRAPH)
    type_text(editor, "Due /")
    until(lambda: popup("Paperly.Slash"), "slash after a space")
    type_text(editor, "dat")
    until(lambda: text(popup("Paperly.Slash") or menu).startswith("Today's date"), "date row")
    post(editor, WM_KEYDOWN, VK_RETURN, 1)
    until(lambda: logical(text(editor)).startswith(expected + "\nDue ") and "/" not in logical(text(editor))[len(expected):],
          "today's date inserted")
    today = logical(text(editor))[len(expected) + len("\nDue "):]
    assert len(today.split()) == 4 and today.split()[3].isdigit(), today
    expected = logical(text(editor))
    type_text(editor, " /")
    until(lambda: popup("Paperly.Slash"), "slash again")
    post(editor, WM_KEYDOWN, VK_ESCAPE, 1)
    until(lambda: not popup("Paperly.Slash"), "Esc closes the menu")
    expected += " /"
    typed(editor, expected, "Esc leaves a literal /")
    type_text(editor, "x")
    expected += "x"
    typed(editor, expected, "typing after Esc")
    type_text(editor, " /")
    until(lambda: popup("Paperly.Slash"), "slash before moving away")
    post(editor, WM_KEYDOWN, VK_LEFT, 1)
    until(lambda: not popup("Paperly.Slash"), "moving the caret closes the menu")
    expected += " /"
    send(editor, EM_SETSEL, len(expected), len(expected))
    results["slash"] = f"filters to 'Heading 2', applies and undoes in one step, inserts '{today}', Esc keeps /"

    # 6. Selection bubble: a mouse selection shows it without taking focus; its Bold works; Ctrl+.
    #    opens it from the keyboard.
    word = expected.index("Due")
    send(editor, EM_SETSEL, word, word + 3)
    post(editor, WM_LBUTTONUP, 0, 0)
    bubble = until(lambda: popup("Paperly.Bubble"), "bubble after a mouse selection")
    assert focus(app) == editor, "bubble never takes focus"
    strip = get_item(bubble, 1)
    assert accessible(strip)[0] == "Selection actions", accessible(strip)
    x, y = int(15 * s), int(15 * s)
    post(strip, WM_LBUTTONDOWN, 1, (y << 16) | x)
    post(strip, WM_LBUTTONUP, 0, (y << 16) | x)
    until(lambda: is_checked(tools, BOLD), "bubble Bold applies")
    assert focus(app) == editor and caret(editor) == (word, word + 3), (focus(app), caret(editor))
    post(editor, WM_KEYDOWN, VK_ESCAPE, 1)
    until(lambda: not popup("Paperly.Bubble"), "Esc closes the bubble")
    with modifiers(frame, ctrl=True):
        post(editor, WM_KEYDOWN, VK_OEM_PERIOD, 1)
        until(lambda: popup("Paperly.Bubble"), "Ctrl+. opens the bubble", 5)
    post(editor, WM_KEYDOWN, VK_RIGHT, 1)
    post(editor, WM_KEYDOWN, VK_RETURN, 1)
    until(lambda: is_checked(tools, ITALIC), "keyboard bubble: Italic")
    assert focus(app) == editor
    post(editor, WM_KEYDOWN, VK_ESCAPE, 1)
    until(lambda: not popup("Paperly.Bubble"), "Esc closes the keyboard bubble")
    h.clipboard("before")
    send(editor, EM_SETSEL, 0, len("Java notes\nheading2"))
    command(frame, COPY_MARKDOWN)
    until(lambda: h.clipboard() == "# Java notes\r\n## heading2", f"Copy as Markdown: {h.clipboard()!r}")
    send(editor, EM_SETSEL, len(expected), len(expected))
    results["bubble"] = "shows on a mouse selection, keeps focus in the page, Bold by click, Italic by Ctrl+. and Enter"

    # 7. Composition: Hindi Phonetic style input never converts and stays out of autosave.
    end_paragraph(frame, editor, expected)
    save(h, frame)
    saved = "\n".join(t for _, t in blocks(h))
    send(editor, WM_IME_STARTCOMPOSITION, 0, 0)
    provisional = C.create_unicode_buffer("# ")
    send(editor, EM_REPLACESEL, 0, C.addressof(provisional))
    send(editor, WM_CHAR, ord("/"), 1)
    time.sleep(0.1)
    assert not popup("Paperly.Slash"), "no slash menu while composing"
    command(frame, SAVE)
    time.sleep(0.2)
    assert "\n".join(t for _, t in blocks(h)) == saved, "provisional text stays out of autosave"
    composed = C.create_unicode_buffer("\u0939\u093f\u0902\u0926\u0940 ")
    send(editor, EM_SETSEL, len(expected) + 1, len(logical(text(editor))))
    send(editor, EM_REPLACESEL, 0, C.addressof(composed))
    send(editor, WM_IME_ENDCOMPOSITION, 0, 0)
    expected += "\n\u0939\u093f\u0902\u0926\u0940 "
    typed(editor, expected, "composed text")
    type_text(editor, "# ")
    expected += "# "
    typed(editor, expected, "# after composed text stays literal")
    assert style_name(tools) == "Paragraph style, Paragraph"
    results["composition"] = "no autoformat or slash menu while composing; provisional text not saved"

    # 8. Quiet saving: typing keeps "Saved" and never shows "Unsaved changes".
    save(h, frame)
    until(lambda: text(get_item(frame, STATUS)) == "Saved", "saved before the quiet check")
    seen = set()
    for character in "quiet":
        send(editor, WM_CHAR, ord(character), 1)
        seen.add(text(get_item(frame, STATUS)))
        time.sleep(0.03)
    expected += "quiet"
    before = acknowledged(h)
    until(lambda: acknowledged(h) > before, "autosave", 10)
    until(lambda: text(get_item(frame, STATUS)) == "Saved", "footer says Saved")
    assert seen == {"Saved"}, seen
    results["quiet saving"] = sorted(seen)

    # 9. Hide while typing: after 2 s of typing the toolbar fades; Alt brings it back without the
    #    palette, and so does a pointer move.
    time.sleep(typing_pause + 0.2)  # A pause longer than 1.5 s starts the two seconds again.
    start = time.monotonic()
    while window_visible(bar) and time.monotonic() - start < 6:
        send(editor, WM_CHAR, ord("z"), 1)
        expected += "z"
        time.sleep(0.05)
    until(lambda: not window_visible(bar), "toolbar hidden after typing", 2)
    hidden_after = round(time.monotonic() - start, 2)
    assert 1.9 <= hidden_after <= 3.0, hidden_after
    rect = window_rect_of(editor)
    post(editor, WM_SYSKEYDOWN, VK_MENU, 1 << 29)
    post(editor, WM_SYSKEYUP, VK_MENU, (1 << 29) | (3 << 30))
    until(lambda: window_visible(bar), "Alt reveals the toolbar")
    time.sleep(0.2)
    assert not popup("Paperly.Palette"), "the Alt that revealed the toolbar opens no palette"
    while window_visible(bar) and time.monotonic() - start < 15:
        send(editor, WM_CHAR, ord("y"), 1)
        expected += "y"
        time.sleep(0.05)
    until(lambda: not window_visible(bar), "hidden again", 4)
    post(editor, WM_MOUSEMOVE, 0, (40 << 16) | 40)
    until(lambda: window_visible(bar), "a pointer move reveals the toolbar")
    assert window_rect_of(editor).top == rect.top, "the page did not move"
    typed(editor, expected, "typing kept while the toolbar hid")
    results["hide while typing"] = f"hidden after {hidden_after} s of typing; Alt and a pointer move bring it back"

    # 10. Settings switches: format as you type off leaves "# " literal; the toolbar can be turned off.
    command(frame, AUTOFORMAT)
    end_paragraph(frame, editor, expected)
    type_text(editor, "# literal")
    expected += "\n# literal"
    typed(editor, expected, "autoformat off")
    command(frame, AUTOFORMAT)
    command(frame, TOOLBAR)
    until(lambda: not window_visible(bar) and window_visible(get_item(frame, MORE)), "toolbar off, Format back")
    command(frame, TOOLBAR)
    until(lambda: window_visible(bar) and not window_visible(get_item(frame, MORE)), "toolbar on again")

    # 11. Keyboard: F6 reaches the toolbar; arrows and Enter use it; Esc returns to the page.
    for _ in range(6):
        if focus(app) == tools:
            break
        command(frame, LEAVE)
        time.sleep(0.05)
    assert focus(app) == tools, "F6 reaches the toolbar"
    post(tools, WM_KEYDOWN, VK_RIGHT, 1)  # Bold, after the style menu
    post(tools, WM_KEYDOWN, VK_RETURN, 1)
    until(lambda: is_checked(tools, BOLD), "Enter on Bold")
    post(tools, WM_KEYDOWN, VK_ESCAPE, 1)
    until(lambda: focus(app) == editor, "Esc returns to the page")
    command(frame, BOLD)

    # 12. Paper styles write the appearance token; Study widens the margin; Night darkens.
    page_left = window_rect_of(editor).left
    command(frame, PAPER + 2)
    until(lambda: "Aa Study" in accessible(tools, 18)[0], "Paper shows Study")
    assert window_rect_of(editor).left - page_left >= int(55 * s), ("Study has a wide margin",
                                                                       window_rect_of(editor).left - page_left)
    save(h, frame)
    assert appearance(h)[0] == "1" and appearance(h)[2:4] == "10", appearance(h)
    command(frame, PAPER + 3)
    until(lambda: "Aa Night" in accessible(tools, 18)[0], "Paper shows Night")
    command(frame, PAPER)
    until(lambda: "Aa Notebook" in accessible(tools, 18)[0], "Paper shows Notebook")
    save(h, frame)
    assert appearance(h)[0] == "1" and appearance(h)[2:4] == "11", appearance(h)
    results["paper"] = "Study widens the margin, Night and Notebook switch, tokens saved"

    # 13. A narrow window moves low-use buttons into the overflow menu.
    wide = window_rect_of(frame)
    move_window(frame, wide.left, wide.top, int(520 * s), wide.bottom - wide.top, True)
    until(lambda: not is_hidden(tools, OVERFLOW) and is_hidden(tools, 309), "overflow when narrow")
    assert not is_hidden(tools, BOLD) and not is_hidden(tools, 308), "bold and the style menu stay"
    move_window(frame, wide.left, wide.top, wide.right - wide.left, wide.bottom - wide.top, True)
    until(lambda: is_hidden(tools, OVERFLOW), "no overflow when wide")
    results["overflow"] = "alignment moves into the menu at 520 DIP; Bold and the style menu stay"

    # 14. Quick Note keeps its toolbar in the header and drops ribbons and questions.
    command(frame, QUICK)
    until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note")
    until(lambda: is_hidden(tools, RIBBON) and is_hidden(tools, QUESTION), "no ribbons in Quick Note")
    bar_top = window_rect_of(bar).top - window_rect_of(frame).top
    assert bar_top < int(100 * s), bar_top
    command(frame, DONE)
    until(lambda: text(frame) == "Paperly", "back from Quick Note")
    until(lambda: not is_hidden(tools, RIBBON), "ribbons back")

    save(h, frame)
    h.close(app, frame)
    stored = "\n".join(t for _, t in blocks(h))
    assert stored == expected, (stored[-120:], expected[-120:])
    print("Toolbar, shortcuts, code chips, slash menu, bubble, composition, quiet saving, hide while typing, "
          "keyboard, paper, overflow and Quick Note passed.")


def window_rect_of(control):
    rect = W.RECT()
    window_rect(control, C.byref(rect))
    return rect


def benchmark(h, results):
    """Key dispatch and key-to-paint with the toolbar shown and hidden, on a 64 KiB note."""
    modern(h)
    fixture = "Paperly sample!\n" * 4096
    app = h.launch(quick=True)
    frame = h.frame(app)
    state(frame, "New note")
    # No clipboard on the interactive station: the text goes in as one replacement.
    value = C.create_unicode_buffer(fixture.replace("\n", "\r"))
    send(get_item(frame, EDITOR), EM_REPLACESEL, 0, C.addressof(value))
    until(lambda: logical(text(get_item(frame, EDITOR))) == fixture, "64 KiB fixture")
    save(h, frame)
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    bar, _ = toolbar(frame)
    until(lambda: window_visible(bar), "toolbar visible")
    send(editor, EM_SETSEL, len(fixture), len(fixture))
    rows = {}
    with (h.evidence / "typing.csv").open("w", encoding="utf8", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["toolbar", "dispatch_ms", "paint_ms"])
        for shown in (True, False):
            if shown:
                command(frame, HIDE_TOOLBAR)  # Keep it on screen for the whole run.
            else:
                command(frame, HIDE_TOOLBAR)
                while window_visible(bar):
                    send(editor, WM_CHAR, ord("w"), 0)
                    time.sleep(0.04)
                time.sleep(0.3)
            dispatch, paint = [], []
            for i in range(240):
                inputs = len(marks(h, "TypedPaint"))
                start = time.perf_counter()
                send(editor, WM_CHAR, ord("a") + i % 26, 0)
                dispatch.append((time.perf_counter() - start) * 1000)
                until(lambda: len(marks(h, "TypedPaint")) > inputs, "typed paint", 5)
                pair = [int(t) for t, name in marks(h, "Typed") if name in ("TypedInput", "TypedPaint")][-2:]
                paint.append((pair[1] - pair[0]) / 1000 if len(pair) == 2 and pair[1] >= pair[0] else math.nan)
                writer.writerow(["shown" if shown else "hidden", f"{dispatch[-1]:.3f}", f"{paint[-1]:.3f}"])
                time.sleep(0.03)
            assert window_visible(bar) == shown, "toolbar state held during the run"
            label = "shown" if shown else "hidden"
            report_latency(f"Typing dispatch, toolbar {label}", dispatch)
            report_latency(f"Typing input to paint, toolbar {label}", [p for p in paint if p == p])
            ordered = sorted(dispatch)
            painted = sorted(p for p in paint if p == p)
            rows[label] = {"dispatch p95 ms": round(ordered[math.ceil(.95 * len(ordered)) - 1], 2),
                           "paint p95 ms": round(painted[math.ceil(.95 * len(painted)) - 1], 2)}
    h.close(app, frame)
    results["typing"] = rows
    if "release" in str(h.executable).lower():
        for label, row in rows.items():
            assert row["dispatch p95 ms"] <= 32 and row["paint p95 ms"] <= 32, (label, row)


gdi = C.WinDLL("gdi32")
get_dc = bind(user, "GetDC", W.HDC, window)
release_dc = bind(user, "ReleaseDC", C.c_int, window, W.HDC)
print_window = bind(user, "PrintWindow", W.BOOL, window, W.HDC, W.UINT)
create_dc = bind(gdi, "CreateCompatibleDC", W.HDC, W.HDC)
create_section = bind(gdi, "CreateDIBSection", W.HBITMAP, W.HDC, C.c_void_p, W.UINT, C.POINTER(C.c_void_p), W.HANDLE,
                      W.DWORD)
select_object = bind(gdi, "SelectObject", W.HGDIOBJ, W.HDC, W.HGDIOBJ)
delete_object = bind(gdi, "DeleteObject", W.BOOL, W.HGDIOBJ)
delete_dc = bind(gdi, "DeleteDC", W.BOOL, W.HDC)


class BitmapHeader(C.Structure):
    _fields_ = [("size", W.DWORD), ("width", C.c_long), ("height", C.c_long), ("planes", W.WORD), ("bits", W.WORD),
                ("compression", W.DWORD), ("image", W.DWORD), ("x", C.c_long), ("y", C.c_long), ("used", W.DWORD),
                ("important", W.DWORD)]


def grab(control):
    """The whole window as PrintWindow renders it: (screen rect, width, height, BGRA bytes)."""
    rect = window_rect_of(control)
    width, height = rect.right - rect.left, rect.bottom - rect.top
    header = BitmapHeader(C.sizeof(BitmapHeader), width, -height, 1, 32, 0)
    screen = get_dc(None)
    dc = create_dc(screen)
    release_dc(None, screen)
    bits = C.c_void_p()
    bitmap = create_section(dc, C.byref(header), 0, C.byref(bits), None, 0)
    old = select_object(dc, bitmap)
    try:
        assert print_window(control, dc, 2), "PrintWindow"
        return rect, width, height, bytearray(C.string_at(bits, width * height * 4))
    finally:
        select_object(dc, old)
        delete_object(bitmap)
        delete_dc(dc)


def save_png(frame, popups, path):
    """Composites the visible popups over the frame and writes a PNG."""
    rect, width, height, pixels = grab(frame)
    for popup_window in popups:
        if not popup_window or not window_visible(popup_window):
            continue
        place, w, h, data = grab(popup_window)
        for y in range(h):
            ty = place.top - rect.top + y
            if not 0 <= ty < height:
                continue
            x0 = max(0, place.left - rect.left)
            x1 = min(width, place.left - rect.left + w)
            if x1 <= x0:
                continue
            source = (y * w + (x0 - (place.left - rect.left))) * 4
            pixels[(ty * width + x0) * 4:(ty * width + x1) * 4] = data[source:source + (x1 - x0) * 4]
    rgb = bytearray(width * height * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = pixels[2::4], pixels[1::4], pixels[0::4]
    tools = Path(__file__).resolve().parents[1] / "out" / "export-tools" / "python"
    if str(tools) not in sys.path:
        sys.path.append(str(tools))
    import fitz
    fitz.Pixmap(fitz.csRGB, width, height, bytes(rgb), 0).save(str(path))


def screens(h, results):
    """PNG captures of the U3 chrome for review: light and dark, slash menu, bubble, Study and Quick Note."""
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    bar, tools = toolbar(frame)
    until(lambda: window_visible(bar), "toolbar")
    command(frame, HIDE_TOOLBAR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    end = len(logical(text(editor)))
    send(editor, EM_SETSEL, end, end)
    command(frame, PARAGRAPH)
    type_text(editor, "\n## Example\nLists keep **order** and _duplicates_; sets keep ==unique== items.\n- ArrayList\n"
                      "HashMap\n")
    until(lambda: logical(text(editor)).endswith("HashMap\n"), "example typed")
    command(frame, PARAGRAPH)
    type_text(editor, "```java\nList<String> names = new ArrayList<>();\nSystem.out.println(names);")
    until(lambda: logical(text(editor)).endswith("println(names);"), "code typed")
    time.sleep(0.4)
    shots = []
    for theme in ("light", "dark"):
        command(frame, 227 if theme == "light" else 228)
        time.sleep(0.4)
        save_png(frame, [], folder / f"1-page-{theme}.png")
        shots.append(f"1-page-{theme}.png")
        word = logical(text(editor)).index("order")
        send(editor, EM_SETSEL, word, word + 5)
        post(editor, WM_LBUTTONUP, 0, 0)
        bubble = until(lambda: popup("Paperly.Bubble"), "bubble")
        time.sleep(0.3)
        save_png(frame, [bubble], folder / f"2-bubble-{theme}.png")
        shots.append(f"2-bubble-{theme}.png")
        post(editor, WM_KEYDOWN, VK_ESCAPE, 1)
        until(lambda: not popup("Paperly.Bubble"), "bubble closed")
        at = logical(text(editor)).index("\nArrayList") + 1
        line_end = logical(text(editor)).index("\n", at)
        send(editor, EM_SETSEL, line_end, line_end)
        type_text(editor, "\n")
        time.sleep(0.2)
        command(frame, PARAGRAPH)
        type_text(editor, "/")
        menu = until(lambda: popup("Paperly.Slash"), "slash")
        time.sleep(0.3)
        save_png(frame, [menu], folder / f"3-slash-{theme}.png")
        shots.append(f"3-slash-{theme}.png")
        post(editor, WM_KEYDOWN, VK_ESCAPE, 1)
        until(lambda: not popup("Paperly.Slash"), "slash closed")
        command(frame, UNDO)
        command(frame, UNDO)
        time.sleep(0.2)
    command(frame, 227)
    command(frame, PAPER + 2)
    time.sleep(0.4)
    save_png(frame, [], folder / "4-study.png")
    command(frame, PAPER)
    rect = window_rect_of(frame)
    move_window(frame, rect.left, rect.top, int(560 * scale(frame)), rect.bottom - rect.top, True)
    time.sleep(0.5)
    save_png(frame, [], folder / "5-narrow.png")
    move_window(frame, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, True)
    command(frame, QUICK)
    until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note")
    type_text(editor, "# Groceries\n- milk")
    until(lambda: logical(text(editor)).endswith("milk"), "quick typing")
    time.sleep(0.4)
    save_png(frame, [], folder / "6-quick.png")
    shots += ["4-study.png", "5-narrow.png", "6-quick.png"]
    command(frame, DONE)
    until(lambda: text(frame) == "Paperly", "back")
    h.close(app, frame)
    results["screens"] = shots


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["journey"]
    results = {}
    for name in runs:
        # The journey owns a private window station and its clipboard. The benchmark needs real
        # WM_PAINT, which only a desktop on the interactive station receives.
        interactive = name in ("benchmark", "screens")
        with Harness(exe, evidence / name, interactive_station=interactive, clipboard_free=interactive) as h:
            {"journey": journey, "benchmark": benchmark, "screens": screens}[name](h, results)
    (evidence / f"ui-editor-{'-'.join(runs)}.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U3 editor journey passed.")


if __name__ == "__main__":
    main()
