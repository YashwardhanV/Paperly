"""Shared helpers for the chrome=new journeys (U1, U2): read owner-data list rows the way
Narrator does, press keys with modifiers, read MSAA names and roles, and seed a small
library. Synthetic data only."""

import ctypes as C
from ctypes import wintypes as W
from contextlib import closing, contextmanager
import sqlite3
import time

from capture import (EDITOR, STATUS, WM_COMMAND, WM_KEYDOWN, bind, checked, get_item, post, send, state, text,
                     until, user, window, window_pid)

# Per-monitor aware, so coordinates read from the app's windows are physical pixels, as the app sees them.
C.windll.user32.SetProcessDpiAwarenessContext(C.c_void_p(-4))
kernel = C.WinDLL("kernel32", use_last_error=True)
oleacc = C.WinDLL("oleacc")
ole32 = C.WinDLL("ole32")
oleaut = C.WinDLL("oleaut32")

alloc_ex = bind(kernel, "VirtualAllocEx", C.c_void_p, W.HANDLE, C.c_void_p, C.c_size_t, W.DWORD, W.DWORD)
free_ex = bind(kernel, "VirtualFreeEx", W.BOOL, W.HANDLE, C.c_void_p, C.c_size_t, W.DWORD)
write_memory = bind(kernel, "WriteProcessMemory", W.BOOL, W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t,
                    C.POINTER(C.c_size_t))
read_memory = bind(kernel, "ReadProcessMemory", W.BOOL, W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t,
                   C.POINTER(C.c_size_t))
attach_input = bind(user, "AttachThreadInput", W.BOOL, W.DWORD, W.DWORD, W.BOOL)
get_keys = bind(user, "GetKeyboardState", W.BOOL, C.POINTER(C.c_ubyte))
set_keys = bind(user, "SetKeyboardState", W.BOOL, C.POINTER(C.c_ubyte))
current_thread = bind(kernel, "GetCurrentThreadId", W.DWORD)
window_visible = bind(user, "IsWindowVisible", W.BOOL, window)
window_rect = bind(user, "GetWindowRect", W.BOOL, window, C.POINTER(W.RECT))
find_child = bind(user, "FindWindowExW", window, window, window, W.LPCWSTR, W.LPCWSTR)
window_long = bind(user, "GetWindowLongW", C.c_long, window, C.c_int)
get_menu = bind(user, "GetMenu", W.HANDLE, window)
object_from_window = bind(oleacc, "AccessibleObjectFromWindow", C.c_long, window, W.DWORD, C.c_void_p,
                          C.POINTER(C.c_void_p))
free_string = bind(oleaut, "SysFreeString", None, C.c_void_p)
_com = []

LVM_GETITEMCOUNT, LVM_GETNEXTITEM, LVM_GETITEMTEXTW, LVM_GETTOPINDEX = 0x1004, 0x100C, 0x1073, 0x1027
LVNI_FOCUSED, LVNI_SELECTED = 1, 2
VK_RETURN, VK_ESCAPE, VK_END, VK_HOME, VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN = 13, 27, 35, 36, 37, 38, 39, 40
VK_DELETE, VK_F2, VK_TAB, VK_NEXT = 46, 113, 9, 34
ROLE_SYSTEM_LIST, ROLE_SYSTEM_TEXT, ROLE_SYSTEM_ALERT, ROLE_SYSTEM_DIALOG = 0x21, 0x2A, 0x08, 0x12

# Command identifiers (src/win/commands.h).
SEARCH_LIBRARY, INBOX, FIND = 400, 203, 223
PALETTE, COMMAND_PALETTE, CLOSE_FIND = 246, 247, 248
OPEN_HIT, NEW_PAGE, RENAME_PAGE, MOVE_PAGE = 409, 410, 414, 415
ROW_OPEN, ROW_RENAME, ROW_MOVE, ROW_TRASH, ROW_RESTORE, ROW_PURGE, ROW_UP, ROW_DOWN = range(440, 448)
UNDO_TRASH = 452
LIGHT_THEME, DARK_THEME = 227, 228
PALETTE_QUERY, PALETTE_LIST, PALETTE_FOOTER = 1, 2, 3
LIBRARY_SIDEBAR, LIBRARY_NOTES = 1, 2


class LVItem(C.Structure):
    _fields_ = [("mask", W.UINT), ("iItem", C.c_int), ("iSubItem", C.c_int), ("state", W.UINT),
                ("stateMask", W.UINT), ("pszText", C.c_void_p), ("cchTextMax", C.c_int), ("iImage", C.c_int),
                ("lParam", W.LPARAM), ("iIndent", C.c_int), ("iGroupId", C.c_int), ("cColumns", W.UINT),
                ("puColumns", C.c_void_p), ("piColFmt", C.c_void_p), ("iGroup", C.c_int)]


