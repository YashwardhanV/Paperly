"""U7 keyboard sheet (chrome=new): Ctrl+/, search, headings the arrows pass, Quick Note's shorter list, and
the Keyboard section in Settings. Synthetic data only.
Usage: ui_keys.py Paperly.exe evidence-dir [journey|screens ...]"""

import json
import sys
import time
from pathlib import Path

from capture import EDITOR, WM_COMMAND, Harness, find_window, get_item, post, send, until
from ui_chrome import VK_DOWN, VK_ESCAPE, VK_RETURN, VK_UP, accessible, command, modern, press, press_held, rows
from ui_editor import save_png
from ui_library import find_child, focus, size
from ui_palette import set_text
from ui_sheets import gone, sheet, shown

KEYBOARD, SETTINGS, FILTER, LIST = 332, 315, 371, 372
SETTINGS_PAGE, SHOW, SECTION = 590, 535, 575
BM_CLICK, VK_OEM_2 = 0xF5, 0xBF
LVM_GETNEXTITEM, LVM_GETTOPINDEX, LVNI_SELECTED = 0x100C, 0x1027, 2


def selected(app, listing):
    at = send(listing, LVM_GETNEXTITEM, 2**64 - 1, LVNI_SELECTED)
    return rows(app, listing)[at]


def journey(h, results):
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    editor = get_item(frame, EDITOR)
    until(lambda: focus(app) == editor, "ready")
    press_held(frame, editor, VK_OEM_2, lambda: find_window("Paperly.Sheet", "Keyboard shortcuts"), "Ctrl+/", ctrl=True)
    panel = sheet("Keyboard shortcuts")
    box, listing = get_item(panel, FILTER), get_item(panel, LIST)
    until(lambda: focus(app) == box, "search has focus")
    assert accessible(listing)[0] == "Keyboard shortcuts"
    every = rows(app, listing)
    assert every[0] == "Notes" and "Find in note, Ctrl+F" in every and "Rename a note or notebook, F2" in every, every
    assert "Keyboard shortcuts, Ctrl+/" in every and "Redo, Ctrl+Y" in every
    # The arrows go from one shortcut to the next, past the headings.
    assert selected(app, listing) == every[1]
    second = every.index("Find and go")
    assert send(listing, LVM_GETTOPINDEX, 0, 0) == 0, "the first heading is in view"
    for _ in range(second - 1):
        press(box, VK_DOWN)
    until(lambda: selected(app, listing) == every[second + 1], "past a heading")
    press(box, VK_UP)
    until(lambda: selected(app, listing) == every[second - 1], "and back")
    set_text(box, "zoom")
    until(lambda: rows(app, listing) == ["View", "Zoom in, Ctrl++", "Zoom out, Ctrl+-", "Reset zoom, Ctrl+0"], rows(app, listing))
    set_text(box, "nothing like this")
    until(lambda: not shown(listing), "no match")
    set_text(box, "")
    until(lambda: shown(listing) and rows(app, listing) == every, "all again")
    press(box, VK_ESCAPE)
    gone(panel, "Esc closes")
    until(lambda: focus(app) == editor, "back to the page")
    # Settings has a section for it; Enter closes the sheet.
    command(frame, SETTINGS)
    page = until(lambda: settings_page(frame), "Settings")
    show = get_item(page, SHOW)
    send(get_item(settings_view(frame), SECTION), BM_CLICK, 0, 0)
    post(show, BM_CLICK, 0, 0)
    panel = sheet("Keyboard shortcuts")
    until(lambda: focus(app) == get_item(panel, FILTER), "search has focus again")
    press(focus(app), VK_RETURN)
    gone(panel, "Enter closes")
    h.close(app, frame)
    # Quick Note lists only what works there.
    app = h.launch(quick=True)
    frame = h.frame(app)
    until(lambda: focus(app) == get_item(frame, EDITOR), "ready")
    post(frame, WM_COMMAND, KEYBOARD, 0)
    panel = sheet("Keyboard shortcuts")
    quick = rows(app, get_item(panel, LIST))
    assert "Done with Quick Note, Ctrl+Enter" in quick and "Open library, Ctrl+O" in quick, quick
    assert not any(r.endswith((", Ctrl+D", ", F2", ", Ctrl+Tab")) for r in quick), quick
    press(focus(app), VK_ESCAPE)
    gone(panel, "closed")
    h.close(app, frame)
    results["journey"] = {"rows": len(every), "quick": len(quick)}


def settings_view(frame):
    return find_child(frame, None, "Paperly.Settings", None)


def settings_page(frame):
    view = settings_view(frame)
    page = get_item(view, SETTINGS_PAGE) if view else None
    return page if page and shown(view) else None


def screens(h, results):
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    for name, theme, width in (("light", 227, 1200), ("dark", 228, 1200), ("narrow", 227, 520)):
        h.library.mkdir(parents=True, exist_ok=True)
        (h.library / "writing.ini").write_text(f"[Editor]\nchrome=new\nwelcomed=1\ntheme={theme}\n", encoding="utf-16")
        app = h.launch()
        frame = h.frame(app)
        until(lambda: focus(app) == get_item(frame, EDITOR), "ready")
        size(frame, width, 820)
        post(frame, WM_COMMAND, KEYBOARD, 0)
        panel = sheet("Keyboard shortcuts")
        time.sleep(0.5)
        save_png(frame, [panel], folder / f"keys-{name}.png")
        press(focus(app), VK_ESCAPE)
        gone(panel, "closed")
        if name == "light":
            command(frame, SETTINGS)
            until(lambda: settings_page(frame), "Settings")
            send(get_item(settings_view(frame), SECTION), BM_CLICK, 0, 0)
            time.sleep(0.4)
            save_png(frame, [], folder / "keys-settings.png")
        h.close(app, frame)
    results["screens"] = "light, dark, narrow, Settings"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    results = {}
    for name in sys.argv[3:] or ["journey", "screens"]:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            {"journey": journey, "screens": screens}[name](h, results)
        print(f"{name}: {results[name]}", flush=True)
    (evidence / "ui-keys.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 keyboard sheet checks passed.")


if __name__ == "__main__":
    main()
