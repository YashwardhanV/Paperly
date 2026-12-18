"""Drive the staged Windows application on a private desktop and clipboard."""

import argparse
from contextlib import closing
import csv
import ctypes as C
from ctypes import wintypes as W
import math
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import time
import threading
import uuid


def bind(dll, name, result, *arguments):
    call = getattr(dll, name)
    call.restype = result
    call.argtypes = arguments
    return call


user = C.WinDLL("user32", use_last_error=True)
kernel = C.WinDLL("kernel32", use_last_error=True)
psapi = C.WinDLL("psapi", use_last_error=True)
handle = W.HANDLE
window = W.HWND
string = W.LPCWSTR
integer = W.DWORD
pointer = C.c_void_p
size_t = C.c_size_t
boolean = W.BOOL


class Startup(C.Structure):
    _fields_ = [
        ("cb", integer), ("reserved", string), ("desktop", string), ("title", string),
        ("x", integer), ("y", integer), ("xsize", integer), ("ysize", integer),
        ("xcount", integer), ("ycount", integer), ("fill", integer), ("flags", integer),
        ("show", W.WORD), ("reserved2", W.WORD), ("data", pointer),
        ("input", handle), ("output", handle), ("error", handle),
    ]


class ProcessInfo(C.Structure):
    _fields_ = [("process", handle), ("thread", handle), ("pid", integer), ("tid", integer)]


class Memory(C.Structure):
    _fields_ = [("size", integer), ("faults", integer)] + [(name, size_t) for name in (
        "peak_working", "working", "peak_pool", "pool", "peak_nonpaged", "nonpaged",
        "pagefile", "peak_pagefile", "private_commit", "private_working", "shared_commit",
    )]


create_station = bind(user, "CreateWindowStationW", handle, string, integer, integer, pointer)
get_station = bind(user, "GetProcessWindowStation", handle)
object_name = bind(user, "GetUserObjectInformationW", boolean, handle, C.c_int, pointer, integer, C.POINTER(integer))
set_station = bind(user, "SetProcessWindowStation", boolean, handle)
close_station = bind(user, "CloseWindowStation", boolean, handle)
create_desktop = bind(user, "CreateDesktopW", handle, string, string, pointer, integer, integer, pointer)
get_desktop = bind(user, "GetThreadDesktop", handle, integer)
set_desktop = bind(user, "SetThreadDesktop", boolean, handle)
close_desktop = bind(user, "CloseDesktop", boolean, handle)
thread_id = bind(kernel, "GetCurrentThreadId", integer)
create_window = bind(user, "CreateWindowExW", window, integer, string, string, integer,
                     C.c_int, C.c_int, C.c_int, C.c_int, window, handle, handle, pointer)
destroy_window = bind(user, "DestroyWindow", boolean, window)
find_window = bind(user, "FindWindowW", window, string, string)
get_item = bind(user, "GetDlgItem", window, window, C.c_int)
class_name = bind(user, "GetClassNameW", C.c_int, window, C.POINTER(C.c_wchar), C.c_int)
control_id = bind(user, "GetDlgCtrlID", C.c_int, window)
enum_callback = C.WINFUNCTYPE(boolean, window, W.LPARAM)
enum_children = bind(user, "EnumChildWindows", boolean, window, enum_callback, W.LPARAM)
send = bind(user, "SendMessageW", C.c_ssize_t, window, W.UINT, W.WPARAM, W.LPARAM)
post = bind(user, "PostMessageW", boolean, window, W.UINT, W.WPARAM, W.LPARAM)
window_pid = bind(user, "GetWindowThreadProcessId", integer, window, C.POINTER(integer))
move_window = bind(user, "MoveWindow", boolean, window, C.c_int, C.c_int, C.c_int, C.c_int, boolean)
get_rect = bind(user, "GetWindowRect", boolean, window, C.POINTER(W.RECT))
menu_string = bind(user, "GetMenuStringW", C.c_int, handle, W.UINT, C.POINTER(C.c_wchar), C.c_int, W.UINT)
get_menu = bind(user, "GetMenu", handle, window)
get_submenu = bind(user, "GetSubMenu", handle, handle, C.c_int)
get_menu_count = bind(user, "GetMenuItemCount", C.c_int, handle)
get_menu_state = bind(user, "GetMenuState", W.UINT, handle, W.UINT, W.UINT)
open_clipboard = bind(user, "OpenClipboard", boolean, window)
close_clipboard = bind(user, "CloseClipboard", boolean)
empty_clipboard = bind(user, "EmptyClipboard", boolean)
set_clipboard = bind(user, "SetClipboardData", handle, W.UINT, handle)
get_clipboard = bind(user, "GetClipboardData", handle, W.UINT)
global_alloc = bind(kernel, "GlobalAlloc", handle, W.UINT, size_t)
global_lock = bind(kernel, "GlobalLock", pointer, handle)
global_unlock = bind(kernel, "GlobalUnlock", boolean, handle)
register_hotkey = bind(user, "RegisterHotKey", boolean, window, C.c_int, W.UINT, W.UINT)
unregister_hotkey = bind(user, "UnregisterHotKey", boolean, window, C.c_int)
create_process = bind(kernel, "CreateProcessW", boolean, string, C.POINTER(C.c_wchar), pointer, pointer, boolean,
                      integer, pointer, string, C.POINTER(Startup), C.POINTER(ProcessInfo))
close_handle = bind(kernel, "CloseHandle", boolean, handle)
create_mutex = bind(kernel, "CreateMutexW", handle, pointer, boolean, string)
release_mutex = bind(kernel, "ReleaseMutex", boolean, handle)
wait_handle = bind(kernel, "WaitForSingleObject", integer, handle, integer)
exit_code = bind(kernel, "GetExitCodeProcess", boolean, handle, C.POINTER(integer))
terminate = bind(kernel, "TerminateProcess", boolean, handle, W.UINT)
process_times = bind(kernel, "GetProcessTimes", boolean, handle, *([C.POINTER(W.FILETIME)] * 4))
memory_info = bind(psapi, "GetProcessMemoryInfo", boolean, handle, C.POINTER(Memory), integer)

WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH = 0x000C, 0x000D, 0x000E
WM_CLOSE, WM_COMMAND, WM_KEYDOWN, WM_CHAR = 0x0010, 0x0111, 0x0100, 0x0102
WM_COPY, WM_PASTE = 0x0301, 0x0302
EM_GETSEL, EM_SETSEL = 0x00B0, 0x00B1
EM_GETFIRSTVISIBLELINE, EM_LINEINDEX = 0x00CE, 0x00BB
EM_REPLACESEL, WM_IME_STARTCOMPOSITION, WM_IME_ENDCOMPOSITION = 0x00C2, 0x010D, 0x010E
EDITOR, STATUS = 101, 103
SAVE, DONE, RETRY, SAVE_COPY = 200, 202, 204, 205
UNDO, REDO, WORD_WRAP = 213, 214, 233
EM_GETLINECOUNT = 0x00BA


