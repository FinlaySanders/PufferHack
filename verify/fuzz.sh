#!/bin/bash
# fuzz.sh TREE RUN [--jobs N] [--games N] [--maxkeys N] [--seeds LIST]: coverage-guided games over the changed code (src/phfuzz.c) on the
# mutant-schemata build TREE (tools/mutate.py gen), starting from the coverage of RUN (a tools/mutate.py run directory, whose
# record holds what the corpora reach). New games go to RUN/fuzz/new; RUN/fuzz/summary.txt says what they reach, and every
# new game is certified against stock (certify.sh --corpus), so a game that plays differently on stock is a finding. The search
# starts from recorded games too: LIST, by default the trained-policy and reach corpora (the games stock aborts on, and the known
# differences, left out: their continuations would differ for the known reason).
set -e
V=$(cd "$(dirname "$0")" && pwd); R=$(cd "$V/.." && pwd); T=$1; RUN=$2; shift 2
J=$(nproc); G=2000; MK=3000; SEEDS=
while [ $# -gt 0 ]; do case $1 in --jobs) J=$2; shift 2;; --games) G=$2; shift 2;; --maxkeys) MK=$2; shift 2;; --seeds) SEEDS=$2; shift 2;;
  *) echo "fuzz.sh: $1?" >&2; exit 2;; esac; done
F=$RUN/fuzz; mkdir -p $F/new
python3 -I - "$T" "$RUN" "$F/cover.bin" <<'PY'
import os, struct, sys, glob
t, run, out = sys.argv[1:]
n = int(open(os.path.join(t, 'src', 'ph_mut.c')).read().split('#define PH_MUT_N ')[1].split()[0])
cov = bytearray(n + 1)
for f in glob.glob(os.path.join(run, '*', 's*', 'reach.bin')):
    for gi, k, fk in struct.iter_unpack('III', open(f, 'rb').read()):
        cov[k] = 1
if os.path.exists(out):
    old = open(out, 'rb').read()
    cov = bytearray(a | b for a, b in zip(cov, old)) if len(old) == len(cov) else cov
open(out, 'wb').write(cov)
print(f'cover: {sum(cov)} of {n} sites reached by the corpora')
PY
grep '^R ' $V/corpora/data/keys_fz2plain/$(ls $V/corpora/data/keys_fz2plain | head -1) | cut -c3- > $F/nhrc
if [ -z "$SEEDS" ]; then
  SEEDS=$F/seeds.txt; AB=$( (grep -v '^#' $V/stock/aborts.tsv | cut -f1; grep -v '^#' $V/known.tsv | cut -f2) | sed 's/$/.keys/' | paste -sd'|')
  cat $V/corpora/data/trained.tsv $V/corpora/data/reach.tsv 2> /dev/null | awk -F'\t' -v d=$V/corpora/data/ '$1 ~ /^keys_/ {print d $2}' \
    | grep -vE "$AB" > $SEEDS
fi
B=$(ls $F/new | wc -l); SEED0=$(( $(date +%s) % 100000 ))
for j in $(seq 1 $J); do
  $V/build/phfuzz $F/new --lib $T/build --dat $R/build/dat --cover $F/cover.bin --rc $F/nhrc --seed $((SEED0 * 100 + j)) \
    --games $G --maxkeys $MK $([ -s "$SEEDS" ] && echo --seeds $SEEDS) > $F/w$j.log 2>&1 &
done
wait
A=$(ls $F/new | wc -l)
echo "fuzz: $((A - B)) new games ($A in all), $(python3 -I -c "print(sum(open('$F/cover.bin','rb').read()))") sites reached" | tee $F/summary.txt
ls -d $F/new/*.keys $F/new/crash/*.keys 2> /dev/null > $F/new.list || true
$V/certify.sh --corpus $F/new.list --lib $R/build --jobs $J --out $F/cert > $F/cert.txt 2>&1 || true
# a game stock aborts on (a stock panic) is not a difference when the engine matches every line stock wrote: aborts.tsv material
D=$(grep -vcE ' (IDENTICAL|ABORTED_BOTH)( |$)' $F/cert/verdict.txt || true); A=$(grep -c ' ABORTED_BOTH' $F/cert/verdict.txt || true)
if [ "$D" = 0 ]; then echo "fuzz: stock agrees on every new game ($A ended in a stock abort the engine matches up to it)" | tee -a $F/summary.txt
else echo "fuzz: stock DIFFERS on $D new games: $F/cert/verdict.txt, $F/cert/divergences.txt" | tee -a $F/summary.txt; fi
