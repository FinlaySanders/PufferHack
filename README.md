# PufferHack

PufferHack is NetHack for reinforcement learning, built for [PufferLib](https://github.com/PufferAI/PufferLib). It plays the
same game as stock [NLE](https://github.com/NetHack-LE/nle) from the same seed and keys: NetHack 3.6.6 as NLE 0.9.0 plays it,
or 3.6.7 as NLE 1.3.0 with `version = 367`. It steps many games in one process, about 6-7x as many keys per second as stock
NetHack run its fastest way and 11x as many as NLE runs it.

## How well it works

<!-- status: verify/tools/status.py RUNDIR --write -->
![status](docs/status.svg)

Every recorded game replayed on PufferHack and on stock NLE, as NetHack 3.6.6 and 3.6.7 and in every mode the verifier has: **identical** at every key; **known difference** where the game differs exactly as `verify/known.tsv` pins (almost all reach a stock bug PufferHack fixes, below); **both crash** where stock itself crashes. **Runs** counts the verifier runs of each corpus that gave their expected result. The speed rows are the stock timing in `bench/stock.tsv`, without PGO. Engine `4bfd8efc50a5d4ed` at 374ed26, checked 2026-12-05 (`verify/tools/status.py`).
<!-- /status -->

## The same game

`verify/` replays recorded games on PufferHack and on stock NLE built from its own source, and compares them after every key:
both random-number streams, the messages, the whole game state and every observation. Every run plants faults and fails
unless it reports each one, and the corpora catch 66% of the mutants of PufferHack's changed lines that any game reaches
(`verify/README.md`).

The one exception is where stock corrupts its own memory: it frees an object twice, keeps moving a monster it has killed, or
leaves the map pointing at a monster that is not there. Up to that point both play the same game. After it, stock's game
depends on what is left in freed memory and can crash or hang, which a training environment must not do, so PufferHack fixes
the bug, with NetHack 3.7's own fix where there is one. `DEVIATIONS.md` lists every such case, and `verify/known.tsv` pins
each recorded game that reaches one with the exact result it must give. In a trained agent's games, 0.9% reach one, all late
in long games.

## Fast

NLE loads a fresh copy of NetHack for every game, because NetHack keeps its game in global variables. PufferHack moves them
into a per-game context, so all the games of a process share one copy of the code, and it adds fast paths that make the same
random draws in the same order. `bench/README.md` says where the speed comes from and how to time it, and
`docs/SUBSYSTEMS.md` where each key's time goes.

## Use

```
make && make test # build/libpufferhack.so, the game data and the API tests, with gcc and make only
make pgo # a profile-guided build/pgo/libpufferhack.so, about 11% faster on young games
make verify && verify/corpora/fetch.sh # the verifier, stock NLE built from its sdist, and the recorded games
verify/certify.sh full build --out verify/runs/full # every verifier run, about 11 minutes on 8 cores
verify/tools/status.py verify/runs/full --write # the chart above, from that run
```

The C API is `include/pufferhack.h`, with a complete example in `tests/smoke.c`, and PufferLib's NetHack environment builds
and links it for you. The recorded games are not yet published: set `CORPORA_DIR` to a directory holding their tarballs.

Licensed under the NetHack General Public License. Credits are in `NOTICE` and `docs/PROVENANCE.md`.
