"""Phase Six native dialog, snapshot, publication and export budget checks."""
from contextlib import closing
import csv
import sys
import sqlite3
import time
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path
from capture import (Harness, EDITOR, C, W, user, send, post, checked, get_item, until, text, state, find_window,
                     dialog_controls, WM_COMMAND, WM_CLOSE, EM_SETSEL, EM_REPLACESEL)
from library_ui import dialog, choose, accept, prompt, set_text


def start(frame, fmt=0, mode=0, option=0, study=0, move=False):
    d = dialog(frame, 221, "Export from Paperly")
    until(lambda: send(get_item(d, 401), 0x146, 0, 0) == 3 and text(get_item(d, 414)), "initialized export options")
    choose(d, 401, mode)
    choose(d, 402, fmt)
    choose(d, 409, option)
    choose(d, 408, study)
    if fmt:
        set_text(get_item(d, 406), "Stories & <ideas>")
        set_text(get_item(d, 407), 'A "writer"')
        for control in ([410, 411] if option else [412]):
            send(get_item(d, control), 0xf1, 1, 0)
    if move:
        send(get_item(d, 403), 0x19e, 0, 0)
        send(d, WM_COMMAND, 405, 0)
    checked(post(d, WM_COMMAND, 1, 0))
    return until(lambda: find_window("#32770", "Paperly export"), "export preview window")


def ready(view, timeout=15):
    def check():
        if find_window("#32770", "Paperly export failed"):
            raise AssertionError("helper or snapshot failed")
        if not user.IsWindowEnabled(W.HWND(get_item(view, 1))):
            return False
        return any(x in text(get_item(view,421)) for x in ("UTF-8", "PDF preview", "Approximate"))
    until(check, "preview", timeout)
    return text(get_item(view, 421))


def save(view, dest, locked=False):
    if not locked:
        dest.unlink(missing_ok=True)
    picker = dialog(view, 1, "Save As")
    def field():
        warning = find_window("#32770", "Location is not available")
        if warning:
            post(warning, WM_CLOSE, 0, 0)
            return
        return next((c for c, name, ident in dialog_controls(picker)
                     if name == "Edit" and ident in (1001, 0x0480) and "Paperly" in text(c)), None)
    edit = until(field, "Save As name", 12)
    path = C.create_unicode_buffer(str(dest))
    send(edit, EM_SETSEL, 0, -1)
    send(edit, EM_REPLACESEL, 1, C.addressof(path))
    checked(post(get_item(picker, 1), 0xf5, 0, 0))
    if locked:
        confirm = until(lambda: find_window("#32770", "Confirm replacement"), "replace")
        post(confirm, WM_COMMAND, 6, 0)
        failed = until(lambda: find_window("#32770", "Export still available"), "retained result")
        accept(failed, 2)
        return
    until(lambda: text(get_item(view, 421)).startswith("Saved to"), "published", 12)


def validate_epub(path, count):
    with zipfile.ZipFile(path) as z:
        raw = path.read_bytes()
        assert raw[:4] == b'PK\x03\x04' and raw[8:10] == raw[28:30] == bytes(2)
        assert raw[30:58] == b'mimetypeapplication/epub+zip' and z.testzip() is None
        assert z.namelist()[0] == 'mimetype'
        opf = ET.fromstring(z.read('book.opf'))
        items = {n.get("id"): n.get("href") for n in opf.findall(".//{*}item")}
        spine = [items[i.get("idref")] for i in opf.findall(".//{*}itemref")]
        assert all(p in z.namelist() for p in items.values())
        for name in z.namelist():
            if name.endswith(('.xhtml', '.xml')):
                doc = ET.fromstring(z.read(name))
                for link in doc.findall('.//{*}a'):
                    target, anchor = link.get("href").split('#')
                    assert target in spine
                    assert ET.fromstring(z.read(target)).find(f".//*[@id='{anchor}']") is not None
        assert len(ET.fromstring(z.read("nav.xhtml")).findall(".//{*}a")) == count
        return "".join(z.read(name).decode().split("<body>",1)[1] for name in spine)


