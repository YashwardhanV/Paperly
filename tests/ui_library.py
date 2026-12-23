"""U2 journey (chrome=new): sidebar, note list, row actions, Trash, responsive widths, and the
10,000-note switch and scroll benchmark. Synthetic data.
Usage: ui_library.py Paperly.exe evidence-dir [journey|benchmark]"""

import ctypes as C
from ctypes import wintypes as W
import csv
import json
import math
import re
import sys
import time
from pathlib import Path

from capture import (EDITOR, WM_COMMAND, Harness, Memory, bind, checked, find_window, get_item, logical, memory_info,
                     move_window, post, report_latency, send, state, text, until, user, window)
from library_ui import accept, focus, seed as seed_benchmark, set_text
from ui_chrome import (INBOX, LIBRARY_NOTES, LIBRARY_SIDEBAR, ROW_MOVE, VK_DELETE, VK_DOWN, VK_END, VK_ESCAPE,
                       VK_F2, VK_HOME, VK_LEFT, VK_RETURN, VK_RIGHT, VK_UP, command, count, modern, press,
                       marks, press_held, row_text, rows, seed_study, selected, window_rect, window_visible)

find_child = bind(user, "FindWindowExW", window, window, window, W.LPCWSTR, W.LPCWSTR)
dpi_for = bind(user, "GetDpiForWindow", W.UINT, window)
WM_CHAR = 0x0102
WM_NULL = 0x0000
INLINE_FIELD = 3
CREATE_BOOK, RENAME_BOOK, REMOVE_BOOK = 411, 412, 413
ROW = re.compile(r"^Collections Framework, Java Notes, today \d{1,2}:\d{2}( ?[AP]M)?, 1 ribbon, 2 questions(, open)?$")


def parts(frame):
    library = until(lambda: find_child(frame, None, "Paperly.Library", None), "library view")
    return library, get_item(library, LIBRARY_SIDEBAR), get_item(library, LIBRARY_NOTES)


def size(frame, width_dip, height_dip):
    scale = dpi_for(frame) / 96
    move_window(frame, 0, 0, int(width_dip * scale), int(height_dip * scale), True)
    time.sleep(0.15)


def width_dip(frame, control):
    area = W.RECT()
    window_rect(control, C.byref(area))
    return (area.right - area.left) * 96 / dpi_for(frame)


def focused(control):
    return send(control, 0x100C, -1, 1)  # LVM_GETNEXTITEM, LVNI_FOCUSED


def choose_place(app, sidebar, name):
    """Arrow through the sidebar until the keyboard is on the named place. A refresh can move the
    selection from Today or New notebook back to the current place, but never the focus."""
    press(sidebar, VK_HOME)
    # Wait for Home to land, or a Down posted next can return the selection to where it started.
    until(lambda: focused(sidebar) == 0, "sidebar home")
    for _ in range(12):
        current = focused(sidebar)
        if current >= 0 and row_text(app, sidebar, current).startswith(name + ","):
            return
        press(sidebar, VK_DOWN)
        until(lambda: focused(sidebar) != current, "sidebar moves")
    raise AssertionError(f"{name} not in the sidebar: {rows(app, sidebar)}")


def titles(app, notes):
    return [value.split(",")[0] for value in rows(app, notes)]


def select_title(app, notes, title):
    for _ in range(12):
        current = selected(notes)
        if current >= 0 and row_text(app, notes, current).startswith(title + ","):
            return current
        press(notes, VK_DOWN if current < 0 or current < titles(app, notes).index(title) else VK_UP)
        until(lambda: selected(notes) != current, "list moves")
    raise AssertionError(f"{title} not selectable: {titles(app, notes)}")


def inline_value(container, value):
    """U4: F2 opens a name field over the row; Enter keeps the text."""
    field = until(lambda: get_item(container, INLINE_FIELD), "inline name field")
    set_text(field, value)
    press(field, VK_RETURN)
    until(lambda: not get_item(container, INLINE_FIELD), "inline field closes")