def checked(value):
    if not value:
        raise C.WinError(C.get_last_error())
    return value


def until(action, info, seconds=5):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = action()
        if result:
            return result
        time.sleep(0.006)
    raise AssertionError(f"Timed out waiting for {info}")


def text(control):
    buffer = C.create_unicode_buffer(send(control, WM_GETTEXTLENGTH, 0, 0) + 1)
    send(control, WM_GETTEXT, len(buffer), C.addressof(buffer))
    return buffer.value


def logical(value):
    return value.replace("\r\n", "\n").replace("\r", "\n")


def report_large_note(trace):
    # The first process pastes, saves and exercises history. The second reopens
    # at the top. Worker commit timestamps can arrive after later UI events.
    runs = []
    with trace.open(encoding="utf-8", newline="") as log:
        for row in csv.DictReader(log):
            if row["event"] == "ProcessStart":
                runs.append({})
            runs[-1].setdefault(row["event"], []).append(int(row["elapsed_us"]))
    initial, reopened = runs[:2]

    def ms(start, end, index=0):
        elapsed = initial[end][index] - initial[start][index]
        assert elapsed >= 0, (start, end)
        return elapsed / 1000

    commit = ms("SQLiteCommitBegin", "SQLiteCommitEnd")
    save = ms("SaveDispatch", "SaveAcknowledged")
    assert commit <= save
    print(f"Large note (ms)  load {ms('LargePasteLoadStart', 'LargePasteLoadEnd'):.1f}, "
          f"caret layout {ms('LargePasteSelectionStart', 'LargePasteSelectionEnd'):.1f}, "
          f"scroll {ms('LargePasteSelectionEnd', 'LargePasteCaretVisible'):.1f}, "
          f"save {save:.1f} including SQLite COMMIT {commit:.1f}, "
          f"undo {ms('HistoryApplyStart', 'HistoryCaretVisible'):.1f}, "
          f"redo {ms('HistoryApplyStart', 'HistoryCaretVisible', 1):.1f}, "
          f"small undo {ms('HistoryApplyStart', 'HistoryCaretVisible', 2):.1f}, "
          f"reopen at top {reopened['RestoredNoteEditable'][0] / 1000:.1f}.")


def state(frame, expected):
    def matched():
        value = text(get_item(frame, STATUS))
        return value if expected in value else None

    return until(matched, expected)

def dialog_controls(dialog):
    controls = []

    @enum_callback
    def collect(child, _):
        name = C.create_unicode_buffer(128)
        class_name(child, name, len(name))
        controls.append((child, name.value, control_id(child)))
        return True

    enum_children(dialog, collect, 0)
    return controls


def cpu_ticks(process):
    creation, exit_time, kernel_time, user_time = (W.FILETIME() for _ in range(4))
    checked(process_times(process, C.byref(creation), C.byref(exit_time), C.byref(kernel_time), C.byref(user_time)))
    return sum((value.dwHighDateTime << 32) + value.dwLowDateTime for value in (kernel_time, user_time))


class IoCounters(C.Structure):
    _fields_ = [(name, C.c_ulonglong) for name in
                ("reads", "writes", "other", "read_bytes", "write_bytes", "other_bytes")]


get_io_counters = bind(kernel, "GetProcessIoCounters", boolean, handle, C.POINTER(IoCounters))


def report_latency(name, series):
    ordered = sorted(series)
    n = len(ordered)
    print(f"{name}, n={n}: median {ordered[math.ceil(n * .5) - 1]:.2f} ms, "
          f"p95 {ordered[math.ceil(n * .95) - 1]:.2f} ms, max {ordered[-1]:.2f} ms.")


class PeakMemory:
    """Measure only the synthetic note process, retaining raw byte counts."""
    def __init__(self, process, path):
        self.process = process
        self.path = path
        self.stop = threading.Event()
        self.rows = []
        self.thread = threading.Thread(target=self.sample, daemon=True)
        self.thread.start()

    def sample(self):
        start = time.perf_counter()
        while not self.stop.is_set():
            counters = Memory()
            counters.size = C.sizeof(counters)
            if not memory_info(self.process.process, C.byref(counters), counters.size):
                break
            self.rows.append((time.perf_counter() - start, counters.private_working, counters.private_commit,
                              counters.peak_working, counters.peak_pagefile))
            self.stop.wait(0.02)

    def finish(self):
        self.stop.set()
        self.thread.join()
        with self.path.open("w", encoding="utf-8", newline="") as output:
            writer = csv.writer(output)
            writer.writerow(["seconds", "private_resident", "private_commit", "os_peak_working", "os_peak_commit"])
            writer.writerows(self.rows)
        assert len(self.rows) > 1
        peak = [max(column) / 2**20 for column in list(zip(*self.rows))[1:]]
        print(f"{self.path.name} ({len(self.rows)} samples at 20 ms target): "
              f"private working set peak {peak[0]:.2f} MiB, private commit peak {peak[1]:.2f} MiB, "
              f"OS total working set peak {peak[2]:.2f} MiB, OS commit peak {peak[3]:.2f} MiB.")


