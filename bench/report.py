#!/usr/bin/env python3
"""report.py [LABEL...] [--vs BASE]: bench/history.tsv as a table: per label, workload, games per core and fill mode, the median
keys/s of its repetitions with their range, and the ratio against BASE (default: the previous label), marked when it lies
outside both labels' ranges."""
import collections, os, statistics, sys

h = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'history.tsv')
rows = [l.rstrip('\n').split('\t') for l in open(h) if l.strip() and not l.startswith('#')]
order, cells = [], collections.defaultdict(list)
for r in rows:
    t, label, src, sha, w, g, mode, cpus, keys, turns = (r + [''] * 10)[:10]
    if label not in order:
        order.append(label)
    cells[(label, w, int(g), mode or 'per-key')].append(float(keys))
args = sys.argv[1:]
base = None
if '--vs' in args:
    i = args.index('--vs')
    base = args[i + 1]
    args = args[:i] + args[i + 2:]
want = args or order
print(f'{"label":24s} {"workload":8s} {"g/core":>6s} {"fills":8s} {"keys/s (median, range)":>32s} {"vs previous":>14s}')
for li, label in enumerate(order):
    if label not in want:
        continue
    prev = base if base and base != label else (order[li - 1] if li else None)
    for (lb, w, g, mode), v in sorted(cells.items()):
        if lb != label:
            continue
        m = statistics.median(v)
        cmp = ''
        if prev and (prev, w, g, mode) in cells:
            pv = cells[(prev, w, g, mode)]
            r = m / statistics.median(pv)
            sure = min(v) > max(pv) or max(v) < min(pv)
            cmp = f'{r:.3f}{" *" if sure else "  "}'
        print(f'{label:24s} {w:8s} {g:6d} {mode:8s} {m:12.0f} ({min(v):9.0f}-{max(v):9.0f}) {cmp:>14s}')
print('* outside both ranges (3 repetitions each)')
