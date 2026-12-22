"""U4 journey (chrome=new): sheets instead of dialogs, and the Settings page. Synthetic data.

- Every sheet and popover can be finished by keyboard alone; Tab stays inside it; Esc and Enter
  return focus to where it was.
- No dialog box opens: only Paperly.Sheet panels, besides the real Save As picker.
- In dark mode every sheet paints a dark panel and dark fields; screens in both themes.
- Settings applies each choice at once, writes it to writing.ini, and keeps it after a restart.

Runs on a desktop of the interactive station, where PrintWindow reads real pixels.
Usage: ui_sheets.py Paperly.exe evidence-dir [journey] [screens]"""

import ctypes as C
from ctypes import wintypes as W
from contextlib import closing
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import (EDITOR, WM_CHAR, WM_COMMAND, WM_KEYDOWN, Harness, bind, checked, find_window, get_item, logical,
                     move_window, post, send, state, text, until, user, window, window_pid)
from library_ui import accept, focus, set_text
from ui_chrome import (DARK_THEME, LIBRARY_NOTES, LIBRARY_SIDEBAR, LIGHT_THEME, VK_DOWN, VK_ESCAPE, VK_RETURN, VK_RIGHT,
                       VK_TAB, command, modern, modifiers, press, rows, seed_study)
from ui_editor import grab, save_png
from ui_foundations import colours

find_child = bind(user, "FindWindowExW", window, window, window, W.LPCWSTR, W.LPCWSTR)
is_child = bind(user, "IsChild", W.BOOL, window, window)
is_window = bind(user, "IsWindow", W.BOOL, window)
get_long = bind(user, "GetWindowLongW", C.c_long, window, C.c_int)
dpi_for = bind(user, "GetDpiForWindow", W.UINT, window)
enum_proc = C.WINFUNCTYPE(W.BOOL, window, W.LPARAM)
enum_windows = bind(user, "EnumWindows", W.BOOL, enum_proc, W.LPARAM)
class_name = bind(user, "GetClassNameW", C.c_int, window, C.POINTER(C.c_wchar), C.c_int)
get_ini = bind(C.WinDLL("kernel32"), "GetPrivateProfileIntW", W.UINT, W.LPCWSTR, W.LPCWSTR, C.c_int, W.LPCWSTR)

WS_VISIBLE = 0x10000000
GWL_STYLE = -16
WM_KEYUP = 0x0101
WM_HOTKEY = 0x0312
BM_CLICK = 0x00F5
VK_SPACE, VK_OEM_COMMA = 0x20, 0xBC
SAVE, EXPORT, EMPTY_TRASH, PERSONAL_FONT, SOURCE = 200, 221, 218, 234, 244
TRASH_NOTE, CREATE_BOOK, REMOVE_BOOK, RENAME_PAGE, MOVE_PAGE = 216, 411, 413, 414, 415
TOGGLE_SIDEBAR, QUESTION = 420, 423
SETTINGS, NOTE_INFO = 315, 316
FIELD, MOVE_FILTER, FONT_FILTER, INFO_SOURCE = 331, 351, 311, 321
SETTINGS_PAGE, SETTINGS_THEME, SETTINGS_PAPER, SETTINGS_AUTOFORMAT = 590, 500, 510, 530
EXPORT_STATUS = 421


def sheet(caption, seconds=10):
    """The open sheet, once it is shown: its controls exist and one has focus."""
    def ready():
        handle = find_window("Paperly.Sheet", caption)
        return handle if shown(handle) else None
    return until(ready, caption, seconds)


def gone(handle, info):
    until(lambda: not is_window(handle), info)


def inside(container, handle):
    return bool(handle) and (handle == container or is_child(container, handle))


def shown(handle):
    return bool(handle) and bool(get_long(handle, GWL_STYLE) & WS_VISIBLE)


def type_text(control, value):
    for ch in value:
        checked(post(control, WM_CHAR, ord(ch), 1))


def tap(control, vk):
    """A key press and release, as a button needs for Space."""
    checked(post(control, WM_KEYDOWN, vk, 1))
    checked(post(control, WM_KEYUP, vk, 0xC0000001))


def dialogs(app):
    """Top-level #32770 windows of Paperly's process: classic dialog boxes and message boxes."""
    found = []

    def visit(handle, _):
        pid = W.DWORD()
        window_pid(handle, C.byref(pid))
        if pid.value == app.pid:
            name = C.create_unicode_buffer(64)
            class_name(handle, name, 64)
            if name.value == "#32770" and shown(handle):
                found.append(text(handle))
        return True

    enum_windows(enum_proc(visit), 0)
    return found


