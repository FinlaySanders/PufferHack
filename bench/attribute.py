#!/usr/bin/env python3
"""attribute.py LIB SAMPLES [SAMPLES...]: where the engine's time goes. SAMPLES are phbench --sample files (offsets into LIB, a
build with -g: bench/attribute.sh); each sample is charged to the innermost function addr2line names (inlined code to the
function it came from) and that function's file to a subsystem (bench/subsystems.tsv, others "game rules")."""
import collections, os, subprocess, sys

lib, files = sys.argv[1], sys.argv[2:]
here = os.path.dirname(os.path.abspath(__file__))
sub = {}
for l in open(os.path.join(here, 'subsystems.tsv')):
    if l.strip() and not l.startswith('#'):
        f, s = l.rstrip('\n').split('\t')
        sub[f] = s
# LTO places some functions in <artificial>: find them by name among the sources' function definitions
import glob, re
defs = {}
root = os.path.dirname(here)
for path in glob.glob(os.path.join(root, 'src', '*.c')) + [os.path.join(root, 'win', 'rl', 'winrl.cc')]:
    for m in re.finditer(r'^([A-Za-z_]\w*)\s*\(', open(path, errors='replace').read(), re.M):
        defs.setdefault(m.group(1), os.path.relpath(path, root))
for fn in files:
    offs = collections.Counter(l.strip() for l in open(fn) if l.strip())
    outside = offs.pop('0', 0)
    keys = sorted(offs)
    # -a starts each address's block; -i lists its (function, file:line) pairs innermost first
    r = subprocess.run(['addr2line', '-a', '-f', '-i', '-e', lib] + ['0x' + k for k in keys], capture_output=True, text=True).stdout.split('\n')
    where, cur = {}, None
    i = 0
    while i < len(r):
        if r[i].startswith('0x'):
            cur = r[i][2:].lstrip('0') or '0'
            i += 1
            continue
        if cur is not None and i + 1 < len(r):
            if cur not in where:
                path = r[i + 1].split(':')[0]
                rel = path.split('/build/prof/')[-1] if '/build/prof/' in path else path
                for root in ('src/', 'win/', 'include/'):
                    if root in rel:
                        rel = rel[rel.index(root):]
                        break
                where[cur] = (r[i], rel)
            i += 2
        else:
            i += 1
    tot = sum(offs.values()) + outside
    bysub, byfn = collections.Counter(), collections.Counter()
    for k, n in offs.items():
        f, rel = where.get(k.lstrip('0') or '0', ('?', '?'))
        if rel.endswith('<artificial>') or rel == '??':
            rel = defs.get(f.split('.')[0], rel)
        bysub[sub.get(rel, 'game rules')] += n
        byfn[(f, rel)] += n
    print(f'== {os.path.basename(fn)}: {tot} samples ({100 * outside / max(tot, 1):.1f}% outside the engine library)')
    for s, n in bysub.most_common():
        print(f'  {100 * n / tot:5.1f}%  {s}')
    print('  top functions:')
    for (f, rel), n in byfn.most_common(int(os.environ.get("TOP", 15))):
        print(f'  {100 * n / tot:5.1f}%  {f} ({rel})')
