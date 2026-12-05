#!/usr/bin/env python3
"""status.py RUNDIR [--write]: the README's status chart, docs/status.svg, from a certification (RUNDIR/NAME/summary.json for
each run of `certify.sh quick RUNDIR` and `full`) and the stock timing (bench/stock.tsv). --write also rewrites the README's
status block. A game counts once per corpus over every run of it: identical in all of them, pinned (it differs exactly as
known.tsv lists in at least one), aborted on both sides as stock/aborts.tsv lists, or unexplained."""
import json
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CORPORA = (('ci', 'coverage, fuzzing, scenarios'), ('reach', 'quests, Sokoban, the Planes'),
           ('trained', "a trained agent's games"), ('regress', 'fixed bugs, seeding, checkpoints'))
SPEED = (('PufferHack', 'pufferhack', '#2da44e'), ('stock', 'stock', '#d4a72c'), ('NLE as it ships', 'nle', '#7d8590'))
GREEN, AMBER, GREY, RED, DIM = '#2da44e', '#d4a72c', '#7d8590', '#e05555', '#7d8590'


def group(run):
    return next((c for c, _ in CORPORA[:3] if run.startswith(c)), 'regress')


def tally(rundir):
    g = {c: {'games': set(), 'pinned': set(), 'crash': set(), 'bad': set(), 'runs': 0, 'ok': 0, 'unpinned': 0, 'keys': 0}
         for c, _ in CORPORA}
    stamp, engine = 0, None
    for run in sorted(os.listdir(rundir)):
        d = os.path.join(rundir, run)
        sj, st = os.path.join(d, 'summary.json'), os.path.join(d, 'summary.txt')
        if not os.path.isdir(d) or not os.path.exists(st):
            continue
        t = g[group(run)]
        t['runs'] += 1
        stamp = max(stamp, os.path.getmtime(st))
        if not os.path.exists(sj):  # setseed, seedapi: checks without a game list
            res = re.search(r'^result\s+(\S+)', open(st).read(), re.M)
            res = res.group(1) if res else 'NONE'
            t['ok'] += res in ('PASS', 'UNPINNED')
            t['unpinned'] += res == 'UNPINNED'
            continue
        s = json.load(open(sj))
        engine = engine or s.get('engine_sha256_16')
        for l in open(os.path.join(d, 'games.tsv')):
            f = l.rstrip('\n').split('\t')
            if len(f) > 1:
                t['games'].add(f[1])
        t['pinned'] |= set(s['known_differ'])
        t['crash'] |= set(s['aborted_both'])
        t['bad'] |= set(s['differ_games']) | set(s['rerun_differs_engine']) | set(s['fresh_differs_games'])
        t['keys'] = max(t['keys'], s['keys_logged'])
        t['ok'] += bool(s['certify_pass'])
        t['unpinned'] += s['result'] == 'UNPINNED'
    return g, stamp, engine


def speed():
    rows = []
    for l in open(os.path.join(ROOT, 'bench', 'stock.tsv')):
        if l.startswith('#') or l.startswith('workload'):
            continue
        f = l.rstrip('\n').split('\t')
        if f[1] == '37':
            rows.append((f[0], dict(zip(('pufferhack', 'pufferhack_pgo', 'stock', 'nle'), map(int, f[2:])))))
    return rows


