"""U7 first run (chrome=new): the welcome sheet over an empty library, its paper, Skip, once only, a library
with notes, Quick Note, and closing the window behind it. Synthetic data only.
Usage: ui_welcome.py Paperly.exe evidence-dir [start|skip|closing|screens ...]"""

from contextlib import closing as closed
import json
import sqlite3
import sys
import time
from pathlib import Path

from capture import EDITOR, WM_CLOSE, Harness, find_window, get_item, post, send, state, text, until
from ui_chrome import VK_ESCAPE, VK_RIGHT, accessible, modern, press, seed_study
from ui_editor import save_png, type_text, window_visible
from ui_library import focus, size

BM_CLICK, IDOK, IDCANCEL, PAPER = 0xF5, 1, 2, 20
ROLE_RADIO = 0x2D


def sheet():
    found = find_window("Paperly.Sheet", None)
    return found if found and window_visible(found) else None


def ini(h):
    return (h.library / "writing.ini").read_text(encoding="utf-16").replace(" ", "").splitlines()


def absent(seconds=1.2):
    """No sheet for this long; the page list has arrived well before."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        assert not sheet(), "no welcome here"
        time.sleep(0.05)


def start(h, results):
    modern(h, welcomed=False)
    app = h.launch()
    frame = h.frame(app)
    panel = until(sheet, "welcome", 10)
    until(lambda: focus(app) == get_item(panel, IDOK), "Start writing has focus")
    assert text(panel) == "Welcome to Paperly"
    said = text(get_item(panel, 10))
    assert "Give it a shortcut in Settings" in said and "Find anything, Ctrl+K" in said and "stays on this PC" in said, said
    first = get_item(panel, PAPER)
    assert accessible(first) == ("Notebook paper", ROLE_RADIO), accessible(first)
    # The arrows choose; Start writing uses it for this page and for Inbox.
    post(first, 0x100, VK_RIGHT, 1)
    until(lambda: focus(app) == get_item(panel, PAPER + 1), "Clean")
    send(get_item(panel, IDOK), BM_CLICK, 0, 0)
    until(lambda: not sheet(), "closed")
    # The first words come at once, while the paper is still being stored.
    editor = get_item(frame, EDITOR)
    type_text(editor, "First")
    with closed(sqlite3.connect(h.database)) as db:
        look = until(lambda: (v := db.execute("SELECT appearance FROM notebooks WHERE id=1").fetchone()) and v[0], "Inbox look")
    until(lambda: focus(app) == editor, "ready to write")
    until(lambda: text(editor) == "First", f"typing kept: {text(editor)!r}")
    until(lambda: h.counts() == 1, "saved", 15)
    state(frame, "Saved")
    h.close(app, frame)
    assert "welcomed=1" in ini(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    absent()
    h.close(app, frame)
    results["start"] = f"Clean chosen with the arrows, Inbox is {look}, shown once"


def skip(h, results):
    # Quick Note never shows it, even as the first thing.
    modern(h, welcomed=False)
    app = h.launch(quick=True)
    frame = h.frame(app)
    absent()
    h.close(app, frame)
    app = h.launch()
    frame = h.frame(app)
    panel = until(sheet, "welcome", 10)
    press(focus(app), VK_ESCAPE)
    until(lambda: not sheet(), "Esc skips")
    until(lambda: focus(app) == get_item(frame, EDITOR), "ready to write")
    h.close(app, frame)
    assert "welcomed=1" in ini(h) and h.counts() == 0
    # Someone who has notes already does not need it, now or once the notes are gone.
    seed_study(h, launch_first=False)
    modern(h, welcomed=False)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    absent()
    h.close(app, frame)
    assert "welcomed=1" in ini(h)
    results["skip"] = "never in Quick Note, Esc skips, never over existing notes"


def closing(h, results):
    modern(h, welcomed=False)
    app = h.launch()
    frame = h.frame(app)
    until(sheet, "welcome", 10)
    post(frame, WM_CLOSE, 0, 0)
    h.finished(app)
    results["closing"] = "the window closes behind it"


def screens(h, results):
    folder = h.evidence / "screens"
    folder.mkdir(parents=True, exist_ok=True)
    for name, theme, width in (("light", 227, 1320), ("dark", 228, 1320), ("narrow", 227, 560)):
        h.library.mkdir(parents=True, exist_ok=True)
        (h.library / "writing.ini").write_text(f"[Editor]\nchrome=new\ntheme={theme}\n", encoding="utf-16")
        app = h.launch()
        frame = h.frame(app)
        panel = until(sheet, "welcome", 10)
        size(frame, width, 820)
        time.sleep(0.5)
        save_png(frame, [panel], folder / f"welcome-{name}.png")
        press(focus(app), VK_ESCAPE)
        until(lambda: not sheet(), "closed")
        h.close(app, frame)
    results["screens"] = "light, dark and narrow"


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = {"start": start, "skip": skip, "closing": closing, "screens": screens}
    results = {}
    for name in sys.argv[3:] or list(runs):
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            runs[name](h, results)
        print(f"{name}: {results[name]}", flush=True)
    (evidence / "ui-welcome.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U7 welcome checks passed.")


if __name__ == "__main__":
    main()