def db(h):
    return closing(sqlite3.connect(f"file:{h.database}?mode=ro", uri=True))


def ini(h, key, fallback=-99):
    return get_ini("Editor", key, fallback, str(h.library / "writing.ini"))


def size(frame, width_dip, height_dip):
    scale = dpi_for(frame) / 96
    move_window(frame, 0, 0, int(width_dip * scale), int(height_dip * scale), True)
    time.sleep(0.2)


def luminance(bgra, offset):
    b, g, r = bgra[offset], bgra[offset + 1], bgra[offset + 2]
    return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255


def panel_tone(panel, field=None):
    """Luminance of the panel's background beside its title, and of a field's inside if one is given."""
    _, width, height, pixels = grab(panel)
    scale = dpi_for(panel) / 96
    x, y = int(8 * scale), int(min(height - 4, 12 * scale))
    tones = {"panel": round(luminance(pixels, (y * width + x) * 4), 3)}
    if field:
        area = W.RECT()
        user.GetWindowRect(W.HWND(field), C.byref(area))
        origin = W.RECT()
        user.GetWindowRect(W.HWND(panel), C.byref(origin))
        fx, fy = area.right - origin.left - int(3 * scale), (area.top + area.bottom) // 2 - origin.top
        tones["field"] = round(luminance(pixels, (fy * width + fx) * 4), 3)
    return tones


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    size(frame, 1320, 820)
    until(lambda: focus(app) == editor, "editor focus")
    library = until(lambda: find_child(frame, None, "Paperly.Library", None), "library view")
    sidebar = get_item(library, LIBRARY_SIDEBAR)
    keyboard = {}

    def question_count():
        command(frame, SAVE)
        state(frame, "Saved")
        with db(h) as con:
            return con.execute("SELECT count(*) FROM anchors WHERE note_id=10 AND question=1").fetchone()[0]

    # 1. Margin question popover: type, Enter adds it; Esc leaves nothing; focus goes back to the page.
    before = question_count()
    post(frame, WM_COMMAND, QUESTION, 0)
    popover = sheet("Margin question")
    field = get_item(popover, FIELD)
    until(lambda: focus(app) == field, "the question field has focus")
    type_text(field, "Why use generics?")
    until(lambda: text(field) == "Why use generics?", "typed")
    press(field, VK_RETURN)
    gone(popover, "Enter adds the question")
    until(lambda: focus(app) == editor, "focus returns to the page after Enter")
    assert question_count() == before + 1, "the question was added"
    post(frame, WM_COMMAND, QUESTION, 0)
    popover = sheet("Margin question")
    type_text(get_item(popover, FIELD), "Never mind")
    press(get_item(popover, FIELD), VK_ESCAPE)
    gone(popover, "Esc closes")
    until(lambda: focus(app) == editor, "focus returns to the page after Esc")
    assert question_count() == before + 1, "Esc adds nothing"
    keyboard["margin question"] = "typed, Enter adds, Esc cancels, focus back to the page"

    # 2. Note info: Tab stays inside; the source field keeps what is typed.
    post(frame, WM_COMMAND, NOTE_INFO, 0)
    info = sheet("Note info")
    source = get_item(info, INFO_SOURCE)
    until(lambda: focus(app) == source, "source field focus")
    seen = []
    for _ in range(6):
        current = focus(app)
        press(current, VK_TAB)
        until(lambda: focus(app) != current, "Tab moves")
        assert inside(info, focus(app)), "Tab stays inside the sheet"
        seen.append(focus(app))
    assert len(set(seen)) >= 3 and source in seen, "Tab cycles through the field and both buttons"
    for _ in range(6):
        if focus(app) == source:
            break
        current = focus(app)
        press(current, VK_TAB)
        until(lambda: focus(app) != current, "Tab moves")
    assert focus(app) == source, "Tab comes back to the source field"
    type_text(source, "https://example.org/collections")
    until(lambda: text(source) == "https://example.org/collections", "source typed")
    press(source, VK_RETURN)
    gone(info, "Enter saves the source")
    until(lambda: focus(app) == editor, "focus returns after Note info")
    post(frame, WM_COMMAND, NOTE_INFO, 0)
    info = sheet("Note info")
    assert text(get_item(info, INFO_SOURCE)) == "https://example.org/collections", "the source was kept"
    assert "Java Notes" in text(get_item(info, 900)), text(get_item(info, 900))
    press(get_item(info, INFO_SOURCE), VK_ESCAPE)
    gone(info, "Esc closes Note info")
    keyboard["note info"] = "Tab stays inside, Enter saves the source, facts read the notebook"

    # 3. Custom font: filter and Enter.
    post(frame, WM_COMMAND, PERSONAL_FONT, 0)
    fonts = sheet("Writing font")
    filter_box = get_item(fonts, FONT_FILTER)
    until(lambda: focus(app) == filter_box, "font filter focus")
    type_text(filter_box, "consolas")
    time.sleep(0.3)
    press(filter_box, VK_RETURN)
    gone(fonts, "Enter chooses the font")
    command(frame, SAVE)
    state(frame, "Saved")
    with db(h) as con:
        look = con.execute("SELECT appearance FROM notes WHERE id=10").fetchone()[0]
    assert look.startswith("3") and look.endswith("Consolas"), look
    keyboard["custom font"] = "filter, Enter, the note takes Consolas"

    # 4. Move popover: filter to Biology, Down, Enter.
    post(frame, WM_COMMAND, MOVE_PAGE, 0)
    move = sheet("Move note")
    filter_box = get_item(move, MOVE_FILTER)
    until(lambda: focus(app) == filter_box, "move filter focus")
    type_text(filter_box, "bio")
    time.sleep(0.3)
    press(filter_box, VK_DOWN)
    press(filter_box, VK_RETURN)
    gone(move, "Enter moves")
    until(lambda: focus(app) == editor, "focus returns after moving")

    def notebook_of(note):
        with db(h) as con:
            return con.execute("SELECT notebook_id FROM notes WHERE id=?", (note,)).fetchone()[0]

    until(lambda: notebook_of(10) == 3, "the note moved to Biology")
    keyboard["move"] = "filter, arrows, Enter, the note is in Biology"

    # 5. Confirm sheet: Move to Trash, then Empty Trash by Tab and Enter.
    command(frame, TRASH_NOTE)
    until(lambda: logical(text(editor)) and not logical(text(editor)).startswith("Collections"), "trashed note leaves")
    post(frame, WM_COMMAND, EMPTY_TRASH, 0)
    confirm = sheet("Empty Trash")
    cancel = get_item(confirm, 2)
    until(lambda: focus(app) == cancel, "Cancel has focus: Empty Trash cannot be undone")
    press(cancel, VK_TAB)
    until(lambda: focus(app) == get_item(confirm, 6), "Tab reaches Empty Trash")
    press(get_item(confirm, 6), VK_RETURN)
    gone(confirm, "Enter empties Trash")

    def trashed():
        with db(h) as con:
            return con.execute("SELECT count(*) FROM notes WHERE deleted_utc IS NOT NULL").fetchone()[0]

    until(lambda: trashed() == 0, "Trash emptied")
    keyboard["confirm"] = "Cancel is first, Tab then Enter empties Trash"

    # 6. Popover rename when the list is hidden, and the prompt sheet for a new notebook.
    command(frame, TOGGLE_SIDEBAR)
    until(lambda: not shown(library), "library hidden")
    until(lambda: focus(app) == editor, "page focus")
    post(frame, WM_COMMAND, RENAME_PAGE, 0)
    rename = sheet("Rename note")
    field = get_item(rename, FIELD)
    set_text(field, "Renamed from the title")
    press(field, VK_RETURN)
    gone(rename, "Enter renames")
    until(lambda: text(get_item(frame, 102)) == "Renamed from the title", "title updated")
    post(frame, WM_COMMAND, CREATE_BOOK, 0)
    named = sheet("New notebook")
    press(get_item(named, FIELD), VK_RETURN)
    time.sleep(0.3)
    assert is_window(named), "an empty notebook name is refused"
    type_text(get_item(named, FIELD), "Physics")
    until(lambda: text(get_item(named, FIELD)) == "Physics", "name typed")
    press(get_item(named, FIELD), VK_RETURN)
    gone(named, "Enter creates the notebook")
    command(frame, TOGGLE_SIDEBAR)
    until(lambda: shown(library), "library back")
    until(lambda: any(v.startswith("Physics, notebook") for v in rows(app, sidebar)), "Physics in the sidebar")
    keyboard["prompts"] = "rename popover below the title, empty names refused, New notebook sheet"

    # 7. Export sheet by keyboard: Enter is Save, which opens the real Save As picker; Esc closes.
    post(frame, WM_COMMAND, EXPORT, 0)
    export = sheet("Export", 15)
    until(lambda: any(k in text(get_item(export, EXPORT_STATUS)) for k in ("PDF preview", "UTF-8", "Approximate")),
          "export preview", 30)
    press(focus(app), VK_RETURN)
    picker = until(lambda: find_window("#32770", "Save As"), "the real Save As picker", 10)
    checked(post(picker, WM_COMMAND, 2, 0))
    gone(picker, "picker closes")
    assert is_window(export), "cancelling Save As keeps the sheet"
    until(lambda: inside(export, focus(app)), "focus back in the sheet")
    press(focus(app), VK_ESCAPE)
    gone(export, "Esc closes Export")
    keyboard["export"] = "Enter opens Save As, cancel returns to the sheet, Esc closes"
    assert not dialogs(app), f"dialog boxes: {dialogs(app)}"
    results["keyboard"] = keyboard

    # 8. Settings by keyboard: Ctrl+, opens it, arrows choose the theme, Space flips a switch, Esc closes.
    with modifiers(frame, ctrl=True):
        press(focus(app), VK_OEM_COMMA)
        view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings view")
        until(lambda: shown(view), "Settings shown")
    page = get_item(view, SETTINGS_PAGE)
    until(lambda: inside(view, focus(app)), "focus in Settings")
    assert not shown(editor), "Settings takes the page's place"
    press(focus(app), VK_RIGHT)
    until(lambda: focus(app) == get_item(page, SETTINGS_THEME + 1), "Right moves to Light")
    press(focus(app), VK_RIGHT)
    until(lambda: ini(h, "theme") == DARK_THEME, "Dark is written at once")
    assert colours(frame, "new")[0] == 0x1B1C1A, "the window turned dark"
    for _ in range(30):
        if focus(app) == get_item(page, SETTINGS_AUTOFORMAT):
            break
        current = focus(app)
        press(current, VK_TAB)
        until(lambda: focus(app) != current, "Tab moves in Settings")
    assert focus(app) == get_item(page, SETTINGS_AUTOFORMAT), "Tab reaches Format as you type"
    tap(focus(app), VK_SPACE)
    until(lambda: ini(h, "autoformat") == 0, "Format as you type is written off at once")
    checked(post(get_item(page, SETTINGS_PAPER + 1), BM_CLICK, 0, 0))
    until(lambda: ini(h, "newPaper") == 1, "Clean paper for new notebooks")
    press(focus(app), VK_ESCAPE)
    until(lambda: not shown(view) and focus(app) == editor and shown(editor), "Esc returns to the page")
    post(frame, WM_COMMAND, CREATE_BOOK, 0)
    field = until(lambda: get_item(sidebar, 3), "inline notebook name")
    set_text(field, "Chemistry")
    press(field, VK_RETURN)
    until(lambda: any(v.startswith("Chemistry, notebook") for v in rows(app, sidebar)), "Chemistry created")
    with db(h) as con:
        look = con.execute("SELECT appearance FROM notebooks WHERE title='Chemistry'").fetchone()[0]
    assert look == "0000", f"a new notebook takes Clean paper: {look}"
    h.close(app, frame)

    # 9. After a restart the choices stay.
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    assert colours(frame, "new")[0] == 0x1B1C1A, "dark after a restart"
    assert ini(h, "autoformat") == 0 and ini(h, "newPaper") == 1, "Settings kept in writing.ini"
    post(frame, WM_COMMAND, SETTINGS, 0)
    view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings view")
    until(lambda: shown(view), "Settings shown again")
    post(frame, WM_COMMAND, SETTINGS, 0)
    until(lambda: not shown(view), "the command closes Settings too")

    # 10. Quick Note does not wait for a sheet or Settings: the hotkey cancels them.
    editor = get_item(frame, EDITOR)
    for number, caption in ((NOTE_INFO, "Note info"), (SETTINGS, None)):
        post(frame, WM_COMMAND, number, 0)
        panel = sheet(caption) if caption else until(lambda: shown(view) and view, "Settings shown")
        checked(post(frame, WM_HOTKEY, 1, 0))
        until(lambda: text(frame) == "Quick Note - Paperly", "Quick Note opens")
        until(lambda: not is_window(panel) if caption else not shown(panel), "the sheet or Settings is gone")
        until(lambda: focus(app) == editor and shown(editor), "Quick Note takes typing")
        command(frame, 202)
        until(lambda: text(frame) == "Paperly", "back to the note")
    results["quick note"] = "the hotkey cancels an open sheet and closes Settings"
    h.close(app, frame)
    results["settings"] = "Ctrl+, arrows, Tab, Space, Esc; theme, Format as you type and new notebook paper kept"
    print("Keyboard-only sheets and popovers, focus return, no dialog boxes, Settings and restart passed.", flush=True)