def journey(h):
    app = h.launch()
    f = h.frame(app)
    state(f, "New note")
    body = "First phrase\n\tpath::a\\b  e\u0301 नमस्ते 😃 مرحبا  \n\nFinal line\n"
    h.paste(f, body)
    v = start(f)
    assert "CRLF" in ready(v)
    assert text(get_item(v, 423)).count("First phrase") == 1
    out = h.evidence
    save(v, out/"single.txt")
    assert (out/"single.txt").read_bytes() == body.replace("\n","\r\n").encode()
    accept(v, 2)
    h.close(app, f)
    app = h.launch()
    f = h.frame(app)
    state(f, "Saved to Inbox")
    v = start(f, option=1)
    assert "LF" in ready(v)
    dest = out/"locked.txt"
    dest.write_bytes(b"previous")
    with dest.open("rb"):
        save(v, dest, locked=True)
        assert dest.read_bytes() == b"previous"
    save(v, out/"portable.txt")
    assert (out/"portable.txt").read_bytes() == body.encode()
    accept(v, 2)
    print("TXT reopen, LF/CRLF, lock and Save As passed", flush=True)
    editor = get_item(f, EDITOR)
    send(editor, EM_SETSEL, 0, 5)
    send(f, WM_COMMAND, 281, 0)
    send(f, WM_COMMAND, 251, 0)
    send(editor, EM_SETSEL, 15, 15)
    send(f, WM_COMMAND, 256, 0)
    prompt(f, 423, "Margin question", "Why <this> & that?")
    send(f, WM_COMMAND, 200, 0)
    state(f, "Saved to Inbox")
    send(f, WM_COMMAND, 410, 0)
    state(f, "New note")
    h.paste(f, "Second story\nPrinted code")
    for fmt, ext in [(2, "epub"), (1, "pdf")]:
        for mode in [0, 1]:
            v = start(f, fmt, mode, mode if fmt == 1 else 0, 1+mode, move=mode)
            label = ready(v)
            print(label, flush=True)
            root, = (h.library/"exports").glob("job-*")
            before = (root/"result").read_bytes()
            name = "book" if mode else "single"
            if fmt == 2:
                assert "Approximate" in label
                for i in [426, 427]:
                    send(get_item(v, i), 0xf5, 0, 0)
                if mode:
                    send(v, WM_COMMAND, 425, 0)
                    assert text(get_item(v, 423)).count("First phrase") == 1
            else:
                assert "PDF preview" in label
                if mode:
                    send(v, WM_COMMAND, 425, 0)
                    assert "Page 2" in ready(v)
                (out/(name+".page")).write_bytes((root/"page").read_bytes())
            dest = out/(name+"."+ext)
            save(v, dest)
            assert dest.read_bytes() == before
            if fmt == 2:
                markup = validate_epub(dest, 1+mode)
                if mode:
                    assert markup.count("Second story")==1 and markup.count("First")==1
                    assert markup.index("Second story") < markup.index("First")
                    assert "<strong>First</strong>" in markup and "<code>" in markup
                    assert "Why &lt;this&gt; &amp; that?" in markup
            accept(v, 2)
    v = start(f, mode=1)
    h.paste(f, "Changed while exporting")
    send(f, WM_COMMAND, 200, 0)
    state(f, "Saved to Inbox")
    ready(v)
    save(v, out/"book.txt")
    assert (out/"book.txt").read_text(encoding="utf8") == "First phrase\n\n"+body+"\n\nSecond story\n\nSecond story\nPrinted code"
    accept(v, 2)
    until(lambda: not any((h.library/"exports").iterdir()), "export workspace cleanup", 5)
    h.close(app, f)
    print("Export journey passed", flush=True)


# ---- U4: the Export sheet (chrome=new) ---------------------------------------------------------
SCOPE, FORMAT, PAPER, QUESTIONS = 430, 440, 450, 453
CARDS = {"pdf": 440, "epub": 441, "txt": 442}
READY = {"pdf": "PDF preview", "epub": "Approximate", "txt": "UTF-8"}


def panel(caption, seconds=12):
    """A Paperly.Sheet once it is shown."""
    def shown():
        handle = find_window("Paperly.Sheet", caption)
        return handle if handle and user.GetWindowLongW(W.HWND(handle), -16) & 0x10000000 else None
    return until(shown, caption, seconds)


def sheet_ready(view, fmt):
    def check():
        label = text(get_item(view, 421))
        assert "Couldn" not in label, label
        return READY[fmt] in label
    until(check, f"{fmt} preview", 30)
    return text(get_item(view, 421))


def click(view, control):
    send(get_item(view, control), 0xF5, 0, 0)


def sheet_open(frame, fmt, scope, *options):
    checked(post(frame, WM_COMMAND, 221, 0))
    view = panel("Export")
    click(view, SCOPE + scope)
    click(view, CARDS[fmt])
    for control in options:
        click(view, control)
    return view, sheet_ready(view, fmt)


def pick(view, dest):
    """Save, then type dest into the real Save As picker."""
    checked(post(view, WM_COMMAND, 1, 0))
    picker = until(lambda: find_window("#32770", "Save As"), "Save As", 12)
    def field():
        warning = find_window("#32770", "Location is not available")
        if warning:
            post(warning, WM_CLOSE, 0, 0)
            return None
        return next((c for c, name, ident in dialog_controls(picker)
                     if name == "Edit" and ident in (1001, 0x0480) and text(c)), None)
    edit = until(field, "Save As name", 12)
    path = C.create_unicode_buffer(str(dest))
    send(edit, EM_SETSEL, 0, -1)
    send(edit, EM_REPLACESEL, 1, C.addressof(path))
    checked(post(get_item(picker, 1), 0xf5, 0, 0))


