#!/bin/bash
# mutate.sh RUN [--jobs N] [--sample N] [--modes default,bindall,ckpt]: how much of the changed code the quick tier's games would
# catch going wrong. tools/mutate.py compiles every mutant of the lines PufferHack changed from stock into one library
# (RUN/tree, mutant schemata: PH_MUT=K switches mutant K on), the unmutated build is certified against stock, every game's
# per-key hashes and reached sites are recorded once, and each mutant replays only the games that reach it, stopping at the
# first key that differs from the record (which certify.sh then confirms on that game). RUN/report.md has the score and the
# surviving mutants. Needs the stock reference (make -C verify stock) and the corpora (corpora/fetch.sh).
set -e
V=$(cd "$(dirname "$0")" && pwd); R=$(cd "$V/.." && pwd); RUN=$1; shift || true
[ -n "$RUN" ] || { echo "usage: mutate.sh RUN [--jobs N] [--sample N] [--modes default,bindall,ckpt]" >&2; exit 2; }
J=$(nproc); PASS=()
while [ $# -gt 0 ]; do case $1 in --jobs) J=$2; PASS+=(--jobs $2); shift 2;; --sample|--modes|--seed) PASS+=($1 $2); shift 2;; *) echo "mutate.sh: $1?" >&2; exit 2;; esac; done
mkdir -p $RUN; T=$RUN/tree; S=$V/stock/build/src/nle-0.9.0
[ -d $S ] || { echo "mutate.sh: no stock source in $S (make -C verify stock)" >&2; exit 1; }
for it in 1 2 3 4 5 6 7 8; do
  python3 -I $V/tools/mutate.py gen $R $S $T
  if make -C $T -k -j$J lib > $RUN/build.log 2>&1; then ok=1; break; fi
  python3 -I $V/tools/mutate.py drop $T $RUN/build.log || { echo "mutate.sh: the schemata build fails ($RUN/build.log)" >&2; exit 1; }
done
[ -n "$ok" ] || { echo "mutate.sh: no compiling schemata build after 8 rounds" >&2; exit 1; }
rm -rf $T/build/dat && cp -r $R/build/dat $T/build/dat # the game data is the root build's (the data tools link engine sources)
python3 -I $V/tools/mutate.py compiled $T # sites in preprocessor branches the build does not compile: reported apart
if [ ! -f $RUN/gate.ok ]; then
  # the unmutated schemata build must play every game of the tier as stock does, or no mutant result means anything
  $V/certify.sh quick $T/build --jobs $J --out $RUN/gate > $RUN/gate.txt 2>&1 || { echo "mutate.sh: the unmutated schemata build fails the quick tier ($RUN/gate.txt)" >&2; exit 1; }
  touch $RUN/gate.ok
fi
python3 -I $V/tools/mutate.py run $T $RUN --verify $V --dat $R/build/dat "${PASS[@]}"
