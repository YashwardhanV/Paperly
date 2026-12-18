"""Windows Phase 7 qualification. Synthetic data only, on a private desktop."""
import argparse
from collections import Counter
from contextlib import closing
import csv
import hashlib
import json
import math
from pathlib import Path
import sqlite3
import subprocess
import time

import psutil
from capture import (C, W, EDITOR, STATUS, EM_SETSEL, EM_REPLACESEL, SAVE, DONE, WM_CHAR, WM_COMMAND,
                     Harness, Memory, checked, cpu_ticks, get_item, logical, memory_info,
                     send, state, text, until, user)
from library_ui import choose, focus, seed, set_text, wait_results
from motion_ui import TEST, find_child, resources, show

MIB = 2**20
ROOT = Path(__file__).resolve().parents[1]


def write_json(path, data):
    temp = path.with_suffix('.tmp')
    temp.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    temp.replace(path)


def environment(exe):
    # Record aggregate conditions, never window titles, paths or general process lists.
    system = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command', r"""
        [Console]::OutputEncoding = [Text.Encoding]::UTF8
        @{
            os = Get-CimInstance Win32_OperatingSystem | Select-Object Caption,BuildNumber,OSArchitecture
            cpu = Get-CimInstance Win32_Processor | Select-Object Name,NumberOfLogicalProcessors
            display = Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion,
                CurrentHorizontalResolution,CurrentVerticalResolution,CurrentRefreshRate
            power = powercfg /getactivescheme
            disks = Get-CimInstance Win32_DiskDrive | Select-Object Index,Model
            volumes = Get-CimInstance Win32_LogicalDiskToPartition | ForEach-Object {
                "$($_.Dependent.DeviceID) $($_.Antecedent.DeviceID)"
            }
        } | ConvertTo-Json -Depth 4"""], encoding='utf8')
    files = [exe, *sorted((exe.parent/'export').glob('*.exe')), *sorted((ROOT/'deps').glob('*.zip')),
             ROOT/'deps/fonts.sha256', ROOT/'tests/library_ui.py', ROOT/'tests/export_budget.py']
    return dict(json.loads(system), boot=psutil.boot_time(), dpi=user.GetDpiForSystem(),
                total_ram=psutil.virtual_memory().total, corpus='paperly-7-v1',
                sha256={f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in files},
                **conditions())


def conditions():
    load = Counter()
    for proc in psutil.process_iter(['name']):
        name = (proc.info['name'] or '').lower()
        if name in ('chrome.exe','claude.exe','chatgpt.exe','msmpeng.exe','narrator.exe','nvda.exe'):
            load[name] += 1
    return dict(time=time.time(), available=psutil.virtual_memory().available,
                background=load, cpu_percent=psutil.cpu_percent(.2))


class Counters:
    """OS-wide disk page reads and per-process GPU allocation on WDDM systems."""
    def __init__(self):
        self.pdh = C.WinDLL('pdh')
        self.query, self.gpu, self.reads = W.HANDLE(), W.HANDLE(), W.HANDLE()
        if self.pdh.PdhOpenQueryW(None, 0, C.byref(self.query)):
            return
        for path, ref in [(r'\GPU Process Memory(*)\Total Committed', self.gpu),
                          (r'\Memory\Page Reads/sec', self.reads)]:
            self.pdh.PdhAddEnglishCounterW(self.query, path, 0, C.byref(ref))
        self.pdh.PdhCollectQueryData(self.query)

    def sample(self, pid):
        class Value(C.Structure):
            _fields_ = [('status', W.DWORD), ('value', C.c_longlong)]
        class Item(C.Structure):
            _fields_ = [('name', W.LPWSTR), ('counter', Value)]
        result = dict(system_page_reads=None, gpu_commit=None)
        if not self.query or self.pdh.PdhCollectQueryData(self.query):
            return result
        value = Value()
        if self.reads and not self.pdh.PdhGetFormattedCounterValue(self.reads, 0x400, None, C.byref(value)):
            if value.status <= 1:
                result['system_page_reads'] = value.value
        if self.gpu:
            size, count = W.DWORD(), W.DWORD()
            read = self.pdh.PdhGetFormattedCounterArrayW
            read(self.gpu, 0x400, C.byref(size), C.byref(count), None)
            if size.value:
                block = C.create_string_buffer(size.value)
                if not read(self.gpu, 0x400, C.byref(size), C.byref(count), block):
                    items = C.cast(block, C.POINTER(Item))[:count.value]
                    result['gpu_commit'] = sum(x.counter.value for x in items
                        if x.name.startswith(f'pid_{pid}_') and x.counter.status <= 1)
        return result

    def close(self):
        if self.query:
            self.pdh.PdhCloseQuery(self.query)


def sample(app):
    m = Memory()
    m.size = C.sizeof(m)
    checked(memory_info(app.process, C.byref(m), m.size))
    p = psutil.Process(app.pid)
    io = p.io_counters()
    return dict(commit=m.private_commit, resident=m.private_working, working=m.working,
                peak_commit=m.peak_pagefile, peak_working=m.peak_working, faults=m.faults,
                cpu_ms=cpu_ticks(app.process)/10000, reads=io.read_count, read_bytes=io.read_bytes,
                writes=io.write_count, write_bytes=io.write_bytes, handles=p.num_handles(),
                threads=p.num_threads(), gdi=resources(app.process, 0), user=resources(app.process, 1),
                available=psutil.virtual_memory().available)


def stats(series):
    values = sorted(series)
    return dict(n=len(values), median=values[math.ceil(.5*len(values))-1],
                p95=values[math.ceil(.95*len(values))-1], maximum=values[-1])


def awake():
    # Sleep and hibernation must not qualify as time spent running the test.
    ticks = C.c_ulonglong()
    checked(C.windll.kernel32.QueryUnbiasedInterruptTime(C.byref(ticks)))
    return ticks.value / 1e7


def document(db, note):
    return '\n'.join(r[0] for r in db.execute(
        'SELECT text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key,id', (note,)))


def idle(h, background, seconds):
    app = h.launch(trace=False)
    frame = h.frame(app)
    state(frame, 'New note')
    editor = get_item(frame, EDITOR)
    points = {'shell': sample(app)}
    fixture = ('Paperly sample!\n' * 4096)
    # Seed through a native edit without touching the system clipboard.
    buf = C.create_unicode_buffer(fixture.replace('\n', '\r\n'))
    send(editor, EM_REPLACESEL, 1, C.addressof(buf))
    assert logical(text(editor)) == fixture
    send(frame, WM_COMMAND, SAVE, 0)
    state(frame, 'Saved to Inbox')
    wait_results(frame, 1)
    points['saved_with_history'] = sample(app)
    h.close(app, frame)
    app = h.launch(trace=False)
    frame = h.frame(app)
    state(frame, 'Saved to Inbox')
    wait_results(frame, 1)
    editor = get_item(frame, EDITOR)
    assert logical(text(editor)) == fixture
    points['reopened'] = sample(app)
    if background:
        show(frame, 6)
    start = awake()
    while awake()-start < seconds:
        time.sleep(min(30, max(0, seconds-(awake()-start))))
        points[f'at_{round(awake()-start)}'] = sample(app)
        write_json(h.evidence/'idle.json', points)
    elapsed = awake()-start
    last = sample(app)
    cpu = (last['cpu_ms']-points['reopened']['cpu_ms'])/(elapsed*10)
    begin = time.perf_counter()
    send(frame, 0x312, 1, 0)
    until(lambda: text(frame) == 'Quick Note - Paperly', 'hotkey after idle')
    send(editor, WM_CHAR, ord('Y'), 1)
    assert text(editor) == 'Y'
    quick = (time.perf_counter()-begin)*1000
    send(frame, WM_COMMAND, DONE, 0)
    until(lambda: text(frame) == 'Paperly' and logical(text(editor)) == fixture, 'return to normal')
    h.close(app, frame)
    with closing(sqlite3.connect(h.database)) as db:
        assert db.execute("SELECT count(*) FROM notes").fetchone() == (2,)
        assert document(db, 1) == fixture and document(db, 2) == 'Y'
    report = dict(seconds=elapsed, cpu_percent=cpu, quick_ms=quick, final=last)
    print(report)
    write_json(h.evidence/'summary.json', report)
    if not background:
        assert cpu < .2 and last['commit'] <= 80*MIB and last['resident'] <= 50*MIB


def cycles(h, mode, seconds):
    seed(h)
    app = h.launch(trace=not seconds)
    frame = h.frame(app)
    state(frame, 'Saved to Inbox')
    wait_results(frame, 50)
    editor, search = get_item(frame, EDITOR), get_item(frame, 402)
    choose(frame, 404, 2)  # A saved note also derives its title from the first line.
    send(frame, WM_COMMAND, 293 if mode == 'off' else 291, 0)
    with closing(sqlite3.connect(h.database)) as db:
        expected = {i: document(db, i) for i in (1, 2)}
    assert all(len(x.encode()) == 65536 for x in expected.values())
    origin = awake()
    steps, latencies = [], []
    with closing(Counters()) as counters, (h.evidence/'cycles.csv').open('w', newline='') as out:
        while len(steps) < 200 or steps[-1]['elapsed'] < seconds:
            step = len(steps) + 1
            target = 1 + (step-1) % 2
            begin = time.perf_counter()
            send(frame, WM_COMMAND, 400, 0)
            term = f'Switch{target}'
            set_text(search, term)
            wait_results(frame, 1)
            assert term in text(get_item(frame, 408))
            if mode == 'pressure':
                send(frame, TEST, 1, 0)
            opened = time.perf_counter()
            send(frame, WM_COMMAND, 409, 0)
            until(lambda: text(get_item(frame, STATUS)) == 'Saved to Inbox' and focus(app) == editor,
                  'editable destination')
            ready = time.perf_counter()
            assert logical(text(editor)) == expected[target], step
            if mode != 'full':
                assert not find_child(frame, None, 'Paperly.Motion', None)
            # Replace one ASCII unit, preserving both the search token and exact fixture size.
            send(editor, EM_SETSEL, 8, 9)
            char = chr(65 + ((step-1)//2) % 26)
            start = time.perf_counter()
            send(editor, WM_CHAR, ord(char), 1)
            latency = (time.perf_counter() - start)*1000
            latencies.append(latency)
            expected[target] = expected[target][:8] + char + expected[target][9:]
            assert logical(text(editor)) == expected[target], step
            send(frame, WM_COMMAND, SAVE, 0)
            state(frame, 'Saved to Inbox')
            wait_results(frame, 1)
            until(lambda: not find_child(frame, None, 'Paperly.Motion', None), 'released overlay')
            if seconds:
                time.sleep(max(0, min(10, origin+seconds-awake())))
            row = dict(step=step, elapsed=awake()-origin, target=target,
                       search_ms=(opened-begin)*1000, switch_ms=(ready-opened)*1000,
                       input_ms=latency, **sample(app), **counters.sample(app.pid))
            if step == 1:
                writer = csv.DictWriter(out, fieldnames=row)
                writer.writeheader()
            writer.writerow(row)
            out.flush()
            steps.append(row)
            if step % 20 == 0 or step == 1:
                print(step, round(row['elapsed'], 1), row['commit'], row['handles'], flush=True)
    h.close(app, frame)
    with closing(sqlite3.connect(h.database)) as db:
        assert db.execute('PRAGMA quick_check').fetchone() == ('ok',)
        assert all(document(db, i) == content for i, content in expected.items())
    delta = {k: steps[199][k]-steps[19][k] for k in ('commit','handles','gdi','user','threads')}
    summary = dict(mode=mode, seconds=steps[-1]['elapsed'], cycles=len(steps),
                   delta_20_200=delta, dispatch_ms=stats(latencies), verified_after_close=True,
                   final=steps[-1], warm=steps[19])
    print(summary)
    write_json(h.evidence/'summary.json', summary)
    assert delta['commit'] <= 5*MIB, delta
    assert steps[-1]['commit'] - steps[19]['commit'] <= 5*MIB, summary
    for name in ('handles', 'gdi', 'user'):
        assert steps[-1][name] <= steps[19][name] + 2, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('scenario', choices=['full', 'off', 'pressure', 'soak', 'idle', 'background'])
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit('Assertions required')
    exe, out = args.executable.resolve(), args.output.resolve()
    out.mkdir(parents=True)
    write_json(out/'profile.json', environment(exe))
    with Harness(exe, out, clipboard_free=True) as h:
        if args.scenario in ('idle','background'):
            idle(h, args.scenario == 'background', 1800 if args.scenario == 'background' else 300)
        else:
            cycles(h, 'full' if args.scenario == 'soak' else args.scenario, 28800 if args.scenario == 'soak' else 0)
    write_json(out/'complete.json', conditions())


if __name__ == '__main__':
    main()
