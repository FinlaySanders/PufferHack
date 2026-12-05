# PufferHack

PufferHack is NetHack for reinforcement learning, built for [PufferLib](https://github.com/PufferAI/PufferLib). A game plays
NetHack 3.6.6, or NetHack 3.6.7 with `version = 367`: the same game stock [NLE](https://github.com/NetHack-LE/nle) 0.9.0 or
NLE 1.3.0 plays from the same seed and keys, except where stock corrupts its own memory. There PufferHack fixes the bug, the
way NetHack 3.7 does where it has a fix, and lists the case in `DEVIATIONS.md`. It steps many games in one process, about
6-7x as many keys per second as stock NetHack run its fastest way and about 11x as many as NLE runs it.

```
make # build/libpufferhack.so and the game data, with gcc and make only
make test # the API tests (tests/README.md)
```

The C API is `include/pufferhack.h`, with a complete example in `tests/smoke.c`. PufferLib's NetHack environment builds and
links it for you.

## How well it works

<!-- status: verify/tools/status.py RUNDIR --write -->
![status](docs/status.svg)

Every recorded game replayed on PufferHack and on stock NLE, as NetHack 3.6.6 and 3.6.7 and in every mode the verifier has: **identical** at every key; **known difference** where the game differs exactly as `verify/known.tsv` pins (almost all reach a stock bug PufferHack fixes, below); **both crash** where stock itself crashes. **Runs** counts the verifier runs of each corpus that gave their expected result. The speed rows are the stock timing in `bench/stock.tsv`, without PGO. Engine `4bfd8efc50a5d4ed` at a270dc8, checked 2026-12-05 (`verify/tools/status.py`).
<!-- /status -->

## Is it the same game?

`verify/` replays recorded games on PufferHack and on stock NLE, built untouched from its own source, side by side. After
every key it compares:
- both random-number streams, whole;
- the message, the hero's position, the turn, and whether the game is over;
- 24 sections of game state (hero, monsters, objects, every map cell, timers, shops and the rest);
- every answer of the probe API (shop prices, intrinsics, the terrain underfoot and so on) against the same quantity computed
  from stock's state;
- every observation buffer.

A game passes when the two engines agree on all of it at every key. A build passes when every game passes, or differs
exactly as a pinned list of known differences says (below).

The recorded games:

| corpus | games | keys | what |
|---|---|---|---|
| `ci` | 11,416 | 23.1M | scripted coverage games, a fuzzer's games (each runs changed code no earlier game ran), wizard-mode scenarios |
| `reach` | 6,000 | 10.0M | generated games that reach the quests, Sokoban, Minetown, the Planes, artifacts and shops |
| `trained` | 1,995 | 17.7M | a trained agent's games, recorded through PufferLib |
| `regress` | 78 | 46K | logs of fixed bugs, and of checkpoints, `/dev/urandom` seeding and options NetHack rejects |

Each corpus runs several ways: with the observation buffers bound as the trainer binds them and with every buffer bound;
with a checkpoint saved and restored every 97 keys and every probe called after every key; with the trainer's partial
observation fills; and as NetHack 3.6.7 against NLE 1.3.0. `verify/certify.sh quick` runs the `ci` and `regress` runs (about
3 minutes on 8 cores), `full` adds `reach` and `trained` (about 11 minutes).

The checker is checked too:
- **Planted faults.** Every run plants faults in identical games, in the comparison and as real changes poked into the live
  game, and fails unless each is reported at its key.
- **Mutation testing.** `verify/mutate.sh` makes a mutant of every line PufferHack changed from stock (a condition negated,
  an operator swapped). The corpora catch 66% of the 8,486 mutants any game reaches. Most survivors in a sample only change
  speed (a fast path skipped, a prefetch dropped), which no behaviour test can catch.
- **The check build.** `make shadow` builds an engine that recomputes every cache it keeps from the plain game state after
  every key, and aborts at the first that disagrees, whether or not the game has used the wrong value yet.

What a pass does not prove: anything about games outside the corpora. `verify/README.md` covers what is compared, how to
read a certificate, and what a pass does and does not cover.

### Where it differs from stock

`DEVIATIONS.md` lists every known difference: 62 kept on purpose and 47 found and fixed. The kept ones are:
- **seeded clocks:** the moon phase, night, and the hero's birthday (which names shops and sets prices) come from the game's
  seed, not the wall clock;
- **fixes where stock crashes, hangs or corrupts its memory** (frees an object twice, keeps using a monster it has killed,
  leaves the map pointing at a monster that is not there), NetHack 3.7's own fix where it has one;
- **gcc's argument evaluation order,** pinned at the 172 calls where C leaves it open, so the game is the one gcc-built NLE
  plays, on any compiler;
- **observation and API extensions** stock has no counterpart for.

Why fix stock's memory bugs instead of copying them? Up to the bug, stock's game is well defined and PufferHack plays it
exactly. After it, stock's game can depend on what is left in freed memory, so it can change with the allocator, the build or
the machine, and it can crash or hang. A training environment must not hang, and an agent that plays billions of steps finds
such corners and can learn to exploit them. Copying the broken state on purpose would also mean keeping, in the engine's
fast paths, a game the rest of the engine assumes cannot happen.

The cost is that a game which reaches one of these bugs plays on differently from stock. The pinned list
(`verify/known.tsv`) holds every game the corpora play differently, each with the exact verdict it must give, so that any
other change still fails the run:

| class | games | why |
|---|---|---|
| D4 | 1 | stock reads a wand its own zap destroyed; whether its game differs depends on its heap |
| D5 | 2 | stock's own game changes with the `status_updates` option, which default mode cannot keep |
| D6 | 2 | stock prints a message from a freed monster; the game is identical |
| D7 | 1 | X-petmoved: a confused pet engulfs the hero; stock then moves it from a square it has already left |
| D8 | 43 | X-meltdrown (NetHack 3.7): a monster drowns in ice its own fire trap melted; stock keeps moving it |
| D9 | 35 | X-screarth (NetHack 3.7): a monster killed by its own scroll of earth; stock frees the scroll twice |
| D10 | 5 | X-guardhero: stock can move the vault guard onto the hero's square |

In the trained agent's games, 18 of 1,995 (0.9%) differ from stock at some point, all late in long games. Games where stock
itself crashes are listed in `verify/stock/aborts.tsv` (15) and must crash there.

## How fast is it?

The chart's speed rows come from one timing against stock NLE 0.9.0, on 2026-11-10 (`bench/stock.tsv`, with the method). Both
sides played the same recorded keys: **mature** is keys 8,000-9,999 of long games by a trained agent, **young** is keys 0-999.
**stock** is NetHack run its fastest way, a process per game sharing one copy of the library; **NLE as it ships** loads a
copy of the library for every game. Over the full grid of 1, 37 and 128 games per core, stock was faster nowhere: the
closest is one game per core on young games, where PufferHack is 3.9x faster. Stock was timed with a harness that is not
part of this repository, on the engine this repository was carved from.

Where the speed comes from:
- **One copy of the code for every game.** NetHack keeps its game in global variables, so NLE loads a fresh copy of the
  library for every game: 37 games on a core run 37 copies of 3 MB of code. PufferHack moves every global into a per-game
  context (`struct nh_ctx`, `include/nh_ctx_gen.h`) and steps all the games of a process on one copy, each in its own
  coroutine. In the timing above, sharing the code alone made stock 1.6-3.4x faster.
- **Faster hot paths that play the same game.** Monster turns are 45% of young play and 69% of mature play. Far monsters
  take a data-oriented fast path (`dochug_fast`) that makes the same random draws in the same order. Small allocations come
  from a size-class pool (`src/nh_pool.c`), random numbers from a buffer refilled 256 at a time, and vision and other derived
  state from caches that the check build audits.
- **Only the observations asked for.** Between keys the trainer's partial fill exports the program state, the misc flags and
  the message; the full buffers only when asked.
- **Profile-guided builds.** `make pgo` builds `build/pgo/libpufferhack.so`, about 11% faster on young games and 3% on
  mature ones.

`bench/` times the engine alone on recorded games, for comparing one build of PufferHack with another (`make bench`,
`bench/README.md`). `docs/SUBSYSTEMS.md` breaks a key's cost down by subsystem and says what a faster version of each must
keep.

## Running the checks

```
make verify # the verifier and the stock reference (downloads NLE 0.9.0's sdist)
verify/corpora/fetch.sh # the recorded games
verify/certify.sh quick build # about 3 minutes on 8 cores
verify/certify.sh full build --out verify/runs/full # quick plus the reach and trained corpora, about 11 minutes
verify/tools/status.py verify/runs/full --write # docs/status.svg and the README's status block from that run
make bench && bench/phbench bench/mature.tsv --lib build --games-per-core 37
```

The corpora are not yet published as release assets: set `CORPORA_DIR` to a directory that holds the tarballs.

## Files

| path | what |
|---|---|
| `src/`, `include/`, `win/rl/` | the engine, the C API and the RL window port |
| `verify/` | the comparison with stock (`verify/README.md`) |
| `bench/` | the throughput benchmark and the PGO build (`bench/README.md`) |
| `tests/` | the API tests |
| `DEVIATIONS.md` | every known difference from stock |
| `docs/SUBSYSTEMS.md` | where a key's time goes, subsystem by subsystem |
| `docs/DETERMINISM.md` | why same-seed NetHack games can differ, and how PufferHack pins each cause |
| `docs/CHECKPOINT.md` | checkpoints: what one holds, loading and checking |

Licensed under the NetHack General Public License. Credits are in `NOTICE` and `docs/PROVENANCE.md`.
