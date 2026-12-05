# verify: PufferHack against stock NLE

`verify/` replays recorded games on PufferHack and on untouched stock NLE side by side, and compares them after every key:
- both random-number streams, whole;
- the message, the hero's position and the turn, and whether the game is over;
- 24 sections of game state: the hero, every monster and object, every map cell, timers, shops and the rest;
- every answer of PufferHack's probe API, against the same quantity computed from stock's state;
- every bound observation buffer.

A game is the same when the two agree on all of it at every key. A build passes when every game is the same, or ends exactly
as `expected.tsv` says it must.

## Running it

```
make verify # compare, and the stock references built from their pinned sdists (needs cmake, patch, curl)
verify/run.sh fetch # the release corpora into verify/data (CORPORA_DIR=a directory with the tarballs)
verify/run.sh check build # every pass, about 40 minutes on 16 cores; --quick leaves out reach and trained
verify/run.sh pass build ci+excluded --bind-all # one pass, with any of compare's options
verify/chart.py verify/runs/CHECK --write # the README's chart and caption from a check's output
```

It needs gcc, g++, GNU make, python3 (standard library), sha256sum, GNU tar and gzip, and a writable `/dev/shm`. A run
writes `OUT/summary.txt` (provenance and the verdict), `OUT/verdict.txt` (a line per game), `OUT/divergences.txt` (the first
differing key and field of every game that is not identical), `OUT/summary.json` and `OUT/timing.tsv`.

## Files

| file | what |
|---|---|
| `run.sh` | the pins, the passes and the commands above: building stock, fetching and packing the corpora, a pass, a check |
| `compare.c` | the one loop that plays a game on either engine, and everything around it: workers, reruns, the verdict, the planted controls |
| `keys.h` | the key log: settings, keys, and events between keys |
| `expected.tsv` | every game expected to differ from stock or crash, with the exact result it must give |
| `games.tsv` | every recorded game, pinned by sha256: the logs in `bugs/`, and the release tarballs holding the rest |
| `bugs/` | the regression logs: every engine bug found against stock, its control, and the seeding cases (`bugs/README.md`) |
| `chart.py` | the README's status chart |
| `../src/ph_digest.c` | the fingerprint: built into the engine, and with `-DPHD_STOCK` against each stock reference's headers |

## How a game is compared

A key log holds a game's settings (seeds, clock, options, bindings, the NetHack version), then its keys. Between keys it can
hold events: `!seed CORE DISP RESEED LGEN` calls `nle_set_seed` on both engines before the next key.

`compare` plays every game of a pass on both engines with one loop. Each engine plugs in five operations: start the log's
game, play a key, fingerprint the game, print the same fields as text, end. After every key both sides fingerprint the game
and fold it into per-game chains. Engine workers play their games back to back in one process, as a trainer does, so state
leaking from one game into the next shows. Stock workers load stock once and play each game in a forked copy of that clean
process, since stock keeps its game in globals.

A game whose chains differ is replayed on both sides in fresh processes and compared key by key, then replayed once more to
its first differing key and dumped as text there, field by field. A random 0.5% of the identical games are replayed in fresh
processes too and must reproduce the main run. Until a game shows its first normal frame no hero exists (options NetHack
rejects make it prompt first), and only the observations are fingerprinted.

## The verdict

A pass is PASS when:
- the stock reference and the fingerprint definition equal their pins in `run.sh`, and every log equals its pin in `games.tsv`;
- every game is identical, or aborted on both sides where `expected.tsv` lists a stock crash, or gives exactly the line
  `expected.tsv` lists for it in that mode;
- no engine-side replay differs from the main run;
- every planted control is caught. Each pass plants N faults in the comparison (a bit of the fingerprint flipped at one key)
  and N pokes into the live engine game (one field changed after one key, by `ph_poke`), in 2N identical games at random keys,
  and each must be reported at exactly its key and component. N is 3 unless the pass says otherwise.

`--unpinned` accepts any reference and fingerprint definition both sides share, and turns PASS into UNPINNED. A pass with
`--controls 0` is UNCONTROLLED: the bad-options games spend their first keys before the hero exists, where a planted change
could go unreported.

`expected.tsv`'s classes:
- **crash:** stock itself panics, segfaults or aborts in the game (15 games); the engine must match every line stock wrote.
- **D4, D6:** stock reads freed memory (a wand its own zap destroyed; a monster in a message), so its game depends on its heap.
- **D5:** stock NLE 0.9.0's own game changes with the `status_updates` option, which default mode cannot keep (below).
- **D7 to D10:** a stock memory bug PufferHack fixes (`../DEVIATIONS.md`): from there the game plays on differently.

## The passes

`run.sh` lists them (PASSES). Each corpus runs several ways:
- **default and bind-all.** Default binds the observation buffers each log recorded, as the trainer binds them. Bind-all binds
  every buffer on both sides and keeps the log's options; stock fills the status line only through its status pipeline, so
  bind-all ignores `obs.bl` unless `--status-ref` gives stock the status reference instead, and default mode turns stock's
  `status_updates` back on.
