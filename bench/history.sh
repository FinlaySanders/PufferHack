#!/bin/bash
# history.sh LIBDIR LABEL [CPUS]: the standard grid on one build, appended to bench/history.tsv: young and mature x 1, 37 and
# 128 games per core x per-key fills and the trainer's fills (--trainer), 3 repetitions each with the cells interleaved, on
# CPUS (default the 8 P-cores of a 14900K: 0,2,...,14). Run on a quiet machine; bench/report.py reads the history.
set -e
B=$(cd "$(dirname "$0")" && pwd); L=$(cd "$1" && pwd); LABEL=$2; CPUS=${3:-0,2,4,6,8,10,12,14}
[ -f "$L/libpufferhack.so" ] && [ -n "$LABEL" ] || { echo "usage: history.sh LIBDIR LABEL [CPUS]" >&2; exit 2; }
[ -f "$B/young.tsv" ] || bash "$B/lists.sh" > /dev/null
SRC=$(git -C "$B/.." rev-parse --short HEAD 2> /dev/null)$(git -C "$B/.." diff --quiet 2> /dev/null || echo +); SHA=$(sha256sum < "$L/libpufferhack.so" | cut -c1-12)
for rep in 1 2 3; do
  for w in young mature; do for g in 1 37 128; do for t in "" --trainer; do
    P=$([ $w = young ] && echo 4 || echo 2)
    out=$("$B/phbench" "$B/$w.tsv" --lib "$L" --games-per-core $g --cpus $CPUS --passes $P $t)
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$(date -u +%FT%TZ)" "$LABEL" "$SRC" "$SHA" $w $g "${t:+trainer}" "$CPUS" \
      "$(echo "$out" | awk '{print $2}')" "$(echo "$out" | awk '{print $4}')" >> "$B/history.tsv"
  done; done; done
done
python3 -I "$B/report.py" "$LABEL"
