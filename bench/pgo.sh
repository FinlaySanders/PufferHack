#!/bin/bash
# pgo.sh: a profile-guided build of the engine in build/pgo/ (make pgo). The profile comes from games the bench does not time:
# bench/pgo-train.tar.gz holds 48 champion games (keys 2,000-3,999) and 48 young games (keys 0-999) from the ci corpus, while
# the bench plays the trained corpus. PGO_TRAIN=DIR trains on DIR/young.tsv and DIR/mature.tsv instead (paths relative to
# DIR). One pinned worker, 37 games per core, trainer fills. GCC keys its profiles by object path, so both phases build in the
# same directory: instrumented, trained, then rebuilt from the profiles (-fprofile-partial-training keeps untrained code
# optimised as without PGO). Compare it with the plain build: bench/ab.sh build build/pgo, or bench/history.sh build/pgo LABEL.
set -e
B=$(cd "$(dirname "$0")" && pwd); R=$(cd "$B/.." && pwd); P=$R/${PGO_BUILD:-build/pgo}; CPU=${CPU:-2}
CF="-fno-semantic-interposition -march=x86-64-v3 -fno-stack-protector -fcf-protection=none -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-clash-protection -O3 -DNDEBUG"
rm -rf "$P"
mkdir -p "$P"
if [ -n "$PGO_TRAIN" ]; then T=$(cd "$PGO_TRAIN" && pwd); else tar -xzf "$B/pgo-train.tar.gz" -C "$P"; T=$P/pgo-train; fi
for w in young mature; do sed "s|^keys/|$T/keys/|" "$T/$w.tsv" > "$P/train_$w.tsv"; done
make -C "$R" -s BUILD=${PGO_BUILD:-build/pgo} CFLAGS="$CF -fprofile-generate=$P/prof -fprofile-update=prefer-atomic" all > /dev/null 2>&1
for w in young mature; do "$B/phbench" "$P/train_$w.tsv" --lib "$P" --games-per-core 37 --cpus $CPU --trainer > /dev/null; done
rm -rf "$P/obj" "$P/libpufferhack.so"
make -C "$R" -s BUILD=${PGO_BUILD:-build/pgo} CFLAGS="$CF -fprofile-use=$P/prof -fprofile-partial-training -Wno-missing-profile" lib > /dev/null 2>&1
echo "${PGO_BUILD:-build/pgo}: profile-guided build trained on $(wc -l < "$P/train_young.tsv") young and $(wc -l < "$P/train_mature.tsv") mature games ($(ls "$P/prof" | wc -l) profile files)"