def sheet_save(view, dest):
    dest.unlink(missing_ok=True)
    pick(view, dest)
    until(lambda: not user.IsWindow(W.HWND(view)), "sheet closes once saved", 15)


def sheet_journey(h):
    h.library.mkdir(parents=True, exist_ok=True)
    (h.library / "writing.ini").write_text("[Editor]\nchrome=new\nwelcomed=1\n", encoding="utf-16")
    out = h.evidence
    app = h.launch()
    f = h.frame(app)
    state(f, "New note")
    body = "First phrase\n\tpath::a\\b  e\u0301 नमस्ते 😃 مرحبا  \n\nFinal line\n"
    h.paste(f, body)
    # Export goes through the save barrier: the unsaved text is in the file.
    v, label = sheet_open(f, "txt", 0)
    assert "CRLF" in label and text(get_item(v, 423)).count("First phrase") == 1, label
    sheet_save(v, out / "single.txt")
    assert (out / "single.txt").read_bytes() == body.replace("\n", "\r\n").encode()

    # A sharing violation keeps the export; Try again publishes it once the file is free.
    dest = out / "locked.txt"
    dest.write_bytes(b"previous")
    v, label = sheet_open(f, "txt", 0, PAPER + 1)
    assert "LF" in label and "CRLF" not in label, label
    held = dest.open("rb")
    pick(v, dest)
    confirm = panel("Replace file")
    # The question is shown an instant before it blocks the sheet, both before the app takes more input.
    until(lambda: not user.IsWindowEnabled(W.HWND(v)), "the Export sheet waits for the question", 5)
    checked(post(confirm, WM_COMMAND, 6, 0))
    locked = panel("Export still available")
    assert not user.IsWindowEnabled(W.HWND(f)), "the window stays blocked under both sheets"
    assert dest.read_bytes() == b"previous"
    held.close()
    checked(post(locked, WM_COMMAND, 4, 0))
    until(lambda: not user.IsWindow(W.HWND(v)), "published after Try again", 15)
    assert dest.read_bytes() == body.encode()

    # Cancel stops the work, removes the staging folder and frees the window.
    v, _ = sheet_open(f, "pdf", 0)
    click(v, 411)
    accept(v, 2)
    until(lambda: not any((h.library / "exports").iterdir()), "staging removed", 5)
    until(lambda: user.IsWindowEnabled(W.HWND(f)), "window enabled again")
    print("Sheet: TXT bytes, LF, locked file, Try again and Cancel passed", flush=True)

    send(f, WM_COMMAND, 410, 0)
    state(f, "New note")
    h.paste(f, "Second story\nPrinted code")
    for fmt in ("epub", "pdf"):
        v, label = sheet_open(f, fmt, 2, QUESTIONS + 2)
        assert "of 2" in label if fmt == "epub" else "Page 1" in label, label
        set_text(get_item(v, 406), "Stories & <ideas>")
        sheet_ready(v, fmt)
        # Reorder by keyboard: Alt+Down on the first chapter. The library keeps its own order.
        chapters = get_item(v, 403)
        assert send(chapters, 0x1004, 0, 0) == 2, "two chapters"
        first = text(get_item(v, 423)) if fmt == "epub" else None
        post(chapters, 0x0201, 1, (10 << 16) | 200)
        post(chapters, 0x0202, 0, (10 << 16) | 200)
        until(lambda: send(chapters, 0x100C, -1, 1) == 0, "first chapter focused")
        post(chapters, 0x0104, 0x28, 0x20000001)
        until(lambda: send(chapters, 0x100C, -1, 1) == 1, "chapter moved down")
        label = sheet_ready(v, fmt)
        if fmt == "epub":
            assert text(get_item(v, 423)) != first, "the preview follows the new order"
            for control in (426, 427):
                click(v, control)
            click(v, 425)
            until(lambda: "Chapter 2 of 2" in text(get_item(v, 421)), "second chapter")
        else:
            click(v, 425)
            until(lambda: "Page 2" in text(get_item(v, 421)), "second page", 15)
        root, = (h.library / "exports").glob("job-*")
        rendered = (root / "result").read_bytes()
        dest = out / f"book.{fmt}"
        sheet_save(v, dest)
        assert dest.read_bytes() == rendered, "the file is the previewed render"
        if fmt == "epub":
            markup = validate_epub(dest, 2)
            assert markup.index("Second story") < markup.index("First phrase"), "exported in the sheet's order"
    until(lambda: not any((h.library / "exports").iterdir()), "staging removed", 5)
    h.close(app, f)
    print("Export sheet journey passed", flush=True)


if __name__ == "__main__":
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    runs = sys.argv[3:] or ["classic", "sheet"]
    for name in runs:
        with Harness(exe, evidence if name == "classic" else evidence / name) as harness:
            {"classic": journey, "sheet": sheet_journey}[name](harness)