class Variant(C.Structure):
    _fields_ = [("vt", W.USHORT), ("r1", W.USHORT), ("r2", W.USHORT), ("r3", W.USHORT),
                ("value", C.c_longlong), ("extra", C.c_void_p)]


def modern(h, welcomed=True):
    """Turns on chrome=new for this test profile, past its first-run sheet."""
    h.library.mkdir(parents=True, exist_ok=True)
    (h.library / "writing.ini").write_text("[Editor]\nchrome=new\n" + "welcomed=1\n" * welcomed, encoding="utf-16")


def count(control):
    return send(control, LVM_GETITEMCOUNT, 0, 0)


def selected(control):
    return send(control, LVM_GETNEXTITEM, -1, LVNI_SELECTED)


def row_text(process, control, index):
    """The row's text as a screen reader gets it: LVM_GETITEMTEXT, which for an owner-data
    list asks the owner through LVN_GETDISPINFO."""
    size = 1024
    item_size = C.sizeof(LVItem)
    remote = checked(alloc_ex(process.process, None, item_size + size * 2, 0x3000, 0x04))
    try:
        item = LVItem(iSubItem=0, pszText=remote + item_size, cchTextMax=size)
        checked(write_memory(process.process, remote, C.byref(item), item_size, None))
        length = send(control, LVM_GETITEMTEXTW, index, remote)
        buffer = C.create_unicode_buffer(size)
        checked(read_memory(process.process, remote + item_size, buffer, size * 2, None))
        return buffer.value[:length]
    finally:
        free_ex(process.process, remote, 0, 0x8000)


def rows(process, control):
    return [row_text(process, control, i) for i in range(count(control))]


def ui_thread(frame):
    return window_pid(frame, None)


@contextmanager
def modifiers(frame, ctrl=False, shift=False, alt=False):
    """Holds Ctrl, Shift or Alt for the app's UI thread, so GetKeyState sees them for posted keys.
    The harness thread shares the app's desktop, so their input states can be attached."""
    me, app = current_thread(), ui_thread(frame)
    checked(attach_input(me, app, True))
    keys = (C.c_ubyte * 256)()
    try:
        checked(get_keys(keys))
        for vk, held in ((0x11, ctrl), (0xA2, ctrl), (0x10, shift), (0xA0, shift), (0x12, alt), (0xA4, alt)):
            keys[vk] = 0x80 if held else 0
        checked(set_keys(keys))
        yield
    finally:
        for vk in (0x11, 0xA2, 0x10, 0xA0, 0x12, 0xA4):
            keys[vk] = 0
        set_keys(keys)
        attach_input(me, app, False)


def press(target, vk):
    checked(post(target, WM_KEYDOWN, vk, 1))


def press_held(frame, target, vk, done, info, ctrl=False, shift=False, alt=False):
    """Presses vk with modifiers held until done() reports the effect."""
    with modifiers(frame, ctrl, shift, alt):
        press(target, vk)
        return until(done, info, 10)


def accessible(control, child=0):
    """(name, role) from the control's MSAA client object, as Narrator's MSAA bridge reads it."""
    if not _com:
        # Multithreaded, so COM makes no window: the harness thread has already moved desktops.
        _com.append(ole32.CoInitializeEx(None, 0))
    # IID_IAccessible {618736E0-3C3D-11CF-810C-00AA00389B71}: the first three fields are little-endian.
    raw = bytes.fromhex("618736E0" "3C3D" "11CF" "810C00AA00389B71")
    iid = (C.c_ubyte * 16).from_buffer_copy(raw[0:4][::-1] + raw[4:6][::-1] + raw[6:8][::-1] + raw[8:])
    pointer = C.c_void_p()
    assert object_from_window(control, 0xFFFFFFFC, C.byref(iid), C.byref(pointer)) == 0, "AccessibleObjectFromWindow"
    table = C.cast(C.cast(pointer, C.POINTER(C.c_void_p))[0], C.POINTER(C.c_void_p))
    name_call = C.WINFUNCTYPE(C.c_long, C.c_void_p, Variant, C.POINTER(C.c_void_p))(table[10])
    role_call = C.WINFUNCTYPE(C.c_long, C.c_void_p, Variant, C.POINTER(Variant))(table[13])
    release = C.WINFUNCTYPE(C.c_ulong, C.c_void_p)(table[2])
    who = Variant(vt=3, value=child)
    try:
        name = C.c_void_p()
        name_call(pointer, who, C.byref(name))
        value = C.wstring_at(name.value) if name.value else ""
        if name.value:
            free_string(name)
        role = Variant()
        role_call(pointer, who, C.byref(role))
        return value, role.value if role.vt == 3 else None
    finally:
        release(pointer)


