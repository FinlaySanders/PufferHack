#!/usr/bin/env python3
"""mutate.py: mutation testing of verify/ over the lines PufferHack changed from stock (verify/mutate.sh drives it).

  mutate.py gen ROOT STOCK OUT [--drop FILE]   copy ROOT's engine sources to OUT with every mutant compiled in (mutant schemata):
                                              OUT/mutants.tsv lists them, PH_MUT=K at run time switches mutant K on
  mutate.py drop OUT LOG                      add the mutants on the lines a compiler LOG rejects to OUT/drop.txt
  mutate.py report RUN                        RUN/report.md from RUN/results.tsv

A mutant is one small change on one changed line: a condition negated, one operator swapped (== !=, < <=, > >=, && ||,
+ -, ++ --, += -=), an integer literal moved by one, or a statement deleted. Each site calls PH_MUT(k), which records that
the game reached it and is true only for the active mutant, so one build serves every mutant and the unmutated game."""
import os, re, sys, json, shutil, signal, subprocess, hashlib

LIBDIRS = ['src', 'win/tty', 'win/rl']
LIBFILE = lambda rel: rel.startswith(('src/', 'win/tty/')) and rel.endswith('.c') or rel == 'win/rl/winrl.cc'  # the Makefile's LIBSRC
SKIP = {'src/ph_digest.c', 'src/ph_mut.c', 'src/ph_shadow.c', 'src/ph_phases.c'}  # the instruments, not the engine under test
STOCKDIRS = ['src', 'sys/unix', 'sys/share', 'win/tty', 'win/rl', 'win/share']
TYPEKW = set('''int char long short unsigned signed float double void struct union enum const static register volatile extern
auto boolean schar uchar xchar coord size_t ssize_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t
genericptr_t aligntyp bitfield typedef inline bool STATIC_DCL STATIC_OVL STATIC_VAR NEARDATA _Static_assert static_assert constexpr
thread_local using template typename'''.split())
STMTKW = set('if else while for do switch case default return break continue goto sizeof'.split())
TOK = re.compile(r'''(?P<ws>\s+)|(?P<str>"(?:\\.|[^"\\])*")|(?P<chr>'(?:\\.|[^'\\])+')
 |(?P<num>(?:0[xX][0-9a-fA-F]+|\d+(?:\.\d*)?(?:[eE][+-]?\d+)?)[uUlLfF]*)|(?P<id>[A-Za-z_]\w*)
 |(?P<op><<=|>>=|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||\+=|-=|\*=|/=|%=|&=|\|=|\^=|::|\.\.\.|[-+*/%<>=!&|^~?:;,.(){}\[\]#\\@$`])''',
                 re.X)
SWAP = {'==': '!=', '!=': '==', '<': '<=', '<=': '<', '>': '>=', '>=': '>', '&&': '||', '||': '&&', '++': '--', '--': '++',
        '+=': '-=', '-=': '+=', '+': '-', '-': '+'}
MAXOPS = 3


def strip_comments(text):
    """text with every comment replaced by spaces (newlines kept), so positions match the original"""
    out, i, n, st = list(text), 0, len(text), None
    while i < n:
        c = text[i]
        if st is None:
            if c == '"' or c == "'":
                q, i = c, i + 1
                while i < n and text[i] != q and text[i] != '\n':
                    i += 2 if text[i] == '\\' else 1
                i += 1
                continue
            if text.startswith('/*', i):
                j = text.find('*/', i + 2)
                j = n if j < 0 else j + 2
                for k in range(i, j):
                    if out[k] != '\n':
                        out[k] = ' '
                i = j
                continue
            if text.startswith('//', i):
                j = text.find('\n', i)
                j = n if j < 0 else j
                for k in range(i, j):
                    out[k] = ' '
                i = j
                continue
        i += 1
    return ''.join(out)


def tokens(s):
    t, i = [], 0
    while i < len(s):
        m = TOK.match(s, i)
        if not m:
            return None
        if m.lastgroup != 'ws':
            t.append((m.lastgroup, m.group(), m.start(), m.end()))
        i = m.end()
    return t


def balanced(t):
    d = 0
    for k, v, a, b in t:
        if v in '([{':
            d += 1
        elif v in ')]}':
            d -= 1
            if d < 0:
                return False
    return d == 0


def match_paren(t, i):
    d = 0
    for j in range(i, len(t)):
        if t[j][1] == '(':
            d += 1
        elif t[j][1] == ')':
            d -= 1
            if d == 0:
                return j
    return -1


def operand_end(tok):
    return tok[0] in ('id', 'num', 'str', 'chr') or tok[1] in (')', ']')


def op_mutants(t, lo, hi, cxx):
    """(position, replacement) candidates for tokens lo..hi-1"""
    c = []
    for j in range(lo, hi):
        k, v, a, b = t[j]
        if k == 'op' and v in SWAP:
            if v in ('<', '>') and cxx:
                continue
            if v in ('+', '-') and not (j > lo and operand_end(t[j - 1]) and j + 1 < hi):
                continue
            c.append((a, b, SWAP[v], v))
        elif k == 'num' and re.fullmatch(r'\d+', v) and int(v) < 1000:
            prev = t[j - 1][1] if j > 0 else ''
            if prev in ('[', '.', '->'):
                continue
            c.append((a, b, '1' if v == '0' else '0' if v == '1' else str(int(v) + 1), v))
    return c


