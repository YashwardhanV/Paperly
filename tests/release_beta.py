"""Setup of a 0.9.0 beta, isolated: the choice of interface, and an upgrade from 0.8.0 with notes.
Usage: release_beta.py NEW-Setup.exe OLD-STAGE fresh-evidence"""

from contextlib import closing
from pathlib import Path
import sqlite3
import subprocess
import sys

from capture import EDITOR, WM_CHAR, Harness, get_item, send, state, text, until

FLAGS = ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/PaperlyLab=1"]


def setup(exe, app, local=None, *more):
    subprocess.run([exe, *FLAGS, f"/DIR={app}", *([f"/PaperlyLocal={local}"] if local else []), *more], check=True, timeout=120)


def chrome(ini):
    if not ini.is_file():
        return None
    raw = ini.read_bytes()
    value = raw.decode("utf-16" if raw[:2] == b"\xff\xfe" else "ascii").replace(" ", "")
    return next((line[7:] for line in value.splitlines() if line.startswith("chrome=")), None)


def choice(exe, evidence):
    # A new PC: the folder is made and the new interface is on.
    fresh = evidence / "fresh"
    fresh.mkdir()
    setup(exe, evidence / "app", fresh)
    assert chrome(fresh / "Paperly/writing.ini") == "new", "on for a new PC"
    # Unticked: nothing is written.
    plain = evidence / "plain"
    plain.mkdir()
    setup(exe, evidence / "app-plain", plain, "/TASKS=")
    assert not list(plain.iterdir()), "unticked leaves settings alone"
    # An older library keeps its folder and its other settings.
    older = evidence / "older"
    (older / "Pagewren").mkdir(parents=True)
    (older / "Pagewren/notes.sqlite3").touch()
    (older / "Pagewren/writing.ini").write_text("[Editor]\nchrome=classic\nzoom=120\n", encoding="utf-16")
    setup(exe, evidence / "app-older", older)
    assert chrome(older / "Pagewren/writing.ini") == "new" and not (older / "Paperly").exists()
    assert "zoom=120" in (older / "Pagewren/writing.ini").read_text(encoding="utf-16"), "other settings stay"
    # Uninstalling keeps the settings.
    subprocess.run([evidence / "app/unins000.exe", *FLAGS[:3]], check=True, timeout=120)
    assert (fresh / "Paperly/writing.ini").is_file()
    print("Interface choice: on for a new PC, off when unticked, right folder for an older library, kept on uninstall")


def words(database):
    with closing(sqlite3.connect(database)) as db:
        assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        return (db.execute("PRAGMA user_version").fetchone()[0],
                db.execute("SELECT b.note_id,b.text_utf8,n.notebook_id,n.derived_title FROM blocks b JOIN notes n ON n.id=b.note_id ORDER BY b.id").fetchall(),
                db.execute("SELECT id,title FROM notebooks ORDER BY id").fetchall())


def upgrade(exe, old, evidence):
    with Harness(old / "Paperly.exe", evidence / "upgrade") as h:
        app = h.launch()
        frame = h.frame(app)
        state(frame, "New note")
        h.close(app, frame)
        with closing(sqlite3.connect(h.database)) as db, db:
            for number in range(2, 40):
                db.execute("INSERT INTO notebooks(title,sort_key,appearance) SELECT ?,?,appearance FROM notebooks WHERE id=1",
                           (f"Notebook {number}", number * 1024))
        app = h.launch()
        frame = h.frame(app)
        state(frame, "New note")
        for letter in "Written in 0.8.0":
            send(get_item(frame, EDITOR), WM_CHAR, ord(letter), 1)
        state(frame, "Saved to Inbox")
        h.close(app, frame)
        before = words(h.database)
        assert before[0] == 5 and any("Written in 0.8.0" in row[1] for row in before[1]), before
        setup(exe, evidence / "upgraded")
        # The interface Setup turns on.
        ini = h.library / "writing.ini"
        kept = ini.read_text(encoding="utf-16") if ini.read_bytes()[:2] == b"\xff\xfe" else ini.read_text()
        ini.write_text(kept.replace("[Editor]", "[Editor]\nchrome=new", 1) if "[Editor]" in kept else kept + "\n[Editor]\nchrome=new\n", encoding="utf-16")
        h.executable = evidence / "upgraded/Paperly.exe"
        app = h.launch()
        frame = h.frame(app)
        until(lambda: text(get_item(frame, EDITOR)) == "Written in 0.8.0", "the 0.8.0 note", 30)
        h.close(app, frame)
        after = words(h.database)
        assert after[0] == 6 and after[1:] == before[1:], "same notes and notebooks"
        assert words(h.database.with_name("notes.sqlite3.v5-backup")) == before, "the backup is the 0.8.0 library"
    print("0.8.0 to 0.9.0: notes and notebooks are the same, and the v5 backup matches")


if __name__ == "__main__":
    if not __debug__ or len(sys.argv) != 4:
        sys.exit(__doc__)
    exe, old, evidence = (Path(p).resolve() for p in sys.argv[1:])
    evidence.mkdir(parents=True)
    choice(exe, evidence)
    upgrade(exe, old, evidence)
