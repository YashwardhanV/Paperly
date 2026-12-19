"""U0 renderer spike: what does drawing chrome through each Canvas backend cost?

Runs the shipped Phase 8 app, the U0 app in chrome=classic, and the U0 app with
the test-only Canvas probe on each renderer, in interleaved rounds on a private
desktop. For each variant it records:

  * private working set and private commit after an idle period on a 64 KiB note
  * warm launch to the first accepted character, and to the probe's first paint
  * existing-process WM_HOTKEY to an accepted Quick Note character (p95)
  * probe frame times from the app's own trace

Synthetic data only. Writes JSON and a Markdown table to the output directory.

The ADR (docs/adr/0001-chrome-renderer.md) also measured Direct2D hardware and
software targets. Those backends were removed after the decision; commit 108d91c
still has them and runs with --renderers gdi,gdiplus,d2d,d2d-software.
"""

import argparse
import csv
import ctypes as C
import json
import math
import os
from pathlib import Path
import statistics
import time

from capture import (EDITOR, EM_REPLACESEL, SAVE, DONE, UNDO, WM_CHAR, WM_COMMAND, Harness, Memory, bind,
                     checked, get_item, logical, memory_info, send, state, text, until, user, window)

ROOT = Path(__file__).resolve().parents[1]
MIB = 2**20
WM_HOTKEY = 0x0312
find_child = bind(user, "FindWindowExW", window, window, window, C.c_wchar_p, C.c_wchar_p)
PROBE_MESSAGE = 0x8000 + 20  # WM_APP + 20 in main.cpp: wParam n repaints the probe n times.


def percentile(values, share):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(share * len(ordered)) - 1)] if ordered else None


def summary(values):
    if not values:
        return None
    return dict(n=len(values), median=statistics.median(values), p95=percentile(values, .95), max=max(values))


class Variant:
    def __init__(self, name, executable, renderer=None):
        self.name = name
        self.executable = executable
        self.renderer = renderer
        self.startup, self.probe, self.quick = [], [], []
        self.frames, self.memory = [], []

    def environment(self):
        for key in ("PAPERLY_RENDERER", "PAPERLY_CANVAS_PROBE"):
            os.environ.pop(key, None)
        if self.renderer:
            os.environ["PAPERLY_RENDERER"] = self.renderer
            os.environ["PAPERLY_CANVAS_PROBE"] = "1"


def trace_rows(path, pid):
    with path.open(encoding="utf-8", newline="") as rows:
        return [(int(row["elapsed_us"]), row["event"]) for row in csv.DictReader(rows) if row["pid"] == str(pid)]


def event_time(rows, name):
    return next((elapsed for elapsed, event in rows if event == name), None)


def seed(h, variant):
    """One 64 KiB note, saved, so every launch restores the same document."""
    variant.environment()
    h.executable = variant.executable
    app = h.launch(trace=False)
    frame = h.frame(app)
    state(frame, "New note")
    fixture = "Paperly sample!\n" * 4096
    buffer = C.create_unicode_buffer(fixture.replace("\n", "\r\n"))
    send(get_item(frame, EDITOR), EM_REPLACESEL, 1, C.addressof(buffer))
    send(frame, WM_COMMAND, SAVE, 0)
    state(frame, "Saved to Inbox")
    h.close(app, frame)
    return fixture


def measure(h, variant, fixture, activations, frames, idle_seconds):
    variant.environment()
    h.executable = variant.executable
    start = time.perf_counter()
    app = h.launch()
    frame = h.frame(app)
    state(frame, "Saved to Inbox")
    editor = get_item(frame, EDITOR)
    send(editor, WM_CHAR, ord("X"), 0)
    variant.startup.append((time.perf_counter() - start) * 1000)
    assert logical(text(editor)) == fixture + "X"
    send(frame, WM_COMMAND, UNDO, 0)
    probe = None
    if variant.renderer:
        until(lambda: find_child(frame, None, "Paperly.CanvasProbe", None), "canvas probe")
        until(lambda: event_time(trace_rows(h.trace, app.pid), "ProbePainted") is not None, "probe paint")
        rows = trace_rows(h.trace, app.pid)
        variant.probe.append((event_time(rows, "ProbePainted") - event_time(rows, "RestoredNoteEditable")) / 1000)
        send(frame, PROBE_MESSAGE, frames, 0)
    for _ in range(activations):
        begin = time.perf_counter()
        send(frame, WM_HOTKEY, 1, 0)
        until(lambda: text(frame) == "Quick Note - Paperly", "quick mode")
        send(editor, WM_CHAR, ord("Y"), 0)
        variant.quick.append((time.perf_counter() - begin) * 1000)
        assert text(editor) == "Y"
        send(frame, WM_COMMAND, UNDO, 0)
        send(frame, WM_COMMAND, DONE, 0)
        until(lambda: text(frame) == "Paperly" and logical(text(editor)) == fixture, "return to the note")
    if idle_seconds:
        time.sleep(idle_seconds)
        memory = Memory()
        memory.size = C.sizeof(memory)
        checked(memory_info(app.process, C.byref(memory), memory.size))
        variant.memory.append(dict(private_working=memory.private_working, private_commit=memory.private_commit,
                                   working=memory.working))
    rows = trace_rows(h.trace, app.pid)
    used = set()
    for _, event in rows:
        if event.startswith("CanvasFrame."):
            _, renderer, micros = event.split(".")
            used.add(renderer)
            variant.frames.append(int(micros) / 1000)
    if variant.renderer:
        assert used == {variant.renderer}, f"{variant.name} painted with {sorted(used)}"
    h.close(app, frame)


