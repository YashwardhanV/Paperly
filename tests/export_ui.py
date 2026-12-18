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


if __name__ == "__main__":
    with Harness(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()) as harness:
        journey(harness)
