#!/bin/bash
# certify_run.sh LOGDIR LIBDIR [--jobs N] [--out DIR]: the certificate of a run's games. Every key log under LOGDIR (written with
# include/ph_keylog.h while the run played) is replayed on the engine library LIBDIR and on stock NLE in the trainer's mode:
# partial fills with nle_obs_refresh after the start and every key, every probe after every key, the logs' own options on both
# sides. Under the trainer's !status_updates stock fills no status line: blstats are compared with the stock adapter's
# reference (--status-ref: what stock's status line would show, kept from stock's state at its bot() and timebot() calls).
# Writes OUT/CERT.txt (libraries, digest ids, games, keys, the verdict, the games that differ) and exits 0 when every game is
# identical with the negative controls caught.
set -o pipefail
V=$(cd "$(dirname "$0")" && pwd)
D=$1; L=$2; shift 2 || { echo "usage: certify_run.sh LOGDIR LIBDIR [--jobs N] [--out DIR]" >&2; exit 2; }
JOBS=$(nproc); OUT=
while [ $# -gt 0 ]; do case $1 in --jobs) JOBS=$2; shift 2;; --out) OUT=$2; shift 2;;
  *) echo "certify_run.sh: unknown argument $1" >&2; exit 2;; esac; done
[ -d "$D" ] && [ -f "$L/libpufferhack.so" ] || { echo "usage: certify_run.sh LOGDIR LIBDIR [--jobs N] [--out DIR]" >&2; exit 2; }
OUT=${OUT:-$D/cert}; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd); L=$(cd "$L" && pwd)
find "$(cd "$D" && pwd)" -name '*.keys' -not -path "$OUT/*" | sort > "$OUT/logs.lst"
N=$(wc -l < "$OUT/logs.lst")
[ "$N" -gt 0 ] || { echo "certify_run.sh: no key logs under $D" >&2; exit 2; }
# the NetHack the games played (ph_keylog.h's V line): one run, one version
NV=$(xargs -d '\n' grep -l -m1 '^V 367$' < "$OUT/logs.lst" | wc -l)
[ "$NV" = 0 ] || [ "$NV" = "$N" ] || { echo "certify_run.sh: $NV of $N logs played NetHack 3.6.7, the rest 3.6.6: certify them apart" >&2; exit 2; }
VER=366; [ "$NV" = "$N" ] && VER=367
ok=1
for p in run; do
  "$V/certify.sh" --corpus "$OUT/logs.lst" --lib "$L" --jobs "$JOBS" --version $VER --partial --probes --bind-all --status-ref --out "$OUT/$p" \
    > "$OUT/$p.txt" 2>&1
  grep -q '^result  PASS' "$OUT/$p.txt" || ok=0
done
{
  echo "certificate of $N games of NetHack $(echo $VER | sed 's/./&./g; s/\.$//') under $(cd "$D" && pwd), $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "engine  $L/libpufferhack.so sha256 $(sha256sum < "$L/libpufferhack.so" | cut -d' ' -f1)"
  grep -E '^(stock   /|digest |harness )' "$OUT/run/summary.txt" | sed 's/^/        /;s/^        //'
  for p in run; do
    echo "pass $p: $(grep -E '^stock   (PASS|FAIL)' "$OUT/$p/summary.txt" | sed 's/^stock   //')"
    echo "        $(grep -E '^control' "$OUT/$p/summary.txt")"
    echo "        $(grep -E '^result' "$OUT/$p/summary.txt")"
    grep -v -E ' IDENTICAL ' "$OUT/$p/verdict.txt" 2>/dev/null | sed 's/^/        differs: /' | cut -c1-200
  done
  [ $ok = 1 ] && echo "CERTIFIED: every game identical to stock NLE at every key" || echo "NOT CERTIFIED"
} > "$OUT/CERT.txt"
cat "$OUT/CERT.txt"
[ $ok = 1 ]
