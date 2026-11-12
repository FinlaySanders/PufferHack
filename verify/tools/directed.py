#!/usr/bin/env python3
"""directed.py RUN OUT [--per-site N] [--max N]: start points for phfuzz --seeds-at, aimed at the changed code no game reaches.

For every mutant site of RUN (a tools/mutate.py run directory: mutants.tsv, results.tsv, the record's MODE/sNN/{list.txt,
reach.bin}) that no game reaches, the nearest sites of the same file that some game does reach (up to 60 lines before it, 20
after) are anchors; each anchor's earliest games give start points: the key log and the key just before that game first ran
the anchor. OUT gets one "log<TAB>key" line per start point, nearest anchors and earliest keys first."""
import os, struct, sys, glob, argparse

ap = argparse.ArgumentParser()
ap.add_argument('run'), ap.add_argument('out')
ap.add_argument('--per-site', type=int, default=8), ap.add_argument('--max', type=int, default=20000)
ap.add_argument('--verdicts', default='', help='a file of "id<TAB>verdict" lines in place of RUN/results.tsv')
o = ap.parse_args()
muts = {}
for l in open(os.path.join(o.run, 'mutants.tsv')):
    if l[:1].isdigit():
        i, f, ln, k, op = l.rstrip('\n').split('\t')
        muts[int(i)] = (f, int(ln))
vf = o.verdicts or os.path.join(o.run, 'results.tsv')
verdict = {int(l.split('\t')[0]): l.rstrip('\n').split('\t')[1] for l in open(vf) if l[:1].isdigit()}
first = {}  # site -> [(first key, log)]
for d in sorted(glob.glob(os.path.join(o.run, '*', 's[0-9][0-9]'))):
    if not os.path.exists(os.path.join(d, 'reach.bin')):
        continue
    logs = open(os.path.join(d, 'list.txt')).read().split()
    for gi, k, fk in struct.iter_unpack('III', open(os.path.join(d, 'reach.bin'), 'rb').read()):
        first.setdefault(k, []).append((fk, logs[gi]))
byfile = {}
for k, (f, ln) in muts.items():
    if k in first:
        byfile.setdefault(f, []).append((ln, k))
targets = [k for k in muts if verdict.get(k, 'unreached') == 'unreached' and k not in first]
starts, seen = [], set()
for t in sorted(targets, key=lambda k: muts[k]):
    f, ln = muts[t]
    anchors = sorted((abs(aln - ln), ak) for aln, ak in byfile.get(f, []) if ln - 60 <= aln <= ln + 20)
    n = 0
    for dist, ak in anchors:
        for fk, log in sorted(first[ak])[:o.per_site]:
            key = (log, max(0, fk - 2))
            if key not in seen:
                seen.add(key), starts.append(key)
                n += 1
            if n >= o.per_site:
                break
        if n >= o.per_site:
            break
starts = starts[:o.max]
with open(o.out, 'w') as w:
    for log, k in starts:
        w.write(f'{log}\t{k}\n')
print(f'{len(targets)} unreached sites, {len(starts)} start points in {o.out}')
