"""U1 journey (chrome=new): custom title bar, no menu bar, Ctrl+K palette and the in-note find bar.
Synthetic data. Usage: ui_palette.py Paperly.exe evidence-dir [journey|benchmark|quick]

Runs on a separate desktop of the interactive window station, so PrintWindow reads real pixels."""

import ctypes as C
from ctypes import wintypes as W
import csv
import json
import math
import sys
import time
from pathlib import Path

from capture import EDITOR, WM_SETTEXT, Harness, bind, find_window, get_item, logical, post, report_latency, send, \
    state, text, until, user, window
from library_ui import focus, seed as seed_benchmark
from ui_chrome import (COMMAND_PALETTE, DARK_THEME, FIND, LIGHT_THEME, PALETTE, PALETTE_FOOTER, PALETTE_LIST,
                       PALETTE_QUERY, ROLE_SYSTEM_LIST, ROLE_SYSTEM_TEXT, VK_ESCAPE, VK_RETURN, accessible, command,
                       count, get_menu, marks, modern, press, row_text, rows, seed_study, window_rect, window_visible)
from ui_foundations import printed_pixel

find_child = bind(user, "FindWindowExW", window, window, window, W.LPCWSTR, W.LPCWSTR)
client_to_screen = bind(user, "ClientToScreen", W.BOOL, window, C.POINTER(W.POINT))
dpi_for = bind(user, "GetDpiForWindow", W.UINT, window)
zoomed = bind(user, "IsZoomed", W.BOOL, window)
WM_NCHITTEST, WM_SYSCOMMAND, WM_NCLBUTTONDOWN, WM_NCLBUTTONUP = 0x0084, 0x0112, 0x00A1, 0x00A2
SC_KEYMENU, SC_MAXIMIZE, SC_RESTORE = 0xF100, 0xF030, 0xF120
HTCAPTION, HTMINBUTTON, HTMAXBUTTON, HTTOP, HTCLOSE = 2, 8, 9, 12, 20
LIGHT_PAPER, DARK_PAPER = 0xFFFDF7, 0x232422


def palette():
    return find_window("Paperly.Palette", None)


def set_text(control, value):
    buffer = C.create_unicode_buffer(value)
    send(control, WM_SETTEXT, 0, C.addressof(buffer))


def open_palette(frame, number=PALETTE):
    command(frame, number)
    panel = until(lambda: palette() if palette() and window_visible(palette()) else None, "palette")
    return panel, get_item(panel, PALETTE_QUERY), get_item(panel, PALETTE_LIST)


def close_palette(query):
    press(query, VK_ESCAPE)
    until(lambda: not palette() or not window_visible(palette()), "palette closed")


def hit(frame, x_dip, y_dip, from_right=False):
    """WM_NCHITTEST at a client point given in DIP."""
    scale = dpi_for(frame) / 96
    area = W.RECT()
    user.GetClientRect(frame, C.byref(area))
    point = W.POINT(int(area.right - x_dip * scale) if from_right else int(x_dip * scale), int(y_dip * scale))
    client_to_screen(frame, C.byref(point))
    return send(frame, WM_NCHITTEST, 0, (point.y << 16) | (point.x & 0xFFFF))


def first_note(process, listing, term):
    for i in range(count(listing)):
        value = row_text(process, listing, i)
        if term.lower() in value.lower() and ", command" not in value and ", notebook" not in value:
            return value
    return None


def applied_in_order(h):
    """Every applied palette result must answer the latest query: returns the number that did not."""
    latest, stale, applied = 0, 0, 0
    for _, name in sorted(marks(h, "Palette"), key=lambda item: item[0]):
        if name.startswith("PaletteQuery."):
            latest = int(name.split(".")[1])
        elif name.startswith("PaletteResults."):
            applied += 1
            stale += int(int(name.split(".")[2]) != latest)
    return stale, applied