def svg(g, sp):
    W, CW, LH, BAR = 112, 7.826, 19, 50
    X = lambda c: f'{8 + c * CW:.1f}'  # noqa: E731
    Y = lambda r: f'{8 + r * LH + 13.5:.1f}'  # noqa: E731
    present = [(c, desc) for c, desc in CORPORA if g[c]['runs']]
    rows = len(present) + 4 * len(sp) + 4
    w, h = 16 + W * CW, 16 + (rows + 1) * LH
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w:.0f}" height="{h:.0f}" viewBox="0 0 {w:.0f} {h:.0f}" '
           'font-family="DejaVu Sans Mono, Menlo, Consolas, ui-monospace, monospace" font-size="13" fill="#c8c8cf" xml:space="preserve">',
           f'<rect width="{w:.0f}" height="{h:.0f}" fill="#0b0b10"/>']
    title = 'PufferHack against stock NLE'
    y0, y1, xl, xr, xt = 8 + LH / 2, 8 + (rows + 0.5) * LH, 8 + CW / 2, 8 + (W - 0.5) * CW, 8 + (len(title) + 4.5) * CW
    out.append(f'<path d="M{xt:.1f} {y0:.1f}H{xr:.1f}V{y1:.1f}H{xl:.1f}V{y0:.1f}H{8 + 1.5 * CW:.1f}" fill="none" stroke="#c8c8cf"/>')
    out.append(f'<text x="{X(3)}" y="{Y(0)}" font-weight="bold">{title}</text>')

    def text(c, r, s, fill=None, end=False, bold=False):
        a = (f' fill="{fill}"' if fill else '') + (' text-anchor="end"' if end else '') + (' font-weight="bold"' if bold else '')
        out.append(f'<text x="{X(c)}" y="{Y(r)}"{a}>{s.replace("&", "&amp;").replace("<", "&lt;")}</text>')

    cols = ((53, 'games', None), (65, 'identical', GREEN), (83, 'known difference', AMBER), (95, 'both crash', GREY),
            (109, 'runs', None))
    text(2, 1, 'Same game, after every key', bold=True)
    for c, name, col in cols:
        text(c, 1, name, col or DIM, end=True)
    unpinned = False
    for i, (c, desc) in enumerate(present):
        t, r = g[c], 2 + i
        n = len(t['games'])
        other = t['pinned'] | t['crash'] | t['bad']
        text(2, r, c)
        text(11, r, desc, DIM)
        text(53, r, f'{n:,}', end=True)
        text(65, r, f'{n - len(other):,}', GREEN, end=True)
        text(83, r, f'{len(t["pinned"] - t["crash"]):,}', AMBER, end=True)
        text(95, r, f'{len(t["crash"]):,}', GREY, end=True)
        star = '*' if t['unpinned'] else ''
        unpinned |= bool(star)
        text(109, r, f'{t["ok"]}/{t["runs"]} pass{star}', GREEN if t['ok'] == t['runs'] and not t['bad'] else RED, end=True)
    r = 2 + len(present)
    bad = sum(len(g[c]['bad']) for c, _ in present)
    if bad:
        text(2, r, f'{bad} games differ unexplained', RED)
    if unpinned:
        text(109, r, '* digest id not yet re-pinned', DIM, end=True)
    r += 2
    text(2, r, 'Keys per second, 8 P-cores, 37 games per core', bold=True)
    text(109, r, 'faster', DIM, end=True)
    r += 1
    for wl, v in sp:
        top = max(v[k] for _, k, _ in SPEED)
        for j, (name, k, col) in enumerate(SPEED):
            if j == 0:
                text(2, r, wl)
            text(11, r, name, DIM)
            out.append(f'<rect x="{X(28)}" y="{8 + r * LH + 3.5:.1f}" width="{BAR * CW * v[k] / top:.1f}" height="12" fill="{col}"/>')
            text(28 + BAR + 12, r, f'{v[k]:,}', end=True)
            if j:
                text(109, r, f'{v["pufferhack"] / v[k]:.1f}x', end=True)
            r += 1
        r += 1
    return '\n'.join(out + ['</svg>']) + '\n'


def caption(g, stamp, engine):
    commit = subprocess.run(['git', '-C', ROOT, 'log', '-1', '--format=%h'], capture_output=True, text=True).stdout.strip()
    return ('![status](docs/status.svg)\n\n'
            'Every recorded game replayed on PufferHack and on stock NLE, as NetHack 3.6.6 and 3.6.7 and in every mode the '
            'verifier has: **identical** at every key; **known difference** where the game differs exactly as '
            '`verify/known.tsv` pins (almost all reach a stock bug PufferHack fixes, below); **both crash** where stock '
            'itself crashes. **Runs** counts the '
            'verifier runs of each corpus that gave their expected result. The speed rows are the stock timing in '
            '`bench/stock.tsv`, without PGO. '
            f'Engine `{engine}` at {commit}, checked {time.strftime("%Y-%m-%d", time.gmtime(stamp))} '
            '(`verify/tools/status.py`).')


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    g, stamp, engine = tally(sys.argv[1])
    with open(os.path.join(ROOT, 'docs', 'status.svg'), 'w') as f:
        f.write(svg(g, speed()))
    text = caption(g, stamp, engine)
    print(text)
    if '--write' in sys.argv:
        p = os.path.join(ROOT, 'README.md')
        s = open(p).read()
        s2 = re.sub(r'(<!-- status: [^\n]*-->\n).*?(<!-- /status -->)', lambda m: m.group(1) + text + '\n' + m.group(2), s,
                    flags=re.S)
        if s2 == s and text not in s:
            sys.exit('status.py: no <!-- status: ... --> block in README.md')
        open(p, 'w').write(s2)


if __name__ == '__main__':
    main()