def pick(cands, key):
    if len(cands) <= MAXOPS:
        return cands
    h = int(hashlib.sha256(key.encode()).hexdigest(), 16)
    idx = sorted(range(len(cands)), key=lambda i: (h >> (i * 7 % 200)) ^ (i * 2654435761) & 0xffffffff)[:MAXOPS]
    return [cands[i] for i in sorted(idx)]


def apply(src, lo, hi, edits):
    """src[lo:hi] with (a, b, text) edits applied (absolute positions)"""
    s, p = [], lo
    for a, b, r in sorted(edits):
        s.append(src[p:a]), s.append(r)
        p = b
    s.append(src[p:hi])
    return ''.join(s)


def changed_lines(path, rel, stock):
    sp = None
    base = os.path.basename(rel)
    for d in [os.path.dirname(rel)] + STOCKDIRS:
        p = os.path.join(stock, d, base)
        if os.path.isfile(p):
            sp = p
            break
    n = sum(1 for _ in open(path, errors='replace'))
    if sp is None:
        return set(range(1, n + 1)), 'new'
    r = subprocess.run(['diff', '-U0', sp, path], capture_output=True, text=True, errors='replace')
    s = set()
    for m in re.finditer(r'^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@', r.stdout, re.M):
        a, c = int(m.group(1)), int(m.group(2) if m.group(2) is not None else 1)
        s.update(range(a, a + c))
    return s, os.path.relpath(sp, stock)


