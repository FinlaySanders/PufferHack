#!/bin/bash
# lists.sh: the two workloads from the trained-policy corpus (verify/corpora/fetch.sh): young.tsv = keys 0-999 of every game
# with 1,000 keys, mature.tsv = keys 8,000-9,999 of every game with 10,000 (the first 8,000 replay untimed)
B=$(cd "$(dirname "$0")" && pwd); T=$B/../verify/corpora/data/trained.tsv
[ -f "$T" ] || { echo "lists.sh: $T missing: run verify/corpora/fetch.sh" >&2; exit 1; }
awk -F'\t' -v d="../verify/corpora/data/" '$1 == "keys_trained" && $4 >= 1000 {print d $2 "\t0\t1000"}' "$T" > "$B/young.tsv"
awk -F'\t' -v d="../verify/corpora/data/" '$1 == "keys_trained" && $4 >= 10000 {print d $2 "\t8000\t10000"}' "$T" > "$B/mature.tsv"
echo "young $(wc -l < "$B/young.tsv") games, mature $(wc -l < "$B/mature.tsv") games"
