#!/bin/bash
# attribute.sh [GAMES_PER_CORE]: where the engine's time goes, per subsystem and function, on both workloads. Builds the engine
# with -g into build/prof/ (same code as the release build: -g changes no instruction), samples one pinned worker with
# phbench --sample and charges the samples with attribute.py. Run on a quiet machine.
set -e
B=$(cd "$(dirname "$0")" && pwd); R=$(cd "$B/.." && pwd); G=${1:-37}; CPU=${CPU:-2}
CF="-fno-semantic-interposition -march=x86-64-v3 -fno-stack-protector -fcf-protection=none -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-clash-protection -O3 -DNDEBUG -g"
make -C "$R" -s BUILD=build/prof CFLAGS="$CF" all > /dev/null 2>&1
[ -f "$B/young.tsv" ] || bash "$B/lists.sh" > /dev/null
for w in young mature; do
  "$B/phbench" "$B/$w.tsv" --lib "$R/build/prof" --games-per-core $G --cpus $CPU --passes 2 --sample "$R/build/prof/$w.samples" $TRAINER | cut -c1-120
done
python3 -I "$B/attribute.py" "$R/build/prof/libpufferhack.so" "$R/build/prof/young.samples" "$R/build/prof/mature.samples"
