"""Run Phase 7's bounded Windows matrix on a staged/installed x64 build."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import sys

from efficiency import ROOT, MIB, conditions, environment, stats, write_json
from verify_x64 import verify_machine


def rows(path):
    with path.open(encoding='utf8', newline='') as stream:
        return list(csv.DictReader(stream))


def summarize(folder):
    times = rows(folder/'library/benchmark/library-times.csv')
    hits = [r for r in times if r['scenario'] == 'indexed']
    samples = dict(first_indexed=[float(hits[0]['ms'])],
                   indexed=[float(r['ms']) for r in hits[1:]],
                   broad=[float(r['ms']) for r in hits[1:] if r['key'] == 'Common'],
                   switch=[float(r['ms']) for r in times if r['scenario'] == 'switch'])
    for name, path, key in [
        ('paste', 'capture/capture-times.csv', 'paste_ms'),
        ('commit', 'capture/capture-times.csv', 'acknowledged_commit_ms'),
        ('normal', 'performance/activation.csv', 'open_ms'),
        ('hotkey', 'performance/activation.csv', 'quick_ms'),
        ('resume', 'performance/activation.csv', 'resume_ms'),
        ('dispatch', 'performance/typing.csv', 'dispatch_ms'),
        ('motion', 'motion/switches.csv', 'input_ms')]:
        values = rows(folder/path)
        if key in values[0]:
            samples[name] = [float(r[key]) for r in values]
    metrics = {k: dict(stats(v), slowest_sample=v.index(max(v))+1) for k,v in samples.items()}
    if (folder/'dispatch/typing.csv').exists():
        metrics['dispatch_untraced'] = stats([float(r['dispatch_ms']) for r in rows(folder/'dispatch/typing.csv')])
    memory = {}
    for name in ['txt','epub','pdf']:
        data = rows(folder/f'export/{name}.csv')
        peak = max(data, key=lambda r: int(r['combined_private']))
        memory[name] = dict(commit_mib=int(peak['combined_private'])/MIB, seconds=float(peak['seconds']),
            max_gap_ms=max((float(b['seconds'])-float(a['seconds']))*1000 for a,b in zip(data,data[1:])))
        if 'combined_private_resident' in peak:
            memory[name]['resident_peak_mib'] = max(int(r['combined_private_resident']) for r in data)/MIB
    for name in ['large-paste','large-edit']:
        data = rows(folder/f'large/{name}.csv')
        memory[name] = dict(resident_peak_mib=max(int(r['private_resident']) for r in data)/MIB,
                            commit_mib=max(int(r['private_commit']) for r in data)/MIB)
    return dict(milliseconds=metrics, memory=memory)


def evaluate(current, prior):
    failed, review = [], []
    for k,limit in dict(indexed=200, switch=180, paste=350, hotkey=150, resume=250).items():
        metric = current['milliseconds'].get(k)
        if not metric or metric['n'] < 30 or metric['p95'] > limit:
            failed.append(k)
    for k,v in current['memory'].items():
        large = k.startswith('large-')
        if (large and v['resident_peak_mib'] > 95) or (not large and v['commit_mib'] > 220):
            failed.append(k)
    for k, measurement in current['milliseconds'].items():
        if k not in prior or measurement['n'] < 2:
            continue
        for key in ['median','p95']:
            if measurement[key] >= 1.15*prior[k][key]:
                review.append(f'{k} {key}')
    return dict(local_violations=failed, review_15_percent=review,
                reference_status='Unqualified. Requires physical, cold, endurance and presentation evidence.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--baseline', type=Path)
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit('Assertions required')
    exe, out = args.executable.resolve(), args.output.resolve()
    verify_machine(exe)
    out.mkdir(parents=True)
    write_json(out/'profile.json', environment(exe))
    tasks = [
        ('library','library_ui','benchmark'), ('performance','capture','--performance-only'),
        ('export','export_budget'), ('large','capture','--large-note-only'),
        ('motion','motion_ui'), ('capture','capture','--cycles','30','--idle-seconds','30'),
        ('journey','library_ui','journey'), ('formats','export_ui'), ('edges','export_edges'),
        ('interrupt','motion_ui','--no-trace'), ('export-edit','export_edit'),
        ('dispatch','capture','--performance-only','--no-typing-trace'),
        *((mode,'capture',f'--{mode}-only') for mode in ('surface','session','durability','hotkey','recovery'))]
    failures = []
    for name, script, *args_ in tasks:
        write_json(out/f'{name}.json', conditions())
        print(name, flush=True)
        with (out/f'{name}.log').open('wb') as log:
            result = subprocess.run([sys.executable, '-u', '-X', 'utf8', ROOT/f'tests/{script}.py',
                                     exe, out/name, *args_], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            failures.append(name)
            print('Failed', name, flush=True)
    if failures:
        raise SystemExit(f'Failed scenarios {failures}')
    summary = summarize(out)
    baseline = summarize(args.baseline) if args.baseline else {}
    summary.update(evaluate(summary, baseline.get('milliseconds', {})))
    summary['baseline'] = baseline
    write_json(out/'summary.json', summary)
    print(json.dumps(summary, indent=2))
    if summary['local_violations']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