def screens(h, results):
    """Every sheet in light and dark: the panel and its fields must follow the theme."""
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    size(frame, 1320, 820)
    library = until(lambda: find_child(frame, None, "Paperly.Library", None), "library view")
    sidebar = get_item(library, LIBRARY_SIDEBAR)
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    tones = {}
    shots = []
    openers = [
        ("empty-trash", EMPTY_TRASH, "Empty Trash", None),
        ("question", QUESTION, "Margin question", FIELD),
        ("move", MOVE_PAGE, "Move note", MOVE_FILTER),
        ("font", PERSONAL_FONT, "Writing font", FONT_FILTER),
        ("info", NOTE_INFO, "Note info", INFO_SOURCE),
        ("remove-notebook", REMOVE_BOOK, "Remove notebook", None),
        ("export", EXPORT, "Export", 406),
    ]
    for theme, number in (("dark", DARK_THEME), ("light", LIGHT_THEME)):
        command(frame, number)
        time.sleep(0.4)
        if theme == "dark":
            # Remove notebook needs one chosen.
            command(frame, 203)
            until(lambda: focus(app) == get_item(library, LIBRARY_NOTES), "list focus")
            press(get_item(library, LIBRARY_NOTES), 37)
            until(lambda: focus(app) == sidebar, "sidebar focus")
            for _ in range(8):
                current = send(sidebar, 0x100C, -1, 2)
                if current >= 0 and rows(app, sidebar)[current].startswith("Biology,"):
                    break
                press(sidebar, VK_DOWN)
                until(lambda: send(sidebar, 0x100C, -1, 2) != current, "sidebar moves")
            press(sidebar, VK_RIGHT)
        for name, number2, caption, field_id in openers:
            post(frame, WM_COMMAND, number2, 0)
            panel = sheet(caption, 15)
            if name == "export":
                until(lambda: any(k in text(get_item(panel, EXPORT_STATUS)) for k in ("PDF preview", "UTF-8", "Approximate")),
                      "export preview", 30)
            time.sleep(0.5)
            tone = panel_tone(panel, get_item(panel, field_id) if field_id else None)
            tones[f"{name}-{theme}"] = tone
            dark = theme == "dark"
            for part, value in tone.items():
                assert (value < 0.25) if dark else (value > 0.75), f"{name} {part} in {theme}: luminance {value}"
            assert not dialogs(app), f"{name}: dialog boxes {dialogs(app)}"
            save_png(frame, [panel], folder / f"{name}-{theme}.png")
            shots.append(f"{name}-{theme}.png")
            checked(post(panel, WM_COMMAND, 2, 0))
            gone(panel, f"{name} closes")
        post(frame, WM_COMMAND, SETTINGS, 0)
        view = until(lambda: find_child(frame, None, "Paperly.Settings", None), "Settings view")
        until(lambda: shown(view), "Settings shown")
        time.sleep(0.5)
        save_png(frame, [], folder / f"settings-{theme}.png")
        shots.append(f"settings-{theme}.png")
        post(frame, WM_COMMAND, SETTINGS, 0)
        until(lambda: not shown(view), "Settings closed")
        command(frame, CREATE_BOOK)
        field = until(lambda: get_item(sidebar, 3), "inline notebook name")
        time.sleep(0.3)
        save_png(frame, [], folder / f"new-notebook-{theme}.png")
        shots.append(f"new-notebook-{theme}.png")
        press(field, VK_ESCAPE)
        until(lambda: not get_item(sidebar, 3), "inline field closed")
    h.close(app, frame)
    results["tones"] = tones
    results["screens"] = shots
    print(f"{len(shots)} screens; every sheet's panel and fields follow light and dark.", flush=True)


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["journey"]
    results = {}
    for name in runs:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            {"journey": journey, "screens": screens}[name](h, results)
    (evidence / f"ui-sheets-{'-'.join(runs)}.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U4 sheets journey passed.")


if __name__ == "__main__":
    main()