def sheet(caption):
    # The panel exists before its controls: wait until it is shown.
    def ready():
        handle = find_window("Paperly.Sheet", caption)
        return handle if handle and window_visible(handle) else None
    return until(ready, caption)


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    size(frame, 1320, 820)
    library, sidebar, notes = parts(frame)
    assert abs(width_dip(frame, library) - 532) <= 2, width_dip(frame, library)

    # Reach: Ctrl+O focuses the list, Left the sidebar; arrows pick a notebook, Right returns.
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    press(notes, VK_LEFT)
    until(lambda: focus(app) == sidebar, "sidebar focus")
    sides = rows(app, sidebar)
    assert any(value.startswith("Java Notes, notebook, 3 notes") for value in sides), sides
    choose_place(app, sidebar, "Java Notes")
    press(sidebar, VK_RIGHT)
    until(lambda: focus(app) == notes and titles(app, notes) == ["Collections Framework", "Generics",
                                                                 "Streams and lambdas"], "Java Notes rows")
    row = row_text(app, notes, 0)
    assert ROW.match(row), row
    results["Narrator row"] = row
    results["sidebar"] = sides

    # Open with Enter.
    select_title(app, notes, "Generics")
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith("Generics") and focus(app) == editor, "open Generics")

    # Rename with F2: the open note, then another one.
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    select_title(app, notes, "Generics")
    press(notes, VK_F2)
    inline_value(notes, "Java Generics")
    until(lambda: "Java Generics" in titles(app, notes), "rename open note")
    # The name field gives focus back to its row, so renaming several notes needs no extra keys.
    until(lambda: focus(app) == notes, "focus stays in the list")
    select_title(app, notes, "Streams and lambdas")
    press(notes, VK_F2)
    inline_value(notes, "Streams")
    until(lambda: "Streams" in titles(app, notes), "rename other note")
    assert logical(text(editor)).startswith("Generics"), "the open note keeps its text"

    # Reorder with Ctrl+Shift+Up.
    select_title(app, notes, "Streams")
    press_held(frame, notes, VK_UP, lambda: titles(app, notes).index("Streams") == 1, "reorder up", ctrl=True,
               shift=True)
    assert titles(app, notes) == ["Collections Framework", "Streams", "Java Generics"], titles(app, notes)

    # Move to another notebook (the row menu's Move to…).
    select_title(app, notes, "Streams")
    checked(post(frame, WM_COMMAND, ROW_MOVE, 0))
    accept(sheet("Move note"))
    until(lambda: titles(app, notes) == ["Collections Framework", "Java Generics"], "moved out")

    # Trash with Delete, then Undo from the toast with Ctrl+Z. The Move sheet gave focus back to the list.
    if focus(app) != notes:
        command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    select_title(app, notes, "Collections Framework")
    press(notes, VK_DELETE)
    toast = until(lambda: find_child(frame, None, "Paperly.Toast", None), "toast")
    until(lambda: window_visible(toast) and titles(app, notes) == ["Java Generics"], "trashed with toast")
    until(lambda: focus(app) == notes, "focus stays in the list")
    press_held(frame, notes, ord("Z"), lambda: "Collections Framework" in titles(app, notes), "undo", ctrl=True)
    until(lambda: not window_visible(toast), "toast hides after undo")

    # Trash place: Delete, then restore with Enter, then Delete forever.
    select_title(app, notes, "Collections Framework")
    press(notes, VK_DELETE)
    until(lambda: titles(app, notes) == ["Java Generics"], "trashed again")
    press(notes, VK_LEFT)
    until(lambda: focus(app) == sidebar, "sidebar")
    choose_place(app, sidebar, "Trash")
    press(sidebar, VK_RIGHT)
    until(lambda: titles(app, notes) == ["Collections Framework"], "Trash lists the note")
    select_title(app, notes, "Collections Framework")
    press(notes, VK_RETURN)
    until(lambda: logical(text(editor)).startswith("Collections Framework"), "restore opens the note")
    command(frame, INBOX)
    # Since U7 an empty place has a button, and the keyboard goes to it.
    until(lambda: count(notes) == 0 and text(focus(app)) == "Open Inbox", "Trash empty after restore")
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Biology")
    press(sidebar, VK_RIGHT)
    until(lambda: titles(app, notes) == ["Cell structure", "Photosynthesis"], "Biology rows")
    select_title(app, notes, "Cell structure")
    press(notes, VK_DELETE)
    until(lambda: titles(app, notes) == ["Photosynthesis"], "trash Cell structure")
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Trash")
    press(sidebar, VK_RIGHT)
    until(lambda: titles(app, notes) == ["Cell structure"], "in Trash")
    select_title(app, notes, "Cell structure")
    press(notes, VK_DELETE)
    accept(sheet("Delete forever"), 6)
    until(lambda: count(notes) == 0, "deleted forever")
    results["row actions"] = "open, rename (open and other note), reorder, move, trash, undo, restore, delete forever"

    # U4: a new notebook row in the sidebar, rename it there, then remove it with a sheet.
    checked(post(frame, WM_COMMAND, CREATE_BOOK, 0))
    inline_value(sidebar, "Chemistry")
    until(lambda: any(v.startswith("Chemistry, notebook, 0 notes") for v in rows(app, sidebar)), "new notebook row")
    choose_place(app, sidebar, "Chemistry")
    press(sidebar, VK_F2)
    inline_value(sidebar, "Organic chemistry")
    until(lambda: any(v.startswith("Organic chemistry, notebook") for v in rows(app, sidebar)), "notebook renamed inline")
    checked(post(frame, WM_COMMAND, REMOVE_BOOK, 0))
    accept(sheet("Remove notebook"), 6)
    until(lambda: not any(v.startswith("Organic chemistry") for v in rows(app, sidebar)), "notebook removed")
    results["sidebar names"] = "new notebook row, inline rename, Remove notebook sheet"

    # Responsive widths: rail, then drawer opened with Ctrl+O and closed with Esc.
    size(frame, 1000, 760)
    assert abs(width_dip(frame, library) - 356) <= 2, width_dip(frame, library)
    size(frame, 800, 700)
    assert not window_visible(library), "drawer starts closed"
    command(frame, INBOX)
    until(lambda: window_visible(library) and focus(app) == notes, "drawer opens")
    press(notes, VK_ESCAPE)
    until(lambda: not window_visible(library) and focus(app) == editor, "drawer closes")
    results["responsive"] = "full 532 DIP at 1320, rail 356 DIP at 1000, drawer at 800 (Ctrl+O, Esc)"
    h.close(app, frame)

    quick = h.launch(quick=True)
    quick_frame = h.frame(quick)
    state(quick_frame, "New note")
    assert not window_visible(find_child(quick_frame, None, "Paperly.Library", None) or 0), "Quick Note hides it"
    h.close(quick, quick_frame)
    print("Sidebar, keyboard reach, Narrator row, open, rename, reorder, move, trash, undo, restore, "
          "delete forever, responsive widths and Quick Note passed.")