def marks(h, prefix):
    """Trace marks with this prefix, in the order the app wrote them."""
    found = []
    for line in h.trace.read_text(encoding="utf-8").splitlines()[1:]:
        parts = line.split(",", 2)
        if len(parts) == 3 and parts[2].startswith(prefix):
            found.append((int(parts[1]), parts[2]))
    return found


def editable(frame, process, focus, start=None):
    """True once the editor holds the note, has focus and the footer says it is saved. Since U3
    chrome=new says just "Saved"; classic still says "Saved to Inbox"."""
    editor = get_item(frame, EDITOR)
    value = text(editor)
    return (not start or value.startswith(start)) and "Saved" in text(get_item(frame, STATUS)) and \
        focus(process) == editor


def problem(frame):
    """What the banner above the paper says (U7), or "" while there is none. Asks for WS_VISIBLE itself:
    on the private station IsWindowVisible is always false."""
    found = find_child(frame, None, "Paperly.Banner", None)
    return text(get_item(found, 1)) + " " + text(get_item(found, 2)) if found and window_long(found, -16) & 0x10000000 else ""


def command(frame, number):
    send(frame, WM_COMMAND, number, 0)


STUDY = [
    (2, "Collections Framework", ["Collections Framework",
     "List, Set and Map are the core interfaces. ArrayList keeps order and allows duplicates; HashSet does not.",
     "Iterators let you walk any collection."], 1, 2, 0),
    (2, "Generics", ["Generics", "Type parameters such as <T> let one class work with many types.",
     "Wildcards: ? extends T and ? super T."], 0, 1, 20),
    (2, "Streams and lambdas", ["Streams and lambdas", "map, filter and reduce chain operations.", ""], 0, 0, 40),
    (3, "Cell structure", ["Cell structure", "The nucleus holds DNA; mitochondria make ATP.", ""], 2, 0, 60),
    (3, "Photosynthesis", ["Photosynthesis", "Light reactions make ATP and NADPH.", ""], 0, 3, 80),
    (1, "Shopping", ["Shopping", "Bread, milk, coffee beans.", ""], 0, 0, 100),
]


def seed_study(h, launch_first=True):
    """Two notebooks and six notes with ribbons, questions and revision dates. The first note
    is edited now, so its date reads 'today'."""
    if launch_first:
        app = h.launch()
        frame = h.frame(app)
        state(frame, "New note")
        h.close(app, frame)
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("PRAGMA foreign_keys=ON")
        db.execute("BEGIN")
        db.execute("INSERT INTO notebooks(id,title,sort_key,appearance) VALUES(2,'Java Notes',2048,'0111')")
        db.execute("INSERT INTO notebooks(id,title,sort_key,appearance) VALUES(3,'Biology',3072,'0211')")
        for n, (book, title, blocks, ribbons, questions, hours) in enumerate(STUDY, start=10):
            db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                          VALUES(?,?,?,?,1,'seed',?,?)""", (n, book, f"seed-{n}", title, 100 - n, 1024 * n))
            base = n * 100
            db.executemany("INSERT INTO blocks(id,note_id,sort_key,text_utf8) VALUES(?,?,?,?)",
                           [(base + j, n, (j + 1) * 1024, line) for j, line in enumerate(blocks)])
            db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) "
                       "VALUES(?,?,0,?,0)", (n, base, base))
            ordinal = 0
            for question, total in ((0, ribbons), (1, questions)):
                for _ in range(total):
                    db.execute("INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context) VALUES(?,?,?,0,?,?,'')",
                               (n, ordinal, base + 1, question, "Why?" if question else "Mark"))
                    ordinal += 1
            db.execute("""INSERT INTO revisions(note_id,revision,created_utc,title,body_utf8,caret_u16,first_visible_u16,
                          legacy_first_visible_line,block_ids,spans) VALUES(?,1,datetime('now',?),?,?,0,0,0,'','')""",
                       (n, f"-{hours} hours", title, "\n".join(blocks)))
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id>=10")
        db.commit()


def wait_idle(seconds=0.15):
    time.sleep(seconds)
