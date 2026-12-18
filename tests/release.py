"""Exercise a real setup without touching the user's Start menu or registration."""
import hashlib
import sqlite3
import subprocess
import sys
import time
import zipfile
from contextlib import closing
from pathlib import Path
from capture import (Harness, C, text, checked, dialog_controls, find_window, get_item, post,
                     send, state, until, EM_REPLACESEL, EM_SETSEL)
from library_ui import dialog, accept
from library_ui import seed


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def fingerprint(file):
    with closing(sqlite3.connect(file.as_uri() + '?mode=ro', uri=True)) as db:
        assert db.execute('pragma integrity_check').fetchall() == [('ok',)]
        counts = []
        data = hashlib.sha256()
        for table in ('notebooks', 'notes', 'blocks', 'anchors'):
            counts.append(db.execute(f'select count(*) from {table}').fetchone()[0])
            for row in db.execute(f'select * from {table} order by rowid'):
                data.update(repr(row).encode())
        assert counts[1] == 10000 and counts[-1] == 100
        return counts, data.hexdigest()


def picker(frame, path, restore=False):
    window = dialog(frame, 220 if restore else 219,
                    'Restore Paperly Backup' if restore else 'Back Up Paperly')
    # The shell recreates controls while initializing its namespace.
    time.sleep(0.8)
    edit = until(lambda: next((control for control, name, ident in dialog_controls(window)
                               if name == 'Edit' and ident in (1148, 1001, 0x480) and (restore or 'Paperly backup' in text(control))), None), 'file field', 15)
    until(lambda: get_item(window, 1), 'dialog button')
    value = C.create_unicode_buffer(str(path))
    send(edit, EM_SETSEL, 0, -1)
    send(edit, EM_REPLACESEL, 1, C.addressof(value))
    until(lambda: text(edit) == str(path), 'absolute filename')
    checked(post(get_item(window, 1), 0xf5, 0, 0))
    if restore:
        confirm = until(lambda: find_window('#32770', 'Restore Paperly Library'), 'restore confirmation')
        until(lambda: get_item(confirm, 6), 'Yes button')
        accept(confirm, 6)
    else:
        until(path.is_file, 'snapshot', 30)
        state(frame, 'Library backup saved')


def main(package, old, evidence):
    evidence.mkdir(parents=True)
    setup, = package.glob('*-Setup.exe')
    archive, = package.glob('*.zip')
    with zipfile.ZipFile(archive) as z:
        for file in (package/'stage').rglob('*'):
            if file.is_file():
                assert z.read(file.relative_to(package/'stage').as_posix()) == file.read_bytes()
    for entry in (package/'SHA256SUMS.txt').read_text().splitlines():
        expected, name = entry.split('  ', 1)
        assert digest(package/name) == expected.lower(), name
    print('ZIP contents and package hashes verified', flush=True)
    app = evidence/'installed app'
    exe = app/'Paperly.exe'
    menu = app/'menu'
    flags = ['/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART']
    def install(name):
        subprocess.run([setup, *flags, '/PaperlyLab=1', f'/DIR={app}',
                        f'/LOG={evidence/name}.log'], check=True, timeout=90)
        for file in (package/'stage').rglob('*'):
            if file.is_file() and file.name != 'Install-Paperly.ps1':
                assert digest(file) == digest(app/file.relative_to(package/'stage')), file
        subprocess.run(['powershell','-NoProfile','-Command', """
        $s=New-Object -ComObject WScript.Shell
        foreach($name in 'Paperly','Paperly Quick Note'){
            $link=$s.CreateShortcut((Join-Path $pwd ($name+'.lnk')))
            $a=if($name -eq 'Paperly'){''}else{'--quick'}
            if($link.TargetPath -ne (Join-Path (Split-Path $pwd) 'Paperly.exe') -or $link.Arguments -ne $a){exit 1}
        }"""], cwd=menu, check=True)
        print(name, digest(exe), flush=True)

    subprocess.run(['powershell','-NoProfile','-ExecutionPolicy','Bypass','-File',
                    old/'Install-Paperly.ps1','-InstallDirectory',app,'-StartMenuDirectory',menu], check=True)
    with Harness(exe, evidence/'profile') as h:
        seed(h)
        before = fingerprint(h.database)
        install('upgrade')
        proc = h.launch()
        frame = h.frame(proc)
        snapshot = evidence/'snapshot.sqlite3'
        picker(frame, snapshot)
        h.close(proc, frame)
        assert fingerprint(h.database) == before
        assert fingerprint(snapshot) == before
        prefs = h.library/'writing.ini'
        if not prefs.exists():
            prefs.write_text('[test]\nkeep=1\n')
        preserved = digest(prefs)
        uninstaller, = app.glob('unins*.exe')
        subprocess.run([uninstaller,*flags,f'/LOG={evidence}/remove.log'], check=True, timeout=90)
        for _ in range(100):
            if not uninstaller.exists():
                break
            time.sleep(.1)
        assert not [p for p in app.rglob('*') if p.is_file()]
        assert fingerprint(h.database) == before and digest(prefs) == preserved
        print('Uninstall preserved', before, flush=True)
        install('reinstall')
    with Harness(exe, evidence/'restored') as h:
        proc = h.launch()
        frame = h.frame(proc)
        state(frame, 'New note')
        picker(frame, snapshot, True)
        marker = h.library/'active-library'
        until(marker.exists, 'restore marker', 60)
        state(frame, 'Saved to Inbox')
        restored = h.library/marker.read_text()
        h.close(proc, frame)
        proc = h.launch()
        h.close(proc, h.frame(proc))
        assert fingerprint(restored) == before
        print('Restored into fresh profile', before, flush=True)
    for script, args in [('capture',['--durability-only']),('library_ui',['journey']),('export_ui',[]),
                         ('capture',['--cycles','3','--idle-seconds','2'])]:
        subprocess.run([sys.executable,'-X','utf8',Path(__file__).with_name(script+'.py'),exe,
                        evidence/(script+''.join(args)),*args],check=True)


if __name__ == '__main__':
    if not __debug__ or len(sys.argv)!=4:
        sys.exit('Use python tests/release.py PACKAGE PREVIOUS_STAGE FRESH_EVIDENCE')
    main(*(Path(p).resolve() for p in sys.argv[1:]))