def private_bytes(process):
    counters = Memory()
    counters.size = C.sizeof(counters)
    memory_info(process.process, C.byref(counters), counters.size)
    return counters.private_working, counters.private_commit


def benchmark(h, results):
    seed_benchmark(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    editor = get_item(frame, EDITOR)
    size(frame, 1320, 820)
    library, sidebar, notes = parts(frame)
    command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    press(notes, VK_LEFT)
    choose_place(app, sidebar, "Inbox")
    press(sidebar, VK_RIGHT)
    until(lambda: count(notes) >= 50 and row_text(app, notes, 0).startswith("Entry 00001"), "Inbox rows", 15)
    switches = []
    with (h.evidence / "library-switch.csv").open("w", encoding="utf8", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["switch", "ms"])
        for i in range(31):
            target = i % 2
            if focus(app) != notes:  # Ctrl+O toggles: from the list it returns to the editor.
                command(frame, INBOX)
            until(lambda: focus(app) == notes, "list focus")
            press(notes, VK_HOME if target == 0 else VK_DOWN)
            until(lambda: selected(notes) == target, "row selected")
            start = time.perf_counter()
            press(notes, VK_RETURN)
            until(lambda: logical(text(editor)).startswith(f"Switch{target + 1}") and focus(app) == editor and
                  "Saved" in text(get_item(frame, 103)), "editable 64 KiB note", 15)
            ms = (time.perf_counter() - start) * 1000
            writer.writerow([i, f"{ms:.2f}"])
            if i:
                switches.append(ms)

    # Scroll the list from the top to the bottom of 10,000 notes.
    if focus(app) != notes:
        command(frame, INBOX)
    until(lambda: focus(app) == notes, "list focus")
    resident_before, commit_before = private_bytes(app)
    dispatch, last, stalled = [], count(notes), time.monotonic()
    while count(notes) < 10000 and time.monotonic() - stalled < 10:
        press(notes, VK_END)
        start = time.perf_counter()
        send(frame, WM_NULL, 0, 0)
        dispatch.append((time.perf_counter() - start) * 1000)
        time.sleep(0.01)
        if count(notes) != last:
            last, stalled = count(notes), time.monotonic()
    loaded = count(notes)
    resident_after, commit_after = private_bytes(app)
    # Far rows gave their snippets back; at the top again they are read in again.
    refills = len(marks(h, "LibraryRefill"))
    press(notes, VK_HOME)
    until(lambda: len(marks(h, "LibraryRefill")) > refills and
          marks(h, "LibraryDetailsReady")[-1:] and marks(h, "LibraryDetailsReady")[-1][0] >
          marks(h, "LibraryRefill")[-1][0], "snippets read again at the top", 10)
    results["refills while scrolling"] = refills
    # Typing into the open 64 KiB note with all 10,000 rows loaded.
    typing = []
    for _ in range(60):
        start = time.perf_counter()
        send(editor, WM_CHAR, ord("x"), 1)
        typing.append((time.perf_counter() - start) * 1000)
    h.close(app, frame)
    assert loaded == 10000, f"scrolled to {loaded} rows"
    growth = (commit_after - commit_before) / 2**20
    report_latency("Note switch to editable 64 KiB (Enter on a row)", switches)
    report_latency("Dispatch while scrolling 10,000 rows", dispatch)
    report_latency("WM_CHAR dispatch with 10,000 rows loaded", typing)
    print(f"Private commit {commit_before / 2**20:.2f} -> {commit_after / 2**20:.2f} MiB ({growth:+.2f} MiB); "
          f"private working set at the end {resident_after / 2**20:.2f} MiB.")
    ordered = sorted(switches)
    results["switch p95 ms"] = round(ordered[math.ceil(.95 * len(ordered)) - 1], 2)
    results["scroll dispatch p95 ms"] = round(sorted(dispatch)[math.ceil(.95 * len(dispatch)) - 1], 2)
    results["scroll commit growth MiB"] = round(growth, 2)
    results["typing dispatch p95 ms"] = round(sorted(typing)[math.ceil(.95 * len(typing)) - 1], 2)
    results["private working set MiB"] = round(resident_after / 2**20, 2)
    if "release" in str(h.executable).lower():
        assert results["switch p95 ms"] <= 180, switches
        assert results["scroll dispatch p95 ms"] <= 32, dispatch
        assert results["typing dispatch p95 ms"] <= 32, typing
        assert growth < 5, growth


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["journey"]
    results = {}
    for name in runs:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            {"journey": journey, "benchmark": benchmark}[name](h, results)
    (evidence / f"ui-library-{'-'.join(runs)}.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U2 library journey passed.")


if __name__ == "__main__":
    main()