def journey(h, results):
    seed_study(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")

    # 1. No menu bar; the title bar answers hit tests like a system caption.
    assert not get_menu(frame), "chrome=new has no menu bar"
    assert hit(frame, 12, 22) == HTCAPTION, "empty title bar is a caption"
    assert hit(frame, 23, 22, True) == HTCLOSE, "close button"
    assert hit(frame, 69, 22, True) == HTMAXBUTTON, "maximise button (Snap Layouts)"
    assert hit(frame, 115, 22, True) == HTMINBUTTON, "minimise button"
    assert hit(frame, 300, 1) == HTTOP, "top resize edge"
    # A press and release on the maximise button maximises; again restores.
    for expected in (True, False):
        post(frame, WM_NCLBUTTONDOWN, HTMAXBUTTON, 0)
        post(frame, WM_NCLBUTTONUP, HTMAXBUTTON, 0)
        until(lambda: bool(zoomed(frame)) == expected, "maximise button click")
        if expected:
            assert hit(frame, 300, 1) == HTCAPTION and hit(frame, 23, 22, True) == HTCLOSE, "maximised caption"
    results["title bar"] = ("caption, close, maximise, minimise and top edge hit tests pass; the maximise button "
                            "maximises and restores; the maximised offset holds")

    # 2. Alt alone opens the palette in command mode.
    send(frame, WM_SYSCOMMAND, SC_KEYMENU, 0)
    panel = until(lambda: palette() if palette() and window_visible(palette()) else None, "palette from Alt")
    query = get_item(panel, PALETTE_QUERY)
    assert text(query) == ">", text(query)
    query_name, role = accessible(query)
    assert "search" in query_name.lower() and role == ROLE_SYSTEM_TEXT, (query_name, role)
    list_name, role = accessible(get_item(panel, PALETTE_LIST))
    assert role == ROLE_SYSTEM_LIST, (list_name, role)
    results["palette accessibility"] = f"'{query_name}' is editable text; '{list_name}' is a list"

    # 3. Walk every command the palette offers, and find each by its title.
    listing = get_item(panel, PALETTE_LIST)
    offered = [value.split(", command")[0] for value in rows(app, listing) if ", command" in value]
    assert len(offered) >= 40, offered
    missing = []
    for title in offered:
        set_text(query, ">" + title)
        found = until(lambda: next((value for value in rows(app, listing) if ", command" in value), None),
                      f"command {title}")
        if not found.startswith(title + ", command"):
            missing.append((title, found))
    assert not missing, missing
    results["commands found by title"] = len(offered)
    close_palette(query)

    # 4. Run commands from the palette: dark theme, then light.
    for title, paper in (("Theme: dark", DARK_PAPER), ("Theme: light", LIGHT_PAPER)):
        panel, query, listing = open_palette(frame, COMMAND_PALETTE)
        set_text(query, ">" + title)
        until(lambda: (row_text(app, listing, 1) or "").startswith(title), title)
        press(query, VK_RETURN)
        until(lambda: not window_visible(panel), "palette closes after running")
        until(lambda: printed_pixel(get_item(frame, EDITOR), 6, 6) == paper, f"{title} applied")
        assert focus(app) == get_item(frame, EDITOR), "focus returns to the page"
    results["commands run"] = ["Theme: dark", "Theme: light"]

    # 5. Notes: one row per note, opened at the match.
    panel, query, listing = open_palette(frame)
    set_text(query, "coll")
    found = until(lambda: first_note(app, listing, "Collections Framework"), "note row")
    notes = [value for value in rows(app, listing) if value.startswith("Collections Framework, ")]
    assert len(notes) == 1, notes
    assert "more match" in found, found
    footer = until(lambda: text(get_item(panel, PALETTE_FOOTER)) if "Searched" in text(get_item(panel, PALETTE_FOOTER))
                   else None, "search footer")
    set_text(query, "nadph")
    until(lambda: first_note(app, listing, "Photosynthesis"), "photosynthesis")
    press(query, VK_RETURN)
    editor = get_item(frame, EDITOR)
    until(lambda: logical(text(editor)).startswith("Photosynthesis") and focus(app) == editor, "open at match")
    selection = send(editor, 0x00B0, 0, 0)
    start, end = selection & 0xFFFF, (selection >> 16) & 0xFFFF
    assert logical(text(editor))[start:end].lower() == "nadph", (start, end)
    results["note search"] = f"grouped per note, '{footer}', opened at the match"

    # 6. Find bar: query, count, close with Esc.
    command(frame, FIND)
    bar = until(lambda: find_child(frame, None, "Paperly.FindBar", None), "find bar")
    until(lambda: window_visible(bar), "find bar visible")
    field = get_item(bar, 1)
    set_text(field, "ATP")
    until(lambda: text(get_item(bar, 2)) == "1 of 1", "match count")
    set_text(field, "zzz")
    until(lambda: text(get_item(bar, 2)) == "No matches", "no matches")
    set_text(field, "a")
    until(lambda: " of " in text(get_item(bar, 2)), "several matches")
    results["find bar count"] = text(get_item(bar, 2))
    press(field, VK_ESCAPE)
    until(lambda: not window_visible(bar) and focus(app) == editor, "find bar closed, focus on page")

    stale, applied = applied_in_order(h)
    assert stale == 0 and applied > 0, (stale, applied)
    results["stale palette results"] = stale
    h.close(app, frame)
    print("Title bar, Alt palette, command walk, palette run, note search, find bar and stale check passed.")


def benchmark(h, results):
    seed_benchmark(h)
    modern(h)
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved")
    panel, query, listing = open_palette(frame)
    times, lags = [], []
    with (h.evidence / "palette-times.csv").open("w", encoding="utf8", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["query", "wall_ms", "app_ms"])
        for i in range(31):
            term = "Common" if i % 3 == 0 else f"group{i}"
            before = len(marks(h, "PaletteResults."))
            start = time.perf_counter()
            set_text(query, term)
            until(lambda: len(marks(h, "PaletteResults.")) > before, f"results for {term}", 15)
            ms = (time.perf_counter() - start) * 1000
            # Up to 25 notes fill the first screen of results.
            shown = sum(1 for value in rows(app, listing) if term.lower() in value.lower() and ", command" not in value)
            assert shown >= 1, term
            app_ms = int(marks(h, "PaletteResults.")[-1][1].split(".")[1]) / 1000
            writer.writerow([term, f"{ms:.2f}", f"{app_ms:.2f}"])
            if i:
                times.append(ms)
                lags.append(app_ms)
        # Rapid replacement: only the newest query may reach the list.
        for i in range(30):
            set_text(query, f"group{i}")
        set_text(query, "item9999")
        until(lambda: first_note(app, listing, "item9999"), "final query", 15)
        time.sleep(0.2)
        assert first_note(app, listing, "item9999"), "final results stay"
    close_palette(query)
    stale, applied = applied_in_order(h)
    h.close(app, frame)
    report_latency("Palette search to first results (wall clock)", times)
    report_latency("Palette search, request to applied (app trace)", lags)
    print(f"Palette results applied: {applied}; stale results applied: {stale}")
    assert stale == 0
    ordered = sorted(times)
    results["search p95 ms"] = round(ordered[math.ceil(.95 * len(ordered)) - 1], 2)
    results["stale palette results"] = stale
    if "release" in str(h.executable).lower():
        assert results["search p95 ms"] <= 200, times


def quick(h, results):
    """Quick Note stays instant: process start to first paint, classic against chrome=new."""
    painted = {"classic": [], "new": []}
    for style in ("classic", "new", "classic", "new"):
        if style == "new":
            modern(h)
        elif (h.library / "writing.ini").exists():
            (h.library / "writing.ini").unlink()
        for _ in range(6):
            app = h.launch(quick=True)
            frame = h.frame(app)
            state(frame, "New note")
            h.close(app, frame)
            lines = h.trace.read_text(encoding="utf-8").splitlines()[1:]
            times = [int(t) for pid, t, name in (line.split(",", 2) for line in lines)
                     if int(pid) == app.pid and name == "ShellPainted"]
            assert times, "first paint mark"
            painted[style].append(times[0] / 1000)
    for style, series in painted.items():
        report_latency(f"Quick Note process start to first paint, chrome={style}", series)
        results[f"quick first paint median ms ({style})"] = round(sorted(series)[len(series) // 2], 2)


def main():
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["journey"]
    results = {}
    for name in runs:
        with Harness(exe, evidence / name, interactive_station=True, clipboard_free=True) as h:
            {"journey": journey, "benchmark": benchmark, "quick": quick}[name](h, results)
    (evidence / f"ui-palette-{'-'.join(runs)}.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U1 palette journey passed.")


if __name__ == "__main__":
    main()