class Harness:
    def __init__(self, executable, evidence, interactive_station=False, *, clipboard_free=False):
        self.executable = executable
        self.evidence = evidence
        self.profile = "capture-" + uuid.uuid4().hex
        self.library = Path(os.environ["LOCALAPPDATA"]) / "Paperly" / "test-profiles" / self.profile
        self.database = self.library / "notes.sqlite3"
        self.interactive_station = interactive_station
        self.clipboard_free = clipboard_free
        self.processes = []
        self.samples = []

    def __enter__(self):
        self.evidence.mkdir(parents=True, exist_ok=True)
        self.trace = self.evidence / "capture-trace.csv"
        self.trace.write_text("pid,elapsed_us,event\n", encoding="utf-8")
        self.old_station = get_station()
        self.old_desktop = get_desktop(thread_id())
        # Windows can reuse the logon's private station across test processes.
        # Serialize fixture ownership from launch through the final copy.
        if not self.clipboard_free:
            self.clipboard_lock = checked(create_mutex(None, False, r"Local\Paperly.TestClipboard"))
            if wait_handle(self.clipboard_lock, 0xFFFFFFFF) not in (0, 0x80):
                close_handle(self.clipboard_lock)
                raise C.WinError(C.get_last_error())
        self.station = self.old_station if self.interactive_station else checked(create_station(None, 0, 0x02000000, None))
        name = C.create_unicode_buffer(256)
        checked(object_name(self.station, 2, C.cast(name, pointer), C.sizeof(name), None))
        self.station_name = name.value
        checked(set_station(self.station))
        self.desktop_name = self.profile if self.interactive_station or self.clipboard_free else "Capture"
        self.desktop = checked(create_desktop(self.desktop_name, None, None, 0, 0x01FF, None))
        checked(set_desktop(self.desktop))
        self.owner = checked(create_window(0, "STATIC", "Capture harness", 0,
                                           0, 0, 1, 1, None, None, None, None))
        return self

    def __exit__(self, *_):
        for process in self.processes:
            if wait_handle(process.process, 0) != 0:
                terminate(process.process, 1)
                wait_handle(process.process, 3000)
            close_handle(process.process)
        destroy_window(self.owner)
        set_desktop(self.old_desktop)
        set_station(self.old_station)
        close_desktop(self.desktop)
        if not self.interactive_station:
            close_station(self.station)
        if not self.clipboard_free:
            release_mutex(self.clipboard_lock)
            close_handle(self.clipboard_lock)
        if self.library.is_dir():
            shutil.rmtree(self.library)

    def launch(self, quick=False, hotkey=False, trace=True):
        startup = Startup()
        startup.cb = C.sizeof(startup)
        startup.desktop = self.station_name + "\\" + self.desktop_name
        startup.flags = 1
        startup.show = 5
        info = ProcessInfo()
        arguments = C.create_unicode_buffer(f'"{self.executable}"' + (" --quick" if quick else ""))
        env = dict(os.environ, PAPERLY_TEST_PROFILE=self.profile, PAPERLY_TRACE_FILE=str(self.trace))
        if not trace:
            env.pop("PAPERLY_TRACE_FILE", None)
        if hotkey:
            env["PAPERLY_TEST_HOTKEY"] = "1"
        environment = C.create_unicode_buffer("\0".join(f"{key}={value}" for key, value in sorted(env.items())) + "\0\0")
        checked(create_process(str(self.executable), arguments, None, None, False, 0x400,
                               C.cast(environment, pointer), str(self.executable.parent), C.byref(startup), C.byref(info)))
        close_handle(info.thread)
        self.processes.append(info)
        return info

    def frame(self, process=None):
        def locate():
            frame = find_window("Paperly.Window", None)
            pid = integer()
            if frame and get_item(frame, EDITOR):
                window_pid(frame, C.byref(pid))
                if process is None or process.pid == pid.value:
                    return frame
            return None

        return until(locate, "Paperly editor")

    def finished(self, process):
        assert wait_handle(process.process, 5000) == 0, f"Process {process.pid} did not exit"
        code = integer()
        checked(exit_code(process.process, C.byref(code)))
        assert code.value == 0, f"Process {process.pid} returned {code.value}"

    def close(self, process, frame):
        checked(post(frame, WM_CLOSE, 0, 0))
        self.finished(process)

    def clipboard(self, value=None):
        if self.clipboard_free:
            raise RuntimeError("This test does not own the clipboard")
        until(lambda: open_clipboard(self.owner), "test clipboard")
        try:
            if value is None:
                memory = checked(get_clipboard(13))
                data = checked(global_lock(memory))
                try:
                    return C.wstring_at(data)
                finally:
                    global_unlock(memory)
            payload = value.encode("utf-16-le") + b"\0\0"
            memory = checked(global_alloc(2, len(payload)))
            data = checked(global_lock(memory))
            C.memmove(data, payload, len(payload))
            global_unlock(memory)
            checked(empty_clipboard())
            checked(set_clipboard(13, memory))
        finally:
            close_clipboard()

    def paste(self, frame, value):
        self.clipboard(value.replace("\n", "\r\n"))
        send(get_item(frame, EDITOR), WM_PASTE, 0, 0)

    def counts(self):
        with closing(sqlite3.connect(self.database)) as db:
            return db.execute("SELECT count(*) FROM notes").fetchone()[0]

    def latest_content(self):
        with closing(sqlite3.connect(self.database)) as db:
            version = db.execute("PRAGMA user_version").fetchone()[0]
            if version == 1:
                return db.execute("SELECT body_utf8,derived_title FROM notes ORDER BY activity DESC LIMIT 1").fetchone()
            note_id, title = db.execute("SELECT id,derived_title FROM notes ORDER BY activity DESC LIMIT 1").fetchone()
            blocks = db.execute("SELECT text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key,id", (note_id,))
            return "\n".join(text for (text,) in blocks), title

    def capture_cycles(self, cycles):
        first = self.launch(quick=True)
        frame = self.frame(first)
        self.close(first, frame)
        until(self.database.is_file, "database")
        assert self.counts() == 0
        for index in range(cycles):
            fixture = f"Address {index}\tUnit 4  \n  हिंदी   e\u0301   📝  \n\n"
            self.clipboard(fixture.replace("\n", "\r\n"))
            start = time.perf_counter()
            process = self.launch(quick=True)
            frame = self.frame(process)
            editor = get_item(frame, EDITOR)
            send(editor, WM_PASTE, 0, 0)
            assert logical(text(editor)) == fixture, repr(text(editor))
            paste_ms = (time.perf_counter() - start) * 1000
            checked(post(frame, WM_COMMAND, SAVE, 0))
            state(frame, "Saved to Inbox")
            self.samples.append((paste_ms, (time.perf_counter() - start) * 1000))
            self.close(process, frame)
            process = self.launch()
            frame = self.frame(process)
            state(frame, "Saved to Inbox")
            editor = get_item(frame, EDITOR)
            assert logical(text(editor)) == fixture
            assert send(editor, EM_GETSEL, 0, 0) & 0xFFFF == len(fixture.encode("utf-16-le")) // 2
            if index == 0:
                send(editor, EM_SETSEL, 0, -1)
                send(editor, WM_COPY, 0, 0)
                assert self.clipboard() == fixture.replace("\n", "\r\n")
            self.close(process, frame)
        assert self.counts() == cycles
        with (self.evidence / "capture-times.csv").open("w", encoding="utf-8", newline="") as output:
            writer = csv.writer(output)
            writer.writerow(["paste_ms", "acknowledged_commit_ms"])
            writer.writerows(self.samples)

    def simultaneous(self):
        normal = self.launch()
        frame = self.frame(normal)
        state(frame, "Saved to Inbox")
        first, second = self.launch(quick=True), self.launch(quick=True)
        self.finished(first)
        self.finished(second)
        with self.trace.open(encoding="utf-8", newline="") as log:
            forwarded = {int(row["pid"]) for row in csv.DictReader(log) if row["event"] == "ActivationForwarded"}
        assert {first.pid, second.pid} <= forwarded
        until(lambda: text(get_item(frame, EDITOR)) == "", "single Quick Note draft")
        before_count = self.counts()
        self.paste(frame, "One draft over the activation pipe\n")
        checked(post(frame, WM_COMMAND, DONE, 0))
        until(lambda: text(get_item(frame, EDITOR)).startswith("Address"), "return to previous note")
        assert self.counts() == before_count + 1
        self.close(normal, frame)

    def locked_write(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        with closing(sqlite3.connect(self.database, timeout=1)) as lock:
            lock.execute("BEGIN IMMEDIATE")
            self.paste(frame, "Retain this during a write lock\n")
            checked(post(frame, WM_COMMAND, SAVE, 0))
            state(frame, "Inbox is busy")
            assert logical(text(get_item(frame, EDITOR))) == "Retain this during a write lock\n"
            lock.rollback()
        checked(post(frame, WM_COMMAND, RETRY, 0))
        state(frame, "Saved to Inbox")
        self.close(process, frame)

    def newer_edit_during_save(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        with closing(sqlite3.connect(self.database, timeout=1)) as lock:
            lock.execute("BEGIN IMMEDIATE")
            self.paste(frame, "First save")
            checked(post(frame, WM_COMMAND, SAVE, 0))
            state(frame, "Saving")
            self.paste(frame, " plus newer text\n")
            checked(post(frame, WM_CLOSE, 0, 0))
            lock.rollback()
        self.finished(process)
        latest, _ = self.latest_content()
        assert latest == "First save plus newer text\n", repr(latest)

    def find_and_recover(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        editor = get_item(frame, EDITOR)
        self.paste(frame, "one two one")
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        send(editor, EM_SETSEL, 0, 0)
        view = checked(get_submenu(get_menu(frame), 3))
        assert get_menu_state(view, 232, 0) & 8
        send(frame, WM_COMMAND, 232, 0)
        assert not get_menu_state(view, 232, 0) & 8
        for command in (228, 230, 232, 231, 227, 229, 226):
            send(frame, WM_COMMAND, command, 0)
            flags = get_menu_state(view, command, 0)
            assert flags != 0xFFFFFFFF and flags & 8
            assert text(editor) == "one two one"
        send(frame, WM_COMMAND, 232, 0)
        assert not get_menu_state(view, 232, 0) & 8
        send(frame, WM_COMMAND, 223, 0)
        dialog = until(lambda: find_window("#32770", "Find"), "Find dialog")
        edit = until(lambda: next((w for w, kind, _ in dialog_controls(dialog) if kind == "Edit"), None),
                     "Find query")
        query = C.create_unicode_buffer("one")
        send(edit, WM_SETTEXT, 0, C.addressof(query))
        checked(post(dialog, WM_COMMAND, 1, 0))
        until(lambda: send(editor, EM_GETSEL, 0, 0) == 3 << 16, "first match")
        checked(post(dialog, WM_CLOSE, 0, 0))
        until(lambda: not find_window("#32770", "Find"), "dismiss Find")
        for command, offset in [(224, 8), (224, 0), (225, 8)]:
            send(frame, WM_COMMAND, command, 0)
            assert send(editor, EM_GETSEL, 0, 0) == ((offset + 3) << 16) + offset
        with closing(sqlite3.connect(self.database)) as db, db:
            db.execute("UPDATE notes SET rev=rev+1,last_batch_id='elsewhere'")
            db.execute("UPDATE blocks SET text_utf8='newer original'")
        self.paste(frame, "local")
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Note changed on disk")
        self.paste(frame, " plus more")
        send(frame, WM_COMMAND, 222, 0)
        state(frame, "Saved to Inbox")
        self.close(process, frame)
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT text_utf8 FROM blocks ORDER BY note_id").fetchall() == [
                ("newer original",), ("one two local plus more",)]
            assert db.execute("SELECT count(DISTINCT client_draft_id) FROM notes").fetchone()[0] == 2

    def writing_surface(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        editor = get_item(frame, EDITOR)
        view = checked(get_submenu(get_menu(frame), 3))

        def command(number):
            send(frame, WM_COMMAND, number, 0)

        def units(value):
            return len(value.encode("utf-16-le")) // 2

        title = "आज की डायरी • Café 📝\n"
        journal = "सुबह e\u0301 👩🏽‍💻 שלום — 'x'   " * 5 + "\n"
        code = "\tif x == \"C:\\\\notes\":  \n\t\tprint('हिंदी')\n\n"
        fixture = title + journal + code
        self.paste(frame, title + journal)
        self.clipboard(code.replace("\n", "\r\n"))
        command(243)
        assert logical(text(editor)) == fixture
        command(UNDO)
        assert logical(text(editor)) == title + journal
        command(REDO)
        assert logical(text(editor)) == fixture
        send(editor, EM_SETSEL, units(title + journal), units(title + journal))
        checked(post(editor, WM_KEYDOWN, 9, 1))
        until(lambda: logical(text(editor)) == title + journal + "\t" + code, "Tab in code")
        command(UNDO)
        assert logical(text(editor)) == fixture
        send(editor, EM_SETSEL, 0, units(title))
        command(251)
        command(261)
        send(editor, EM_SETSEL, units(title), units(title) + 4)
        command(281)
        command(280)
        command(282)
        command(254)
        command(264)
        command(UNDO)
        command(REDO)
        command(230)
        command(271)
        command(228)
        command(236)
        state(frame, "Inbox writing defaults saved")
        command(232)
        command(229)
        checked(post(editor, WM_KEYDOWN, 0x7A, 1))  # F11
        until(lambda: not get_menu(frame), "keyboard focus mode")
        checked(post(editor, WM_KEYDOWN, 0x1B, 1))  # Esc
        until(lambda: get_menu(frame), "leave focus mode")
        checked(move_window(frame, 32, 48, 416, 340, True))
        previous = W.RECT()
        checked(get_rect(frame, C.byref(previous)))
        command(238)
        command(238)
        assert send(editor, EM_GETSEL, 0, 0) == ((units(title)+4) << 16) + units(title)
        checked(post(frame, WM_COMMAND, 234, 0))
        picker = until(lambda: find_window("#32770", "Writing font"), "installed font picker")
        until(lambda: send(get_item(picker, 311), 0x146, 0, 0) > 0, "enumerated font families")
        assert "garden" in text(get_item(picker, 312)) and "return" in text(get_item(picker, 313))
        checked(post(picker, WM_KEYDOWN, 0x1B, 1))
        until(lambda: not find_window("#32770", "Writing font"), "cancel font choice")
        checked(post(frame, WM_COMMAND, 244, 0))
        dialog = until(lambda: find_window("#32770", "Note source"), "source dialog")
        source = C.create_unicode_buffer("https://example.test/हिंदी?q=notes")
        send(checked(get_item(dialog, 321)), WM_SETTEXT, 0, C.addressof(source))
        checked(post(dialog, WM_COMMAND, 1, 0))
        until(lambda: not find_window("#32770", "Note source"), "apply source")
        command(SAVE)
        state(frame, "Saved to Inbox")
        self.close(process, frame)
        assert self.latest_content()[0] == fixture
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT appearance FROM notebooks").fetchone() == ("1111",)
            assert db.execute("SELECT appearance,source FROM notes").fetchone() == ("0101", source.value)
            blocks = db.execute("SELECT kind,align,depth FROM blocks ORDER BY sort_key").fetchall()
            assert blocks == [("heading1", "center", 0), ("list", "start", 1), ("code", "start", 0),
                              ("code", "start", 0), ("code", "start", 0), ("paragraph", "start", 0)], blocks
            assert db.execute("SELECT from_u16,to_u16,kind FROM spans ORDER BY kind").fetchall() == [
                (0,4,0), (0,4,1), (0,4,2)]
        process = self.launch()
        frame = self.frame(process)
        state(frame, "Saved to Inbox")
        editor = get_item(frame, EDITOR)
        view = checked(get_submenu(get_menu(frame), 3))
        label = C.create_unicode_buffer(128)
        checked(menu_string(view, 240, label, len(label), 0))
        assert "120%" in label.value, label.value
        assert get_menu_state(view, 228, 0) & 8
        assert not get_menu_state(view, 232, 0) & 8
        send(editor, EM_SETSEL, 0, -1)
        self.clipboard("copy must replace this")
        send(editor, WM_COPY, 0, 0)
        assert self.clipboard() == fixture.replace("\n", "\r\n")
        command(237)
        assert get_menu_state(view, 232, 0) & 8 and get_menu_state(view, 230, 0) & 8
        command(227)
        command(240)
        command(SAVE)
        state(frame, "Saved to Inbox")
        self.close(process, frame)
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT appearance FROM notes").fetchone() == ("",)
        process = self.launch(quick=True)
        frame = self.frame(process)
        state(frame, "New note")
        rect = W.RECT()
        checked(get_rect(frame, C.byref(rect)))
        assert abs((rect.right - rect.left) - (previous.right - previous.left)) <= 2
        assert abs((rect.bottom - rect.top) - (previous.bottom - previous.top)) <= 2
        self.close(process, frame)
        assert self.counts() == 1
        print("Mixed-script CRLF round trip, code paste, styles, undo, source, appearance, focus and zoom passed.")

    def large_note(self):
        # Exact byte and block counts from the architecture's large-note scenario.
        lines = []
        count = 10_000
        width, extra = divmod(2**20 - (count - 1), count)
        for index in range(count):
            prefix = f"{index:04d}\tहिंदी 📝 e\u0301 שלום "
            target = width + (index < extra)
            lines.append(prefix + "x" * (target - len(prefix.encode("utf-8"))))
        fixture = "\n".join(lines)
        assert len(fixture.encode("utf-8")) == 2**20

        process = self.launch(quick=True)
        frame = self.frame(process)
        editor = get_item(frame, EDITOR)
        peak = PeakMemory(process, self.evidence / "large-paste.csv")
        start = time.perf_counter()
        self.paste(frame, fixture)
        paste_seconds = time.perf_counter() - start
        view = checked(get_submenu(get_menu(frame), 3))
        assert not get_menu_state(view, WORD_WRAP, 0) & 8
        assert send(editor, EM_GETLINECOUNT, 0, 0) == count
        assert send(editor, EM_GETFIRSTVISIBLELINE, 0, 0) > count - 100
        start_pos, end_pos = integer(), integer()
        send(editor, EM_GETSEL, C.addressof(start_pos), C.addressof(end_pos))
        assert start_pos.value == end_pos.value == len(fixture.encode("utf-16-le")) // 2
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        assert self.latest_content()[0] == fixture
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT count(*) FROM blocks").fetchone()[0] == count
        send(frame, WM_COMMAND, UNDO, 0)
        assert text(editor) == ""
        assert get_menu_state(view, WORD_WRAP, 0) & 8
        send(frame, WM_COMMAND, REDO, 0)
        assert logical(text(editor)) == fixture
        send(editor, EM_SETSEL, 0, 0)
        self.paste(frame, "Temporary line\n")
        send(frame, WM_COMMAND, UNDO, 0)
        assert logical(text(editor)) == fixture
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        peak.finish()
        self.close(process, frame)

        process = self.launch()
        peak = PeakMemory(process, self.evidence / "large-edit.csv")
        frame = self.frame(process)
        state(frame, "Saved to Inbox")
        assert logical(text(get_item(frame, EDITOR))) == fixture
        memory = Memory()
        memory.size = C.sizeof(memory)
        checked(memory_info(process.process, C.byref(memory), memory.size))
        print(f"1 MiB, 10,000 blocks passed paste, save, undo and reopen. Paste took {paste_seconds:.2f}s. "
              f"After reopen: {memory.private_working / 2**20:.2f} MiB private working set, "
              f"{memory.private_commit / 2**20:.2f} MiB private commit.")
        editor = get_item(frame, EDITOR)
        for zoom in (100, 125, 150, 200):
            assert send(editor, 0x400 + 225, zoom, 100)  # EM_SETZOOM
            send(editor, 0x115, 3, 0)
            send(editor, EM_SETSEL, 5, 5)
            send(editor, WM_CHAR, ord('Q'), 0)
            assert logical(text(editor)) == fixture[:5] + "Q" + fixture[5:]
            send(frame, WM_COMMAND, UNDO, 0)
            assert logical(text(editor)) == fixture
        send(frame, WM_COMMAND, 240, 0)
        print("1 MiB scroll, type and undo passed at 100%, 125%, 150% and 200% editor zoom.")
        samples = []
        for i in range(20):
            send(editor, 0x115, 3 if i < 10 else 2, 0)  # Page down, then page up.
            begin = time.perf_counter()
            send(editor, WM_CHAR, ord('A') + i, 0)
            samples.append((time.perf_counter() - begin) * 1000)
        print(f"Large-note WM_CHAR p95 {sorted(samples)[18]:.2f} ms (synchronous dispatch only).")
        send(editor, EM_SETSEL, 0, -1)
        suffix = "\nlast" + " long line" * 100
        self.paste(frame, "first\nreplace" + suffix)
        send(editor, EM_SETSEL, 6, 13)
        self.paste(frame, fixture)
        expected = "first\n" + fixture + suffix
        actual = logical(text(editor))
        assert actual == expected, (len(actual), len(expected), actual[:32], actual[-32:], text(get_item(frame, STATUS)))
        self.paste(frame, "!")
        assert logical(text(editor)) == "first\n" + fixture + "!" + suffix
        send(frame, WM_COMMAND, UNDO, 0)
        send(frame, WM_COMMAND, UNDO, 0)
        assert logical(text(editor)) == "first\nreplace" + suffix
        assert send(editor, EM_GETSEL, 0, 0) == (13 << 16) + 6
        send(frame, WM_COMMAND, REDO, 0)
        assert logical(text(editor)) == expected
        send(frame, WM_COMMAND, WORD_WRAP, 0)
        assert send(editor, EM_GETLINECOUNT, 0, 0) > count + 2
        assert logical(text(editor)) == expected
        send(frame, WM_COMMAND, WORD_WRAP, 0)
        assert send(editor, EM_GETLINECOUNT, 0, 0) == count + 2
        peak.finish()
        self.close(process, frame)

        # The selected text alone exceeds the 4 MiB UTF-16 history budget.
        process = self.launch(quick=True)
        frame = self.frame(process)
        large = ("A" * 511 + "\n") * 4100
        self.paste(frame, large)
        editor = get_item(frame, EDITOR)
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        with closing(sqlite3.connect(self.database)) as lock:
            lock.execute("BEGIN IMMEDIATE")
            send(editor, EM_SETSEL, 0, -1)
            self.paste(frame, "stale replacement")
            state(frame, "Inbox is busy")
            assert logical(text(editor)) == large
            lock.rollback()
        send(editor, EM_SETSEL, 0, 0)
        self.paste(frame, "newer ")
        large = "newer " + large
        send(frame, WM_COMMAND, RETRY, 0)
        state(frame, "Saved to Inbox")
        assert self.latest_content()[0] == large and logical(text(editor)) == large
        send(editor, EM_SETSEL, 0, -1)
        self.paste(frame, "replacement")
        state(frame, "pre-edit version")
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        assert self.latest_content()[0] == "replacement"
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT body_utf8 FROM revisions WHERE safety=1 ORDER BY id DESC LIMIT 1").fetchone() == (large,)
        print("Bulk selection, caret, wrap, undo, redo and oversized pre-edit checkpoint passed.")
        self.close(process, frame)

    def durable_editor(self):
        self.library.mkdir(parents=True)
        fixture = Path(__file__).resolve().parent / "fixtures" / "phase_one.sql"
        original = "".join("identical line\n" for _ in range(80))
        with closing(sqlite3.connect(self.database)) as db, db:
            db.executescript(fixture.read_text(encoding="utf-8"))
            db.execute(
                "INSERT INTO notes VALUES (100,1,'scroll-migration',?,'Durable scroll',1,'original',0,12,500)",
                (original,),
            )
        process = self.launch()
        frame = self.frame(process)
        editor = get_item(frame, EDITOR)
        state(frame, "Saved to Inbox")
        assert logical(text(editor)) == original
        assert send(editor, EM_GETFIRSTVISIBLELINE, 0, 0) == 12
        expected_scroll = send(editor, EM_LINEINDEX, 12, 0)
        assert self.database.with_name("notes.sqlite3.v1-backup").is_file()
        checked(post(frame, WM_COMMAND, SAVE, 0))

        def captured_scroll():
            with closing(sqlite3.connect(self.database)) as db:
                return db.execute(
                    "SELECT first_visible_block FROM view_state WHERE note_id=100"
                ).fetchone()[0]

        until(captured_scroll, "persisted scroll anchor")
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT rev,last_batch_id FROM notes WHERE id=100").fetchone() == (1, "original")
            assert db.execute("SELECT count(*) FROM revisions WHERE note_id=100").fetchone() == (0,)

        def identities():
            with closing(sqlite3.connect(self.database)) as db:
                return [row[0] for row in db.execute("SELECT id FROM blocks WHERE note_id=100 ORDER BY sort_key")]

        before = identities()
        send(editor, EM_SETSEL, 0, 0)
        self.paste(frame, "identical line\n")
        assert logical(text(editor)) == "identical line\n" + original
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        repeated = identities()
        assert repeated[0] == before[0] and repeated[2:] == before[1:]
        send(frame, WM_COMMAND, UNDO, 0)
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        assert logical(text(editor)) == original and identities() == before

        send(editor, EM_SETSEL, 2, 2)
        send(editor, WM_KEYDOWN, ord("\r"), 1)
        split = original[:2] + "\n" + original[2:]
        actual = logical(text(editor))
        assert actual == split, (repr(actual[:60]), len(actual), repr(split[:60]), len(split))
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        after = identities()
        assert after[0] == before[0] and after[2:] == before[1:]

        send(frame, WM_COMMAND, UNDO, 0)
        assert logical(text(editor)) == original
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        assert identities() == before
        send(frame, WM_COMMAND, REDO, 0)
        assert logical(text(editor)) == split
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        assert identities() == after

        # Exercise the composition transaction independently of an installed keyboard.
        send(editor, WM_IME_STARTCOMPOSITION, 0, 0)
        provisional = C.create_unicode_buffer("ह")
        send(editor, EM_REPLACESEL, 0, C.addressof(provisional))
        send(frame, WM_COMMAND, SAVE, 0)
        assert self.latest_content()[0] == split
        send(editor, EM_SETSEL, 3, 4)
        composed = C.create_unicode_buffer("हिंदी")
        send(editor, EM_REPLACESEL, 0, C.addressof(composed))
        send(editor, WM_IME_ENDCOMPOSITION, 0, 0)
        state(frame, "Saved to Inbox")
        assert self.latest_content()[0] == split[:3] + "हिंदी" + split[3:]
        send(frame, WM_COMMAND, UNDO, 0)
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        assert logical(text(editor)) == split and identities() == after
        self.close(process, frame)

        process = self.launch()
        frame = self.frame(process)
        editor = get_item(frame, EDITOR)
        state(frame, "Saved to Inbox")
        assert logical(text(editor)) == split
        assert send(editor, EM_GETSEL, 0, 0) & 0xFFFF == 3
        assert expected_scroll == len("identical line\n") * 12
        with closing(sqlite3.connect(self.database)) as db:
            revision = db.execute("SELECT rev,last_batch_id FROM notes WHERE id=100").fetchone()
        send(editor, EM_SETSEL, 8, 8)
        self.close(process, frame)
        process = self.launch()
        frame = self.frame(process)
        state(frame, "Saved to Inbox")
        assert send(get_item(frame, EDITOR), EM_GETSEL, 0, 0) & 0xFFFF == 8
        with closing(sqlite3.connect(self.database)) as db:
            assert db.execute("SELECT rev,last_batch_id FROM notes WHERE id=100").fetchone() == revision
        # A busy writer during a position-only update must not prevent the next edit saving.
        with closing(sqlite3.connect(self.database)) as lock:
            lock.execute("BEGIN IMMEDIATE")
            send(get_item(frame, EDITOR), EM_SETSEL, 0, 0)
            send(frame, WM_COMMAND, SAVE, 0)
            state(frame, "Inbox is busy")
            lock.rollback()
        self.paste(frame, "After lock: ")
        state(frame, "Saved to Inbox")
        assert self.latest_content()[0] == "After lock: " + split
        self.close(process, frame)

    def hotkey_conflict(self):
        registered = register_hotkey(self.owner, 1, 0x0001 | 0x0002, ord("N"))
        if not registered and C.get_last_error() != 1409:
            checked(registered)
        try:
            process = self.launch(quick=True, hotkey=True)
            frame = self.frame(process)
            state(frame, "New note")
            file_menu = checked(get_submenu(checked(get_menu(frame)), 0))
            # GetMenuState returns UINT_MAX for a missing command, which also has MF_CHECKED set.
            for index in range(get_menu_count(file_menu)):
                menu = get_submenu(file_menu, index)
                if menu and get_menu_state(menu, 210, 0) != 0xFFFFFFFF:
                    break
            else:
                raise AssertionError("Missing Quick Note shortcut menu")
            states = [get_menu_state(menu, command, 0) for command in (210, 211, 212)]
            assert 0xFFFFFFFF not in states, states
            assert [i for i, flags in enumerate(states) if flags & 8] in ([1], [2]), states
            send(get_item(frame, EDITOR), WM_CHAR, ord("N"), 0)
            self.close(process, frame)
            assert self.counts() == 1
        finally:
            if registered:
                unregister_hotkey(self.owner, 1)

    def title(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        self.paste(frame, "\n  " + "e\u0301" * 85 + "\nBody")
        self.close(process, frame)
        with closing(sqlite3.connect(self.database)) as db:
            title = db.execute("SELECT derived_title FROM notes ORDER BY activity DESC LIMIT 1").fetchone()[0]
        assert title == "e\u0301" * 79 + "\u2026", repr(title)

    def unnamed(self):
        process = self.launch(quick=True)
        frame = self.frame(process)
        state(frame, "New note")
        count = self.counts()
        self.paste(frame, " \t\n")
        state(frame, "Unsaved changes")
        state(frame, "New note")
        assert self.counts() == count
        checked(post(frame, WM_COMMAND, SAVE, 0))
        state(frame, "Saved to Inbox")
        self.close(process, frame)
        saved = self.latest_content()
        assert saved == (" \t\n", "Untitled"), repr(saved)

    def denied_directory(self):
        original_profile = self.profile
        self.profile += "-denied"
        denied = self.library.parent / self.profile
        denied.write_text("File blocks the data folder.")
        try:
            process = self.launch(quick=True)
            frame = self.frame(process)
            self.paste(frame, "Paste before storage is ready\n")
            state(frame, "Inbox folder is unavailable")
            assert logical(text(get_item(frame, EDITOR))) == "Paste before storage is ready\n"
            denied.unlink()
            checked(post(frame, WM_COMMAND, RETRY, 0))
            state(frame, "Saved to Inbox")
            self.close(process, frame)
        finally:
            self.profile = original_profile
            if denied.is_file():
                denied.unlink()
            elif denied.is_dir() and not sys.exc_info()[0]:
                shutil.rmtree(denied)

    def recovery_copy(self):
        self.library.mkdir(parents=True)
        principal = "*S-1-5-11"
        icacls = Path(os.environ["SystemRoot"]) / "System32" / "icacls.exe"

        def acl(*args):
            subprocess.run([str(icacls), str(self.library), *args], check=True, capture_output=True,
                           creationflags=subprocess.CREATE_NO_WINDOW)

        acl("/deny", principal + ":(WD,AD)")
        try:
            process = self.launch(quick=True)
            frame = self.frame(process)
            fixture = "\tRecover हिंदी   \n\n"
            self.paste(frame, fixture)
            state(frame, "Inbox folder is unavailable")
            destination = self.evidence / f"{self.profile}.txt"
            checked(post(frame, WM_COMMAND, SAVE_COPY, 0))
            dialog = until(lambda: find_window("#32770", "Save As"), "Save Copy file picker")
            def filename_field():
                return next((child for child, name, ident in dialog_controls(dialog)
                             if name == "Edit" and ident in (1001, 0x0480)), None)

            def ready_field():
                # A private desktop may not have access to the shell's last folder.
                warning = find_window("#32770", "Location is not available")
                if warning:
                    pid = integer()
                    window_pid(warning, C.byref(pid))
                    if pid.value == process.pid:
                        post(warning, WM_CLOSE, 0, 0)
                    return None
                edit = filename_field()
                return edit if edit and text(edit) in ("Paperly note", "Paperly note.txt") else None

            edit = until(ready_field, "initialized Save As file name")
            path = C.create_unicode_buffer(str(destination))
            # Replace the selection like typing so the shell receives an edit notification.
            send(edit, EM_SETSEL, 0, -1)
            send(edit, EM_REPLACESEL, 1, C.addressof(path))
            assert text(edit) == str(destination)
            checked(post(checked(get_item(dialog, 1)), 0x00F5, 0, 0))  # BM_CLICK on Save
            state(frame, "Copy saved")
            assert destination.read_bytes() == fixture.replace("\n", "\r\n").encode("utf-8")
        finally:
            acl("/remove:d", principal)
        checked(post(frame, WM_COMMAND, RETRY, 0))
        state(frame, "Saved to Inbox")
        self.close(process, frame)

    def performance(self, trace_typing=True):
        # The private desktop cannot measure compositor presentation. Time
        # synchronous processing and verify the resulting text separately.
        fixture = ("Paperly sample!\n" * 4096)
        assert len(fixture.encode()) == 65536
        initial = self.launch(quick=True)
        frame = self.frame(initial)
        self.paste(frame, fixture)
        send(frame, WM_COMMAND, SAVE, 0)
        state(frame, "Saved to Inbox")
        self.close(initial, frame)
        activation = []
        startup = []
        resume = []
        show = bind(user, "ShowWindow", boolean, window, C.c_int)
        iconic = bind(user, "IsIconic", boolean, window)
        with (self.evidence / "activation.csv").open("w", encoding="utf8", newline="") as out:
            writer = csv.writer(out)
            writer.writerow(["open_ms", "read_ops", "read_bytes", "write_ops", "write_bytes", "quick_ms", "resume_ms"])
            for _ in range(30):
                start = time.perf_counter()
                app = self.launch()
                frame = self.frame(app)
                state(frame, "Saved to Inbox")
                editor = get_item(frame, EDITOR)
                assert text(frame) == "Paperly"
                counters = IoCounters()
                checked(get_io_counters(app.process, C.byref(counters)))
                send(editor, WM_CHAR, ord("X"), 0)
                startup.append((time.perf_counter() - start) * 1000)
                assert logical(text(editor)) == fixture + "X"
                send(frame, WM_COMMAND, UNDO, 0)
                send(frame, WM_COMMAND, SAVE, 0)
                state(frame, "Saved to Inbox")
                start = time.perf_counter()
                send(frame, 0x312, 1, 0)  # WM_HOTKEY delivered to the running instance.
                until(lambda: text(frame) == "Quick Note - Paperly", "quick mode")
                send(editor, WM_CHAR, ord("Y"), 0)
                activation.append((time.perf_counter() - start) * 1000)
                assert text(editor) == "Y"
                send(frame, WM_COMMAND, UNDO, 0)
                assert not text(editor)
                send(frame, WM_COMMAND, DONE, 0)
                until(lambda: text(frame) == "Paperly" and logical(text(editor)) == fixture, "return to note")
                # Include the secondary launch, forwarding and actual restoration.
                show(frame, 6)
                assert iconic(frame)
                start = time.perf_counter()
                secondary = self.launch()
                until(lambda: not iconic(frame), "restored primary")
                send(editor, WM_CHAR, ord("Z"), 1)
                assert logical(text(editor)) == fixture + "Z"
                resume.append((time.perf_counter() - start) * 1000)
                self.finished(secondary)
                send(frame, WM_COMMAND, UNDO, 0)
                assert logical(text(editor)) == fixture
                self.close(app, frame)
                writer.writerow([startup[-1], counters.reads, counters.read_bytes, counters.writes,
                                 counters.write_bytes, activation[-1], resume[-1]])
        report_latency("64 KiB warm launch to accepted character", startup)
        report_latency("Existing process WM_HOTKEY to accepted character", activation)
        report_latency("Minimized primary via secondary launch to verified character", resume)
        app = self.launch(trace=trace_typing)
        frame = self.frame(app)
        state(frame, "Saved to Inbox")
        editor = get_item(frame, EDITOR)
        durations = []
        entered = ""
        with (self.evidence / "typing.csv").open("w", encoding="utf8", newline="") as out:
            writer = csv.writer(out)
            writer.writerow(["elapsed_s", "dispatch_ms"])
            origin = time.perf_counter()
            while time.perf_counter() - origin < 60:
                letter = chr(65 + len(entered) % 26)
                start = time.perf_counter()
                send(editor, WM_CHAR, ord(letter), 0)
                durations.append((time.perf_counter() - start) * 1000)
                writer.writerow([start - origin, durations[-1]])
                entered += letter
                time.sleep(max(0, origin + len(entered) / 8 - time.perf_counter()))
        assert logical(text(editor)) == fixture + entered
        self.close(app, frame)
        assert self.latest_content()[0] == fixture + entered
        report_latency("Typing dispatch, 60 seconds", durations)

    def idle(self, seconds):
        process = self.launch()
        frame = self.frame(process)
        state(frame, "Saved to Inbox")
        send(get_item(frame, EDITOR), EM_SETSEL, 0, -1)
        fixture = ("Capture baseline. " + "x" * 44 + "\n") * 1024
        fixture += "x" * (65536 - len(fixture))
        self.paste(frame, fixture)
        state(frame, "Saved to Inbox")
        start = time.perf_counter()
        before = cpu_ticks(process.process)
        time.sleep(seconds)
        memory = Memory()
        memory.size = C.sizeof(memory)
        checked(memory_info(process.process, C.byref(memory), memory.size))
        elapsed = time.perf_counter() - start
        cpu = (cpu_ticks(process.process) - before) / 10_000_000 / elapsed * 100
        print(f"Idle {elapsed:.1f}s on a 64 KiB note: {cpu:.3f}% of one core, "
              f"{memory.private_working / 2**20:.2f} MiB private working set, "
              f"{memory.private_commit / 2**20:.2f} MiB private commit")
        self.close(process, frame)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--cycles", type=int, default=100)
    parser.add_argument("--idle-seconds", type=float, default=5)
    parser.add_argument("--no-typing-trace", action="store_true", help="Omit synchronous per-character trace writes in the 60 s test")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--hotkey-only", action="store_true")
    mode.add_argument("--recovery-only", action="store_true")
    mode.add_argument("--durability-only", action="store_true")
    mode.add_argument("--session-only", action="store_true")
    mode.add_argument("--large-note-only", action="store_true")
    mode.add_argument("--surface-only", action="store_true")
    mode.add_argument("--performance-only", action="store_true")
    args = parser.parse_args()
    if args.cycles < 1 or args.idle_seconds <= 0:
        parser.error("Both --cycles and --idle-seconds must be positive")
    if args.performance_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.performance(trace_typing=not args.no_typing_trace)
        return
    if args.surface_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.writing_surface()
        return
    if args.session_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.find_and_recover()
        print("Find, wraparound and revision conflict recovery passed.")
        return
    if args.large_note_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.large_note()
            report_large_note(test.trace)
        return
    if args.hotkey_only:
        with Harness(args.executable.resolve(), args.evidence.resolve(), interactive_station=True) as test:
            test.hotkey_conflict()
        print("Quick Note launch and capture passed with the default hotkey occupied.")
        return
    if args.recovery_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.recovery_copy()
        print("Denied Inbox directory, Save Copy, and Retry passed.")
        return
    if args.durability_only:
        with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
            test.durable_editor()
        print("Live migration, scroll anchors, repeated edits, undo, redo, composition, and reopen passed.")
        return
    with Harness(args.executable.resolve(), args.evidence.resolve()) as test:
        test.capture_cycles(args.cycles)
        test.simultaneous()
        test.locked_write()
        test.newer_edit_during_save()
        test.denied_directory()
        test.title()
        test.unnamed()
        test.idle(args.idle_seconds)
        rank = math.ceil(0.95 * len(test.samples)) - 1
        paste, commit = (sorted(series)[rank] for series in zip(*test.samples))
        print(f"{len(test.samples)} capture/close/reopen cycles passed. Local warm p95 "
              f"paste {paste:.1f} ms / first acknowledged commit {commit:.1f} ms.")


if __name__ == "__main__":
    main()
