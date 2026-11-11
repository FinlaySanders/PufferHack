#!/bin/bash
# ab.sh LIB_A LIB_B [WORKLOAD] [GAMES_PER_CORE] [ROUNDS] [phbench options]: A and B in ABBA order, ROUNDS times, on one
# workload (young or mature, default mature; 37 games per core; 3 rounds); prints each arm's median keys/s and B/A
B=$(cd "$(dirname "$0")" && pwd); A1=$1; A2=$2; W=${3:-mature}; G=${4:-37}; R=${5:-3}; shift 5 2>/dev/null || shift $#
[ -f "$A1/libpufferhack.so" ] && [ -f "$A2/libpufferhack.so" ] || { echo "usage: ab.sh LIB_A LIB_B [young|mature] [G] [ROUNDS]" >&2; exit 2; }
[ -f "$B/$W.tsv" ] || bash "$B/lists.sh" > /dev/null || exit 1
a=(); b=()
for r in $(seq 1 $R); do
  for arm in A B B A; do
    if [ $arm = A ]; then v=$("$B/phbench" "$B/$W.tsv" --lib "$A1" --games-per-core $G "$@" | awk '{print $2}'); a+=($v)
    else v=$("$B/phbench" "$B/$W.tsv" --lib "$A2" --games-per-core $G "$@" | awk '{print $2}'); b+=($v); fi
    echo "round $r $arm $v"
  done
done
python3 -I -c "
import statistics as s, sys
a = [float(x) for x in sys.argv[1].split()]; b = [float(x) for x in sys.argv[2].split()]
ma, mb = s.median(a), s.median(b)
print(f'A {ma:.0f} keys/s ({min(a):.0f}-{max(a):.0f})  B {mb:.0f} keys/s ({min(b):.0f}-{max(b):.0f})  B/A {mb / ma:.4f}')
" "${a[*]}" "${b[*]}"
