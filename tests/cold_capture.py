"""One process-cold Quick Note observation per boot. Never restarts Windows."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import time
import uuid

import psutil
from capture import EDITOR, SAVE, WM_COMMAND, WM_PASTE, Harness, get_item, logical, send, state, text
from efficiency import conditions, environment, sample, stats, write_json


def observe(exe, folder, profile, number):
    # Keep one synthetic library between reboots. Never recursively remove a
    # profile selected by a saved run file. Harness cleans only its own UUID.
    if not re.fullmatch(r'cold-[a-f0-9]{32}', profile):
        raise ValueError('Invalid cold-test profile')
    library = Path(os.environ['LOCALAPPDATA'])/'Paperly/test-profiles'/profile
    if number and not (library/'notes.sqlite3').is_file():
        raise RuntimeError('Missing prepared library')
    with Harness(exe, folder) as h:
        h.profile = profile
        value = f'Capture {number}\nहिंदी 📝\tend  \n'
        h.clipboard(value.replace('\n','\r\n'))
        start = time.perf_counter()
        app = h.launch(quick=True)
        f = h.frame(app)
        editor = get_item(f, EDITOR)
        send(editor, WM_PASTE, 0, 0)
        assert logical(text(editor)) == value
        ms = (time.perf_counter()-start)*1000
        counters = sample(app)
        send(f, WM_COMMAND, SAVE, 0)
        state(f, 'Saved to Inbox')
        h.close(app, f)
        app = h.launch()
        f = h.frame(app)
        state(f, 'Saved to Inbox')
        assert logical(text(get_item(f, EDITOR))) == value
        h.close(app, f)
    return dict(paste_ms=ms, ready=counters)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--prepare', action='store_true')
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit('Assertions required')
    exe, out = args.executable.resolve(), args.out.resolve()
    manifest = out/'series.json'
    if args.prepare:
        out.mkdir(parents=True)
        profile = 'cold-' + uuid.uuid4().hex
        first = observe(exe, out/'setup', profile, 0)
        data = dict(profile=profile, host=environment(exe), setup=first, observations=[])
    else:
        data = json.loads(manifest.read_text(encoding='utf8'))
        results = data['observations']
        boot = psutil.boot_time()
        previous = results[-1]['boot'] if results else data['host']['boot']
        if boot < previous + 5:
            raise SystemExit('Already used this boot. No observation recorded.')
        if any((p.info['name'] or '').lower() == 'paperly.exe' for p in psutil.process_iter(['name'])):
            raise SystemExit('Paperly already running. No observation recorded.')
        time.sleep(60)
        load = conditions()
        # Hash only AFTER measuring, so verification does not warm the executable.
        point = observe(exe, out/f'boot-{len(results)+1:02}', data['profile'], len(results)+1)
        if hashlib.sha256(exe.read_bytes()).hexdigest() != data['host']['sha256']['Paperly.exe']:
            raise SystemExit('Build changed. Start a separate series.')
        results.append(dict(boot=boot, conditions=load, **point))
        data['timing_ms'] = stats([r['paste_ms'] for r in results])
        data['minimum_samples_reached'] = len(results) >= 20
    write_json(manifest, data)
    print('Setup and reopen verified' if args.prepare else data['timing_ms'])


if __name__ == '__main__':
    main()
