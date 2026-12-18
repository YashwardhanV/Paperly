"""Summarize durable evidence. Never infer a pass from a partial CSV or a dead test."""
import argparse
import csv
import json
from pathlib import Path
import time

import psutil

MIB = 2**20


def read(file):
    return json.loads(file.read_text(encoding='utf8'))


def describe(folder, scenario, live):
    complete = (folder/'complete.json').exists()
    done = complete and (folder/'summary.json').exists()
    status = 'Verified' if done else 'Running' if live else 'Incomplete'
    if scenario == 'soak':
        with (folder/'cycles.csv').open(newline='') as stream:
            rows = [r for r in csv.DictReader(stream) if None not in r.values()]
        if not rows:
            return status, 'Waiting for first sample'
        now = rows[-1]
        if done:
            summary = read(folder/'summary.json')
            if (float(now['elapsed']) < 28800 or len(rows) < 200 or len(rows) != summary['cycles']
                    or not summary['verified_after_close']):
                status = 'Incomplete'
        metrics = [f"{len(rows):,} cycles", f"{float(now['elapsed'])/3600:.3f} awake hours of 8",
                   f"{int(now['commit'])/MIB:.2f} MiB private commit"]
        if len(rows) >= 20:
            warm = rows[19]
            delta = int(now['commit'])-int(warm['commit'])
            metrics.append(f'{delta/MIB:+.2f} MiB since cycle 20')
            for name in ['handles','gdi','user']:
                metrics.append(f"{name.upper() if name != 'handles' else name} {warm[name]} → {now[name]}")
        if done:
            metrics.append('SQLite integrity and both note bodies verified after exit')
        return status, ', '.join(metrics)
    if done:
        summary = read(folder/'summary.json')
        if summary['seconds'] < (1800 if scenario == 'background' else 300):
            status = 'Incomplete'
        return status, (f"{summary['seconds']:.1f} s, {summary['cpu_percent']:.3f}% of one core, "
                        f"Quick Note dispatch {summary['quick_ms']:.2f} ms, both saved notes verified")
    path = folder/'idle.json'
    points = read(path) if path.exists() else {}
    elapsed = max((int(k[3:]) for k in points if k.startswith('at_')), default=0)
    return status, f'{elapsed} s sampled'


def publish(out, tracking):
    lines = ['# Paperly timed checks', '', time.strftime('Updated %Y-%m-%d %H:%M:%S %Z'), '',
             '| Test | Local status | Evidence |', '|---|---|---|']
    running = False
    failed = False
    hashes = set()
    for key, (path, proc) in tracking.items():
        hashes.add(read(path/'profile.json')['sha256']['Paperly.exe'])
        active = proc is not None and proc.is_running()
        status, detail = describe(path, key, active)
        running |= status == 'Running'
        failed |= status == 'Incomplete'
        lines.append(f'| [{key}]({path.name}/) | {status} | {detail} |')
    if len(hashes) != 1:
        raise ValueError('Timed checks belong to different builds')
    lines.extend(['', f'Editor SHA-256 `{hashes.pop()}`', '',
                  'These tests use isolated desktops. Physical reference qualification remains separate.', ''])
    tmp = out/'endurance.tmp'
    tmp.write_text('\n'.join(lines), encoding='utf8')
    tmp.replace(out/'endurance.md')
    return running, failed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('runs', nargs=3, metavar='FOLDER=PID', help='Idle, background and soak, in order. Use 0 offline.')
    args = parser.parse_args()
    tracking = {}
    for key, run in zip(('idle','background','soak'), args.runs):
        folder, pid = run.rsplit('=', 1)
        proc = psutil.Process(int(pid)) if int(pid) else None
        if proc and not any(x.endswith('efficiency.py') for x in proc.cmdline()):
            raise ValueError('Expected a running efficiency test')
        tracking[key] = args.root/folder, proc
    while True:
        running, failed = publish(args.root, tracking)
        if not running:
            raise SystemExit(int(failed))
        time.sleep(60)


if __name__ == '__main__':
    main()