- **checkpoints and probes** (`--ckpt 97 --probes`): every 97 keys the engine's game is saved, loaded into a fresh game of
  other seeds and settings, and played on there; every probe is called after every key. Neither may move the game.
- **partial fills** (`--partial`): the trainer's fills between keys, with a full refresh after every key.
- **NetHack 3.6.7** (`--version 367`): the engine plays 3.6.7 against NLE 1.3.0.
- **the pinned /dev/urandom** (`--urandom-fixed`): both engines read it as one fixed seed, for reseed=1 games.
- **one engine process** (`--fork-jobs 1`) for the regression logs.

| corpus | games | keys | what |
|---|---|---|---|
| `ci` | 11,416 | 23.1M | scripted coverage games, fuzzer games (each ran changed code no earlier game ran), wizard-mode scenarios |
| `reach` | 6,000 | 10.0M | generated games that reach the quests, Sokoban, Minetown, the Planes, artifacts and shops |
| `trained` | 1,995 | 17.7M | a trained agent's games (champion policy, 1B steps), recorded through PufferLib |
| regression | 82 | 46K | `bugs/`: the bugs, the seeding and checkpoint cases, the options NetHack rejects |

## The stock reference

`run.sh stock 366` builds NLE 0.9.0, the last release on NetHack 3.6.6, from its PyPI sdist; `run.sh stock 367` builds NLE
1.3.0 for NetHack 3.6.7, with the commits its CMake fetches. Each is NLE's own CMake Release build with gcc, as pip builds
it, plus one line: NetHack 3.7's `attknum = 0` in `hitum_cleave`, which 3.6.6 reads uninitialised. The `__FILE__` prefix and
the build stamp are pinned too, so with the pinned gcc (13.3.0, Ubuntu 24.04) the library is byte-identical to the pinned
one. With another compiler it says so, and a pass needs `--unpinned`. Earlier checks found stock's games stable across
builds (gcc -O2 and -O3, and NLE 1.3.0's own wheel); games where stock reads freed memory can still depend on the build.

On the stock side the clock is pinned from each game's seed (`time` and `localtime`), its coroutine stack is 256 KiB instead
of 64 KiB (deep call chains overflow the smaller one), and its observations go through the stock driver's emulation of the
engine's deliberate glyph behaviours before they are fingerprinted.

**NetHack 3.6.7.** A game started with `version = 367` plays NetHack 3.6.7 as NLE 1.3.0 does. What 3.6.7 changes:
an edged weapon or a marker engraves only as many letters as its limit (3.6.6 counted spaces); a two-handed weapon welds to a
monster's "hands"; the inventory shows a slack leash at once; a priest's protection line reads "Thou hast been rewarded for
thy devotion."; names the player types are cut to 62 characters; NLE 1.3.0 stops a launched boulder at the map's edge; and
the version strings and the `hh`, `history` and `options` texts. What both versions share is in `../DEVIATIONS.md` (V1 to
V3). With the engine at 3.6.6, 603 of the 11,416 ci games differ from NLE 1.3.0; at 3.6.7 none does. A checkpoint carries
its game's version, and a key log records it (`V 367`), so a log replays against the right reference.

## What a pass does not cover

- **Other games.** A pass is evidence about the recorded games, not a proof about all games.
- **status_updates in default mode.** Default mode compares a `!status_updates` log on the engine with stock playing with
  the option on. A game whose play depends on the option differs there by construction (D5: levitating out of a bear trap);
  such games are compared in bind-all mode.
- **Undefined behaviour in stock.** Where stock reads freed or uninitialised memory its game can depend on its heap, its
  build or its bindings (D4, D6). Where stock corrupts its own memory PufferHack fixes the bug (D7 to D10).
- **What the fingerprint does not hash:** the #overview records' feature counts (a regression game checks them through the
  screen text), and the engraving-underfoot channel (`internal[6]`), which has no stock counterpart.
- **Speed**, which `../bench/` measures.

## Changing the fingerprint

The fingerprint definition's id covers `src/ph_digest.c` and `include/ph_digest.h`; `run.sh` pins the reviewed one. A new
definition is pinned only after three coverage checks pass on it, with the stock-diff harness (not in this repository):
1. field parity: every field of the harness's independent state dump is in the fingerprint;
2. partition parity on 82 games, both sides: no two keys the state dump tells apart may fingerprint equal;
3. a poke sweep: every poke in every identical game, with and without the fingerprint's workspace.

## Measuring the verifier

On 2026-11-12 mutation testing made a mutant of every line PufferHack changed from stock (10,040 in all): the corpora caught
66% of the 8,486 that some game reaches, and most survivors in a sample only change speed. The fuzzer and scenario
generators that grew the corpora and the mutation tools live in the git history (before the restructure that introduced
`compare.c`), as does the per-library poke build they replaced.