def mutate_file(rel, text, lines, start_id, drop):
    """(new text, [mutant rows]) for one file"""
    cxx = rel.endswith('.cc')
    code = strip_comments(text)
    starts = [0]
    for m in re.finditer('\n', text):
        starts.append(m.end())
    L = code.split('\n')
    rows, out_edits, nid = [], [], start_id
    prev_last, cont, depth, shadow = ';', False, 0, 0
    for ln in range(1, len(L) + 1):
        line = L[ln - 1]
        st = line.strip()
        was_cont = cont
        cont = line.rstrip().endswith('\\')
        if not st:
            continue
        if st.startswith('#'):  # the check build's audit code (#ifdef PH_SHADOW) is the instrument, not the engine
            if shadow:
                shadow += 1 if re.match(r'#\s*if', st) else -1 if re.match(r'#\s*endif', st) else 0
            elif re.match(r'#\s*ifdef\s+PH_SHADOW\b', st):
                shadow = 1
        if shadow or st.startswith('#') or was_cont or re.match(r'PH_[A-Z_]+\(', st):  # the phase timers (include/ph_phases.h)
            prev_last = ';'
            continue
        t = tokens(line)
        last, d0 = prev_last, depth
        if t:
            prev_last = t[-1][1]
            depth += sum(1 for x in t if x[1] == '{') - sum(1 for x in t if x[1] == '}')
        if ln not in lines or not t or d0 < 1 or not balanced(t) or last not in (';', '{', '}', ':', ')', 'else', 'do'):
            continue
        off = starts[ln - 1]
        A = lambda x: off + x
        muts = []  # (op, original, mutated, edits-for-variant-or-None)
        i0 = 0
        if t[0][1] == '}':
            i0 = 1
        if i0 < len(t) and t[i0][1] == 'else':
            i0 += 1
        if i0 >= len(t):
            continue
        kw = t[i0][1]
        key = f'{rel}:{ln}'
        if kw in ('if', 'while', 'for') and i0 + 1 < len(t) and t[i0 + 1][1] == '(':
            j = match_paren(t, i0 + 1)
            if j < 0:
                continue
            lo, hi = i0 + 2, j
            if kw == 'for':
                semis = [q for q in range(lo, hi) if t[q][1] == ';']
                if len(semis) != 2 or semis[1] == semis[0] + 1:
                    continue
                lo, hi = semis[0] + 1, semis[1]
            tail = t[j + 1:]
            if tail and not (tail[0][1] == '{' or tail[-1][1] == ';' or (kw == 'while' and tail[0][1] == ';')):
                continue
            if lo >= hi:
                continue
            ca, cb = A(t[lo][2]), A(t[hi - 1][3])
            cond = text[ca:cb]
            vars_ = [('negate', '!(' + cond + ')')]
            for a, b, r, v in pick(op_mutants(t, lo, hi, cxx), key):
                vars_.append((f'{v}->{r}', apply(text, ca, cb, [(A(a), A(b), r)])))
            ids = []
            for op, mt in vars_:
                if (rel, ln, op) in drop:
                    continue
                ids.append((nid, mt))
                rows.append((nid, rel, ln, 'cond', op))
                nid += 1
            if not ids:
                continue
            s = ''.join(f'PH_MUT({k}) ? !!({mt}) : ' for k, mt in ids) + f'!!({cond})'
            out_edits.append((ca, cb, s))
            continue
        if kw == 'return' and t[-1][1] == ';' and len(t) - i0 > 2:
            lo, hi = i0 + 1, len(t) - 1
            if any(x[1] in (';', '{', '}') for x in t[lo:hi]):
                continue
            ca, cb = A(t[lo][2]), A(t[hi - 1][3])
            expr = text[ca:cb]
            ids = []
            for a, b, r, v in pick(op_mutants(t, lo, hi, cxx), key):
                if (rel, ln, f'{v}->{r}') in drop:
                    continue
                ids.append((nid, apply(text, ca, cb, [(A(a), A(b), r)])))
                rows.append((nid, rel, ln, 'return', f'{v}->{r}'))
                nid += 1
            if ids:
                out_edits.append((ca, cb, ''.join(f'PH_MUT({k}) ? ({mt}) : ' for k, mt in ids) + f'({expr})'))
            continue
        # an expression statement: one ';', at the end, no declaration, no label, some effect
        if kw in STMTKW or kw in TYPEKW or t[-1][1] != ';' or sum(1 for x in t if x[1] == ';') != 1:
            continue
        if any(x[1] in ('{', '}') for x in t[i0:]):
            continue
        body = t[i0:-1]
        if not body or body[0][0] not in ('id', 'op') or (body[0][0] == 'op' and body[0][1] not in ('*', '(', '++', '--')):
            continue
        if body[0][0] == 'id' and len(body) > 1 and body[1][1] == ':' and not cxx:
            continue
        if cxx and any(x[1] in ('::', '<', '>') for x in body):
            continue
        q = 0
        while q < len(body) and body[q][1] == '*':
            q += 1
        if body[0][0] == 'id' and len(body) > 2:
            r1 = 1
            while r1 < len(body) and body[r1][1] == '*':
                r1 += 1
            if r1 < len(body) and body[r1][0] == 'id' and (r1 + 1 == len(body) or body[r1 + 1][1] in ('=', '[', ',', ';', '(')):
                continue  # TYPE [*]NAME ...: a declaration
        if not any(x[1] in ('=', '(', '++', '--', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>=') for x in body):
            continue
        sa, sb = A(t[i0][2]), A(t[-1][3])
        stmt = text[sa:sb]
        ids = []
        for a, b, r, v in pick(op_mutants(t, i0, len(t) - 1, cxx), key):
            if (rel, ln, f'{v}->{r}') in drop:
                continue
            ids.append((nid, apply(text, sa, sb, [(A(a), A(b), r)])))
            rows.append((nid, rel, ln, 'stmt', f'{v}->{r}'))
            nid += 1
        dk = None
        if (rel, ln, 'delete') not in drop:
            dk = nid
            rows.append((nid, rel, ln, 'stmt', 'delete'))
            nid += 1
        if not ids and dk is None:
            continue
        s = '{ ' + ''.join(f'if (PH_MUT({k})) {{ {mt} }} else ' for k, mt in ids)
        s += (f'if (!PH_MUT({dk})) {{ {stmt} }}' if dk is not None else f'{{ {stmt} }}') + ' }'
        out_edits.append((sa, sb, s))
    new = apply(text, 0, len(text), out_edits)
    if rows:
        new = f'#include "ph_mut.h"\n#line 1 "{rel}"\n' + new
    return new, rows, nid


HDR = r'''/* ph_mut.h: mutant schemata (verify/tools/mutate.py). PH_MUT(k) records that site k was reached and is true only
   when PH_MUT=k in the environment. */
#ifndef PH_MUT_H
#define PH_MUT_H
#ifdef __cplusplus
extern "C" {
#endif
extern int ph_mut_active;
extern unsigned ph_mut_key;
extern unsigned char ph_mut_reach[];
extern unsigned ph_mut_first[];
#ifdef __cplusplus
}
#endif
static inline int ph_mut_hit(int k)
{
    if (!ph_mut_reach[k])
        ph_mut_reach[k] = 1, ph_mut_first[k] = ph_mut_key;
    return ph_mut_active == k;
}
#define PH_MUT(k) __builtin_expect(ph_mut_hit(k), 0)
#endif
'''
SRC = r'''/* ph_mut.c: the mutant switch and the reach record (verify/tools/mutate.py) */
#include <stdlib.h>
#include <string.h>
#define PH_MUT_N %d
int ph_mut_active;
unsigned ph_mut_key;
unsigned char ph_mut_reach[PH_MUT_N + 1];
unsigned ph_mut_first[PH_MUT_N + 1];
__attribute__((constructor)) static void ph_mut_init(void)
{
    const char *e = getenv("PH_MUT");
    ph_mut_active = e ? atoi(e) : 0;
}
int ph_mut_n(void) { return PH_MUT_N; }
void ph_mut_reset(void) { memset(ph_mut_reach, 0, sizeof ph_mut_reach); ph_mut_key = 0; }
void ph_mut_setkey(unsigned k) { ph_mut_key = k; }
const unsigned char *ph_mut_reached(void) { return ph_mut_reach; }
const unsigned *ph_mut_firstkey(void) { return ph_mut_first; }
'''


def gen(root, stock, out, dropf):
    drop = set()
    if dropf and os.path.exists(dropf):
        for l in open(dropf):
            f, ln, op = l.rstrip('\n').split('\t')
            drop.add((f, int(ln), op))
    os.makedirs(out, exist_ok=True)
    def put(path, data):  # unchanged files keep their mtime, so make rebuilds only what changed
        if os.path.exists(path) and open(path, 'rb').read() == data:
            return
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'wb').write(data)
    files = subprocess.run(['git', '-C', root, 'ls-files'], capture_output=True, text=True, check=True).stdout.split()
    for f in files:
        if f.startswith(('verify/', 'tests/', 'docs/', '.github/', 'bench/')):
            continue
        d = os.path.join(out, f)
        if not os.path.exists(d) or open(d, 'rb').read() != open(os.path.join(root, f), 'rb').read():
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copy2(os.path.join(root, f), d)
    rows, nid, per = [], 1, {}
    for d in LIBDIRS:
        for n in sorted(os.listdir(os.path.join(root, d))):
            rel = f'{d}/{n}'
            if rel in SKIP or not LIBFILE(rel) or not os.path.isfile(os.path.join(root, rel)):
                continue
            lines, sp = changed_lines(os.path.join(root, rel), rel, stock)
            text = open(os.path.join(root, rel), errors='surrogateescape').read()
            new, r, nid = mutate_file(rel, text, lines, nid, drop)
            per[rel] = dict(stock=sp, changed=len(lines), mutants=len(r))
            put(os.path.join(out, rel), new.encode('utf-8', 'surrogateescape'))
            rows += r
    put(os.path.join(out, 'include', 'ph_mut.h'), HDR.encode())
    put(os.path.join(out, 'src', 'ph_mut.c'), (SRC % (nid - 1)).encode())
    with open(os.path.join(out, 'mutants.tsv'), 'w') as f:
        f.write('id\tfile\tline\tkind\top\n')
        for r in rows:
            f.write('\t'.join(map(str, r)) + '\n')
    json.dump(per, open(os.path.join(out, 'files.json'), 'w'), indent=1)
    print(f'{len(rows)} mutants on {sum(1 for v in per.values() if v["mutants"])} files ({sum(v["changed"] for v in per.values())} changed lines)')


def drop_from_log(out, log):
    """mutants on the lines a compiler log rejects -> drop.txt"""
    muts = {}
    for l in open(os.path.join(out, 'mutants.tsv')).read().split('\n')[1:]:
        if l:
            i, f, ln, k, op = l.split('\t')
            muts.setdefault((f, int(ln)), []).append(op)
    bad, inerr = set(), False
    for m in re.finditer(r'^([\w./-]+):(\d+):\d+: (error|warning|note)(.*)$', open(log, errors='replace').read(), re.M):
        if m.group(3) == 'error':
            inerr = True
        elif m.group(3) == 'warning' or 'in expansion of macro' not in m.group(4):
            if m.group(3) == 'warning':
                inerr = False
            continue
        if not inerr:
            continue
        f = os.path.normpath(m.group(1))
        f = f[f.index(next(d for d in LIBDIRS if d + '/' in f)):] if any(d + '/' in f for d in LIBDIRS) else f
        bad.add((f, int(m.group(2))))
    n = 0
    with open(os.path.join(out, 'drop.txt'), 'a') as w:
        for f, ln in sorted(bad):
            for op in muts.get((f, ln), []):
                w.write(f'{f}\t{ln}\t{op}\n')
                n += 1
    print(f'{len(bad)} rejected lines, {n} mutants dropped')
    return n


def compiled(tree):
    """the mutant sites that survive preprocessing with the build's own compile commands: TREE/compiled.txt (a site missing
    from it sits in a preprocessor branch this build does not compile, so no game can reach it)"""
    files = sorted({l.split('\t')[1] for l in open(os.path.join(tree, 'mutants.tsv')).read().split('\n')[1:] if l})
    ids = set()
    for f in files:
        obj = 'build/obj/' + os.path.splitext(f)[0] + '.o'
        r = subprocess.run(['make', '-C', tree, '--no-print-directory', '-n', '-B', obj], capture_output=True, text=True)
        cmd = next((c for c in r.stdout.replace('\\\n', ' ').split('\n') if c.rstrip().endswith('-o ' + obj)), None)
        if not cmd:
            continue
        cmd = re.sub(r' -c (\S+) -o \S+\s*$', r' -E \1', re.sub(r' -(MMD|MP)\b', '', cmd))
        out = subprocess.run(cmd, shell=True, cwd=tree, capture_output=True, text=True).stdout
        ids |= {int(x) for x in re.findall(r'ph_mut_hit\((\d+)\)', out)}
    open(os.path.join(tree, 'compiled.txt'), 'w').write('\n'.join(map(str, sorted(ids))) + '\n')
    print(f'{len(ids)} mutant sites compiled, in {len(files)} files')


ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TESTS = [  # tests/ programs over the public API, as the Makefile's test target runs them (rndargs compiles rnd.c itself: not here)
    ('smoke', ['-Wall'], lambda d: [f'{d}/dat', f'{d}/nhrc']),
    ('badoptions', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack', f'{d}/badrc']),
    ('teardown', ['-Wno-format-truncation', '-Isrc/third_party/fcontext/include', '-Iverify/src'],
     lambda d: [f'{d}/dat', d, os.path.join(ROOT, 'tests/teardown.keys')]),
    ('caches', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack', f'{d}/hackB', d]),
    ('latebind', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack']),
    ('ckptopts', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack']),
    ('ckpt_save', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack']),
    ('ckpt_history', ['-Isrc/third_party/fcontext/include', '-Itests'], lambda d: [f'{d}/hack']),
    ('ckpt_diff', ['-Wall'], lambda d: [f'{d}/dat']),
    ('config', ['-Wall'], lambda d: [f'{d}/dat', f'{d}/cfg']),
]


def tests(a):
    """mutate.py tests TREE OUT --only IDS|@FILE [--jobs N]: the tests/ programs against each mutant of the schemata build
    (PH_MUT=k), each in a fresh copy of the game data; a mutant is killed when any program fails, runs over 30 s or leaves a
    file its programs do not write in its working directory.
    Writes OUT/tests.tsv"""
    import argparse, concurrent.futures as cf, tempfile
    ap = argparse.ArgumentParser(prog='mutate.py tests')
    ap.add_argument('tree'), ap.add_argument('out'), ap.add_argument('--only', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count())
    o = ap.parse_args(a)
    root = ROOT
    lib = os.path.join(os.path.abspath(o.tree), 'build')
    os.makedirs(o.out, exist_ok=True)
    bins = os.path.join(os.path.abspath(o.out), 'bin')
    os.makedirs(bins, exist_ok=True)
    for name, flags, _ in TESTS:
        subprocess.run(['gcc', '-O1', '-Iinclude'] + flags + ['-o', os.path.join(bins, name), f'tests/{name}.c', f'-L{lib}',
                        '-lpufferhack', f'-Wl,-rpath,{lib}'], cwd=root, check=True, capture_output=True)
    ids = [int(x) for x in (open(o.only[1:]).read().split() if o.only.startswith('@') else o.only.split(','))]
    rc_ok = 'OPTIONS=name:Agent,role:Val,race:human,gender:female,align:neutral,!autopickup,nobones,nolegacy,disclose:-i -a -v -g -c -o\n'
    rc_bad = 'OPTIONS=name:Agent,role:Val,race:human,gender:female,align:neutral,nosuchoption\n'
    def listing(p):  # every file under P with its size and content hash
        out = []
        for r, _, fs in os.walk(p):
            out += [(os.path.relpath(os.path.join(r, f), p), hashlib.sha1(open(os.path.join(r, f), 'rb').read()).hexdigest())
                    for f in sorted(fs)]
        return sorted(out)
    dat0 = listing(os.path.join(lib, 'dat'))
    expect = {'dat', 'hack', 'hackB', 'cfg', 'nhrc', 'badrc', 'rc_wiz', 'rc_plain', 'rc_swap'}  # what the programs write in D
    def one(k):
        with tempfile.TemporaryDirectory(dir='/dev/shm') as d:
            for sub in ('dat', 'hack', 'hackB'):
                shutil.copytree(os.path.join(lib, 'dat'), os.path.join(d, sub), symlinks=True)
            os.mkdir(os.path.join(d, 'cfg'))
            open(os.path.join(d, 'nhrc'), 'w').write(rc_ok), open(os.path.join(d, 'badrc'), 'w').write(rc_bad)
            env = dict(os.environ, PH_MUT=str(k), TMPDIR=d)
            for name, _, args in TESTS:
                try:  # run in D: a mutant that writes a file relative to its working directory leaves it there
                    r = subprocess.run([os.path.join(bins, name)] + args(d), cwd=d, env=env, capture_output=True, timeout=30)
                except subprocess.TimeoutExpired:
                    return k, f'killed:{name}:timeout'
                if r.returncode != 0:
                    return k, f'killed:{name}:rc{r.returncode}'
                # make test's own checks: the shared data directory unchanged, no private game directory left behind
                if name == 'smoke' and listing(os.path.join(d, 'dat')) != dat0:
                    return k, 'killed:smoke:datadir'
                if any(e.startswith('pufferhack-') for e in os.listdir(d)):
                    return k, f'killed:{name}:leftover'
                if set(os.listdir(d)) - expect:
                    return k, f'killed:{name}:stray'
        return k, 'survived'
    with open(os.path.join(o.out, 'tests.tsv'), 'w') as f, cf.ThreadPoolExecutor(o.jobs) as ex:
        res = list(ex.map(one, ids))
        for k, v in res:
            f.write(f'{k}\t{v}\n')
    n = sum(1 for _, v in res if v.startswith('killed'))
    print(f'{n} of {len(res)} mutants killed by the tests/ programs')


def report(run):
    muts = {}
    for l in open(os.path.join(run, 'mutants.tsv')).read().split('\n')[1:]:
        if l:
            i, f, ln, k, op = l.split('\t')
            muts[int(i)] = (f, int(ln), k, op)
    res = {}
    for l in open(os.path.join(run, 'results.tsv')):
        p = l.rstrip('\n').split('\t')
        if p[0].isdigit():
            res[int(p[0])] = p[1:]
    cnt, byfile = {}, {}
    for i, r in res.items():
        v = r[0]
        cnt[v] = cnt.get(v, 0) + 1
        bf = byfile.setdefault(muts[i][0], {})
        bf[v] = bf.get(v, 0) + 1
    reached = sum(n for v, n in cnt.items() if v != 'unreached')
    killed = sum(n for v, n in cnt.items() if v.startswith('killed'))
    capped = cnt.get('survived-cap', 0)
    cf = os.path.join(run, 'compiled.txt')
    dead = 0
    if os.path.exists(cf):
        comp = {int(x) for x in open(cf).read().split()}
        dead = sum(1 for i, r in res.items() if r[0] == 'unreached' and i not in comp)
    o = [f'# Mutation run {os.path.basename(run)}', '',
         f'{len(res)} mutants: ' + ', '.join(f'{v} {n}' for v, n in sorted(cnt.items())), '',
         f'**Score over reached mutants: {killed}/{reached} = {100 * killed / max(reached, 1):.1f}% killed.** '
         f'Unreached mutants sit on lines no game of the corpora executes'
         + (f'; {dead} of the {cnt.get("unreached", 0)} sit in preprocessor branches this build does not compile.' if os.path.exists(cf) else '.'),
         '', '| file | killed | survived | unreached |', '|---|---|---|---|']
    for f, d in sorted(byfile.items(), key=lambda x: -(x[1].get('survived', 0) + x[1].get('survived-cap', 0))):
        k = sum(n for v, n in d.items() if v.startswith('killed'))
        o.append(f'| {f} | {k} | {d.get("survived", 0) + d.get("survived-cap", 0)} | {d.get("unreached", 0)} |')
    o += ['', '## Survivors', '', '| id | file:line | kind | op | games |', '|---|---|---|---|---|']
    for i, r in sorted(res.items()):
        if r[0].startswith('survived'):
            f, ln, k, op = muts[i]
            o.append(f'| {i} | {f}:{ln} | {k} | {op} | {r[1] if len(r) > 1 else ""} |')
    open(os.path.join(run, 'report.md'), 'w').write('\n'.join(o) + '\n')
    print('\n'.join(o[:6]))


def corpus_lists(vdir, mode, extra=None):
    """the quick tier's games for MODE: regress (+ regress_bindall in bind-all) and ci+excluded, as certify.sh reads them;
    mode 'extra' is the key logs EXTRA lists (one path per line), played in default mode"""
    if mode == 'extra':
        return [(l.strip(), sum(1 for _ in open(l.strip()))) for l in open(extra) if l.strip()]
    cv = os.path.join(vdir, 'corpora')
    def table(m):
        d = os.path.dirname(os.path.abspath(m))
        return [(r[0], os.path.join(d, r[1]), int(r[3])) for r in (l.rstrip('\n').split('\t') for l in open(m))
                if r[0] and not r[0].startswith('#')]
    sel = ['regress'] + (['regress_bindall'] if mode == 'bindall' else []) + (['regress_ckpt', 'regress_probe'] if mode == 'ckpt' else []) + \
        (['regress_ckpt'] if mode == 'ckptbindall' else []) + \
        'keys_both keys_champ keys_fz2wiz keys_fz2plain keys_scen keys_cov keys_cov2 keys_cov3 keys_cov4 keys_cov5 keys_cov6 keys_fz3 keys_wiz keys_excluded'.split()
    rows = table(os.path.join(cv, 'regress.tsv')) + table(os.path.join(cv, 'data', 'ci.tsv')) + \
        sum((table(os.path.join(cv, 'data', m)) for m in ('fuzz.tsv', 'scenarios.tsv') if os.path.exists(os.path.join(cv, 'data', m))), [])
    # games that end in a panic on stock too (stock/aborts.tsv) end the recording process: they stay out
    ab = {l.split('\t')[0] for l in open(os.path.join(vdir, 'stock', 'aborts.tsv')) if l.strip() and not l.startswith('#')}
    keep = lambda p: not any(p.endswith('/' + a + '.keys') for a in ab)
    return [(p, k) for c in sel for (cc, p, k) in rows if cc == c and keep(p)]


MODEARGS = {'default': [], 'extra': [], 'bindall': ['--bind-all'], 'ckpt': ['--ckpt', '97', '--probes'], 'partial': ['--partial'],
            'ckptbindall': ['--bind-all', '--ckpt', '97', '--probes']}


def shard(rows, n):
    """n contiguous shards of about equal keys"""
    tot, out, cur, acc = sum(k for _, k in rows), [], [], 0
    for p, k in rows:
        cur.append(p)
        acc += k
        if acc >= tot * (len(out) + 1) / n and len(out) < n - 1:
            out.append(cur)
            cur = []
    out.append(cur)
    return [s for s in out if s]


def run(a):
    import argparse, concurrent.futures as cf, random, struct, time, threading
    ap = argparse.ArgumentParser(prog='mutate.py run')
    ap.add_argument('tree'), ap.add_argument('out')
    ap.add_argument('--verify', required=True), ap.add_argument('--dat', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count()), ap.add_argument('--sample', type=int, default=0)
    ap.add_argument('--modes', default='default,bindall,ckpt'), ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--only', default='')
    ap.add_argument('--extra', default='', help='a list of key logs: mode "extra" (add it to --modes)')
    ap.add_argument('--cap', type=int, default=0, help='games per mode before a mutant counts as survived-cap (0: every game)')
    ap.add_argument('--every', type=int, default=16, help="the state digest every N keys and at a game's end, else RNG, "
                    'message, position and every bound buffer (1: the state every key); certify confirms each difference')
    o = ap.parse_args(a)
    o.tree, o.out, o.verify, o.dat = map(os.path.abspath, (o.tree, o.out, o.verify, o.dat))
    o.extra = o.extra and os.path.abspath(o.extra)
    if o.only.startswith('@'):
        o.only = '@' + os.path.abspath(o.only[1:])
    phv, lib = os.path.join(o.verify, 'build', 'phv'), os.path.join(o.tree, 'build')
    modes = o.modes.split(',')
    os.makedirs(os.path.join(o.out, 'cwd'), exist_ok=True)
    os.chdir(os.path.join(o.out, 'cwd'))  # a mutant can write its record file anywhere relative
    shutil.copy2(os.path.join(o.tree, 'mutants.tsv'), os.path.join(o.out, 'mutants.tsv'))
    if os.path.exists(os.path.join(o.tree, 'compiled.txt')):
        shutil.copy2(os.path.join(o.tree, 'compiled.txt'), os.path.join(o.out, 'compiled.txt'))
    log = open(os.path.join(o.out, 'run.log'), 'a')
    def say(m):
        log.write(time.strftime('%H:%M:%S ') + m + '\n'), log.flush()
    shards = {}
    for m in modes:
        md = os.path.join(o.out, m)
        rows = corpus_lists(o.verify, m, o.extra)
        sh = shard(rows, o.jobs)
        shards[m] = []
        todo = []
        for j, s in enumerate(sh):
            d = os.path.join(md, f's{j:02d}')
            os.makedirs(d, exist_ok=True)
            open(os.path.join(d, 'list.txt'), 'w').write('\n'.join(s) + '\n')
            shards[m].append((d, s))
            dn = os.path.join(d, 'done')
            if not (os.path.exists(dn) and open(dn).readline().strip() == f'every {o.every}'):
                todo.append(d)
        if todo:
            t0 = time.time()
            def rec(d):
                r = subprocess.run([phv, 'mutant', os.path.join(d, 'list.txt'), d, '--lib', lib, '--dat', o.dat, '--record',
                                    '--every', str(o.every)] + MODEARGS[m], capture_output=True, text=True)
                if r.returncode == 0:
                    open(os.path.join(d, 'done'), 'w').write(f'every {o.every}\n' + r.stdout)
                return d, r.returncode, r.stdout.strip()[-200:] + r.stderr.strip()[-300:]
            with cf.ThreadPoolExecutor(o.jobs) as ex:
                for d, rc, msg in ex.map(rec, todo):
                    if rc:
                        say(f'RECORD FAILED {d} rc={rc} {msg}')
                        sys.exit(1)
            say(f'recorded {m}: {len(rows)} games in {len(sh)} shards, {time.time() - t0:.0f} s')
    # reach: site -> mode -> [(first key, shard, local game)]
    reach = {}
    for m in modes:
        for j, (d, s) in enumerate(shards[m]):
            b = open(os.path.join(d, 'reach.bin'), 'rb').read()
            for gi, k, fk in struct.iter_unpack('III', b):
                reach.setdefault(k, {}).setdefault(m, []).append((fk, j, gi))
            lp = os.path.join(d, 'reach_load.bin')  # sites run while the library loaded: every game of the shard depends on them
            if os.path.exists(lp):
                for (k,) in struct.iter_unpack('I', open(lp, 'rb').read()):
                    hits = reach.setdefault(k, {}).setdefault(m, [])
                    hits += [(0, j, gi) for gi in range(min(len(s), 50))]
    muts = [int(l.split('\t')[0]) for l in open(os.path.join(o.tree, 'mutants.tsv')).read().split('\n')[1:] if l]
    if o.only:
        muts = [int(x) for x in (open(o.only[1:]).read().split() if o.only.startswith('@') else o.only.split(','))]
    elif o.sample:
        random.Random(o.seed).shuffle(muts)
        muts = sorted(muts[:o.sample])
    resf = os.path.join(o.out, 'results.tsv')
    done = set()
    if os.path.exists(resf):
        done = {int(l.split('\t')[0]) for l in open(resf) if l[:1].isdigit()}
    rf, lock = open(resf, 'a'), threading.Lock()
    def confirm(k, m, path):
        """the verifier's own verdict on one game with mutant k: True when it reports a difference"""
        d = os.path.join(o.out, 'confirm', f'{k}_{m}')
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        lst = os.path.join(d, 'list.txt')
        open(lst, 'w').write(path + '\n')
        p = subprocess.Popen([os.path.join(o.verify, 'certify.sh'), '--corpus', lst, '--lib', lib, '--dat', o.dat, '--jobs', '1',
                              '--controls', '0', '--out', os.path.join(d, 'out')] + MODEARGS[m],
                             env=dict(os.environ, PH_MUT=str(k)), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                             start_new_session=True)
        try:
            txt, _ = p.communicate(timeout=120)
        except subprocess.TimeoutExpired:  # the game hangs under certify too (its workers wait 900 s per try)
            os.killpg(p.pid, signal.SIGKILL)
            p.communicate()
            return True, 'certify hung on the game (120 s)'
        r = p
        # the verdict on the game itself: a one-game run cannot plant its controls, and other lines are about the run
        same = re.search(r'^stock +PASS ', txt, re.M) is not None
        return not same, txt.strip().split('\n')[-1][:200] if txt.strip() else f'rc {r.returncode}'
    def one(k):
        rm = reach.get(k, {})
        if not any(rm.get(m) for m in modes):
            return k, 'unreached', ''
        games, capped = 0, False
        for m in modes:
            hits = sorted(rm.get(m, []))
            if o.cap and len(hits) > o.cap:
                hits, capped = hits[:o.cap], True
            by = {}
            for fk, j, gi in hits:
                by.setdefault(j, []).append((fk, gi))
            for j in sorted(by, key=lambda j: min(by[j])):
                order = [gi for fk, gi in sorted(by[j])]
                d, s = shards[m][j]
                while order:
                    of = os.path.join(o.out, 'tmp', f'{k}_{m}_{j}.order')
                    os.makedirs(os.path.dirname(of), exist_ok=True)
                    open(of, 'w').write('\n'.join(map(str, order)) + '\n')
                    p = subprocess.Popen([phv, 'mutant', os.path.join(d, 'list.txt'), d, '--lib', lib, '--dat', o.dat, '--order', of,
                                          '--every', str(o.every)] +
                                         MODEARGS[m], env=dict(os.environ, PH_MUT=str(k)),
                                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
                    out, _ = p.communicate()
                    shutil.rmtree(f'/dev/shm/phv1_{p.pid}', ignore_errors=True)
                    os.remove(of)
                    if p.returncode < 0:
                        sig = -p.returncode
                        return k, 'killed:timeout' if sig == 14 else f'killed:signal{sig}', f'{m} shard {j} after {games} games'
                    if p.returncode == 3:
                        gi = int(out.split()[1])
                        games += order.index(gi) + 1
                        diff, why = confirm(k, m, s[gi])
                        if diff:
                            return k, 'killed', f'{m} {os.path.basename(s[gi])} key {out.split()[2]} game {games}'
                        say(f'mutant {k}: {m} {s[gi]} differs from the record but the verifier passes it ({why})')
                        order = order[order.index(gi) + 1:]
                        continue
                    if p.returncode == 86:  # the check build's cache audit (src/ph_shadow.c): a cache disagrees with stock's state
                        return k, 'killed:shadow', f'{m} shard {j} after {games} games'
                    if p.returncode in (5, 6):  # phv --ckpt: the checkpoint did not load, or the probes changed across it
                        return k, 'killed:ckptload' if p.returncode == 5 else 'killed:ckptprobe', f'{m} shard {j} after {games} games'
                    if p.returncode != 0:
                        return k, f'error:rc{p.returncode}', f'{m} shard {j}'
                    games += len(order)
                    order = []
        return k, 'survived-cap' if capped else 'survived', str(games)
    todo = [k for k in muts if k not in done]
    say(f'{len(muts)} mutants selected, {len(todo)} to run, {o.jobs} jobs')
    t0, n = time.time(), 0
    with cf.ThreadPoolExecutor(o.jobs) as ex:
        for f in cf.as_completed([ex.submit(one, k) for k in todo]):
            k, v, det = f.result()
            with lock:
                rf.write(f'{k}\t{v}\t{det}\n'), rf.flush()
            n += 1
            if n % 200 == 0:
                say(f'{n}/{len(todo)} done, {time.time() - t0:.0f} s')
    say(f'finished {n} in {time.time() - t0:.0f} s')
    report(o.out)


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['gen'] and len(a) >= 4:
        gen(a[1], a[2], a[3], a[5] if len(a) > 5 and a[4] == '--drop' else os.path.join(a[3], 'drop.txt'))
    elif a[:1] == ['drop'] and len(a) == 3:
        sys.exit(0 if drop_from_log(a[1], a[2]) else 1)
    elif a[:1] == ['run']:
        run(a[1:])
    elif a[:1] == ['tests']:
        tests(a[1:])
    elif a[:1] == ['compiled'] and len(a) == 2:
        compiled(a[1])
    elif a[:1] == ['report'] and len(a) == 2:
        report(a[1])
    else:
        print(__doc__)
        sys.exit(2)
