#!/bin/sh
# tests/run.sh BUILD: run the tests (make test builds them into BUILD/test) against BUILD's library and game data. Prints
# "ok NAME" for each and stops at the first failure with its output; then checks that no test wrote into the game data
# and that no game left its private directory behind.
B=$(cd "${1:-build}" && pwd) || exit 1
T=$B/test D=$B/dat
cd "$(dirname "$0")/.." || exit 1
rm -rf "$T/hack" "$T/hackB" "$T/config.d" "$T/keylog.d" "$T/keylog367.d" "$T/stopped.d"
cp -r "$D" "$T/hack" && cp -r "$D" "$T/hackB" && mkdir -p "$T/config.d" || exit 1
printf 'OPTIONS=name:Agent,role:Val,race:human,gender:female,align:neutral,!autopickup,nobones,nolegacy,disclose:-i -a -v -g -c -o\n' > "$T/nhrc"
printf 'OPTIONS=name:Agent,role:Val,race:human,gender:female,align:neutral,nosuchoption\n' > "$T/badrc"
touch "$T/stamp"
ls -d "${TMPDIR:-/dev/shm}"/pufferhack-* /tmp/pufferhack-* 2>/dev/null | sort > "$T/vardirs.before"
n=0

run() {  # run LABEL TEST ARGS...
    label=$1 t=$2; shift 2
    if out=$(TMPDIR= "$T/$t" "$@" 2>&1); then echo "ok $label"; n=$((n + 1)); else printf '%s\n' "$out"; echo "FAIL $label"; exit 1; fi
}

run smoke smoke "$D" "$T/nhrc"
run build build "$D" "$T/nhrc"
run kitkeep kitkeep "$D" "$T/nhrc"
run movesused movesused "$D" "$T/nhrc"
run engrid engrid "$D"
run wishid wishid "$D"
run kprops kprops "$D"
run idpref idpref "$D"
run tried tried "$D"
run floor floor "$D"
run route route "$D"
run badoptions badoptions "$T/hack" "$T/badrc"
run teardown teardown "$D" "$T" tests/teardown.keys
run rndargs rndargs
run caches caches "$T/hack" "$T/hackB" "$T"
run latebind latebind "$T/hack"
run ckptopts ckptopts "$T/hack"
run ckpt_save ckpt_save "$T/hack"
run ckpt_history ckpt_history "$T/hack"
run ckpt_diff ckpt_diff "$D"
run config config "$D" "$T/config.d"
run keylog keylog "$D" "$T/keylog.d" 20 1000
run "keylog 3.6.7" keylog "$D" "$T/keylog367.d" 20 1000 367
run stopped stopped "$D" "$T/stopped.d"

[ -z "$(find "$D" -newer "$T/stamp")" ] || { echo "FAIL: a test wrote into the game data"; exit 1; }
left=$(ls -d "${TMPDIR:-/dev/shm}"/pufferhack-* /tmp/pufferhack-* 2>/dev/null | sort | comm -13 "$T/vardirs.before" -)
[ -z "$left" ] || { printf '%s\n' "$left"; echo "FAIL: a game left its private directory behind"; exit 1; }
echo "$n tests passed"