def report(variants, args):
    result = {}
    for v in variants:
        working = [m["private_working"] / MIB for m in v.memory]
        commit = [m["private_commit"] / MIB for m in v.memory]
        result[v.name] = dict(
            renderer=v.renderer, executable=str(v.executable),
            private_working_mib=summary(working), private_commit_mib=summary(commit),
            startup_ms=summary(v.startup), probe_paint_after_editable_ms=summary(v.probe),
            quick_note_ms=summary(v.quick), frame_ms=summary(v.frames))
    lines = [
        "| Variant | Private working set MiB (median) | Private commit MiB (median) | Startup ms (median / p95) "
        "| Probe paint after editable ms (median) | Quick Note p95 ms | Frame ms (median / p95) |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]

    def cell(value, key="median", digits=2):
        return "n/a" if not value else f"{value[key]:.{digits}f}"

    for name, r in result.items():
        lines.append(
            f"| {name} | {cell(r['private_working_mib'])} | {cell(r['private_commit_mib'])} "
            f"| {cell(r['startup_ms'], digits=1)} / {cell(r['startup_ms'], 'p95', 1)} "
            f"| {cell(r['probe_paint_after_editable_ms'], digits=1)} | {cell(r['quick_note_ms'], 'p95', 1)} "
            f"| {cell(r['frame_ms'], digits=3)} / {cell(r['frame_ms'], 'p95', 3)} |")
    table = "\n".join(lines)
    args.output.mkdir(parents=True, exist_ok=True)
    settings = dict(rounds=args.rounds, launches=args.launches, activations=args.activations, frames=args.frames,
                    idle_seconds=args.idle_seconds, interleaved=True)
    (args.output / "renderer-spike.json").write_text(
        json.dumps(dict(settings=settings, variants=result), indent=2) + "\n", encoding="utf-8")
    (args.output / "renderer-spike.md").write_text(table + "\n", encoding="utf-8")
    print(table)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("executable", type=Path, help="U0 Paperly.exe (Release)")
    parser.add_argument("output", type=Path)
    parser.add_argument("--baseline", type=Path, default=ROOT / "out/phase-eight-x64/stage/Paperly.exe")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--launches", type=int, default=5, help="Launches per variant per round")
    parser.add_argument("--activations", type=int, default=3, help="Quick Note activations per launch")
    parser.add_argument("--frames", type=int, default=50, help="Forced probe repaints per launch")
    parser.add_argument("--idle-seconds", type=float, default=30, help="Idle before the memory sample")
    parser.add_argument("--renderers", default="gdi,gdiplus")
    args = parser.parse_args()
    exe = args.executable.resolve()
    variants = [Variant("phase-8 (shipped)", args.baseline.resolve()), Variant("u0 classic", exe)]
    variants += [Variant(f"u0 probe {r}", exe, r) for r in args.renderers.split(",") if r]
    for v in variants:
        if not v.executable.is_file():
            raise SystemExit(f"Missing {v.executable}")
    saved = {key: os.environ.get(key) for key in ("PAPERLY_RENDERER", "PAPERLY_CANVAS_PROBE")}
    try:
        with Harness(exe, args.output.resolve(), clipboard_free=True) as h:
            fixture = seed(h, variants[0])
            for round_index in range(args.rounds):
                # Rotate the start so no variant always runs first or last.
                order = variants[round_index % len(variants):] + variants[:round_index % len(variants)]
                for v in order:
                    for launch in range(args.launches):
                        idle = args.idle_seconds if launch == args.launches - 1 else 0
                        measure(h, v, fixture, args.activations, args.frames, idle)
                    print(f"round {round_index + 1}: {v.name} done", flush=True)
    finally:
        for key, value in saved.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
    report(variants, args)


if __name__ == "__main__":
    main()
