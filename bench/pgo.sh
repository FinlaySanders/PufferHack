#!/bin/bash
# pgo.sh: a profile-guided build of the engine in build-pgo/, trained on games the bench does not time (held out: the ci
# corpus's champion games, keys 2,000-3,999, and its keys_both games, keys 0-999; one pinned worker, 37 games per core). GCC's profiles are keyed by the object paths, so both phases build in the same directory: instrumented, trained,
# then rebuilt from the profiles (-fprofile-partial-training keeps untrained code optimised as without PGO). Compare it with
# the plain build: bench/ab.sh build build-pgo, or bench/history.sh build-pgo LABEL.
set -e
B=$(cd "$(dirname "$0")" && pwd); R=$(cd "$B/.." && pwd); P=$R/build-pgo; CPU=${CPU:-2}
CF="-fno-semantic-interposition -march=x86-64-v3 -fno-stack-protector -fcf-protection=none -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-clash-protection -O3 -DNDEBUG"
C=$R/verify/corpora/data/ci.tsv
[ -f "$C" ] || { echo "pgo.sh: $C missing: run verify/corpora/fetch.sh" >&2; exit 1; }
awk -F'\t' -v d="$R/verify/corpora/data/" '$1 == "keys_champ" && $4 >= 4000 {print d $2 "\t2000\t4000"}' "$C" > "$B/train_mature.tsv"
awk -F'\t' -v d="$R/verify/corpora/data/" '$1 == "keys_both" && $4 >= 1000 {print d $2 "\t0\t1000"}' "$C" > "$B/train_young.tsv"
rm -rf "$P"
make -C "$R" -s BUILD=build-pgo CFLAGS="$CF -fprofile-generate=$P/prof -fprofile-update=prefer-atomic" all > /dev/null 2>&1
for w in young mature; do "$B/phbench" "$B/train_$w.tsv" --lib "$P" --games-per-core 37 --cpus $CPU --trainer > /dev/null; done
rm -rf "$P/obj" "$P/libpufferhack.so"
make -C "$R" -s BUILD=build-pgo CFLAGS="$CF -fprofile-use=$P/prof -fprofile-partial-training -Wno-missing-profile" lib > /dev/null 2>&1
echo "build-pgo: profile-guided build trained on held-out games ($(wc -l < $B/train_young.tsv) young, $(wc -l < $B/train_mature.tsv) mature; $(ls $P/prof | wc -l) profile files)"
