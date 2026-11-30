# PufferHack

PufferHack is NetHack for reinforcement learning, built for [PufferLib](https://github.com/PufferAI/PufferLib). Each game
plays NetHack 3.6.6 or, with `version = 367`, NetHack 3.6.7: the same game as stock [NLE](https://github.com/NetHack-LE/nle)
0.9.0 or NLE 1.3.0 for the same seeds and keys. It runs many games per process, and steps about 12x faster than NLE as it
ships (7x faster than stock run one process per game).

`make` builds `build/libpufferhack.so` and the game data with nothing but gcc and make, and `make test` runs the tests. The C
API is `include/pufferhack.h`, with a complete example in `tests/smoke.c`. PufferLib's NetHack environment builds and links
it for you.

Exactness is checked, not assumed: `verify/` replays recorded games on PufferHack and on a byte-identical rebuild of stock
NLE and compares them after every key, and `verify/mutate.sh` measures how much of the changed code that would catch. Every
known difference from stock is listed in `DEVIATIONS.md`. `bench/` times the engine on recorded games (`make bench`). `make pgo`
builds a faster, profile-guided library in `build/pgo/`: about 11% faster on young games and 3% on mature ones.
`docs/SUBSYSTEMS.md` maps the engine's subsystems: where each one's boundary is, what it costs, and what a faster version
must keep.

Licensed under the NetHack General Public License. Credits are in `NOTICE` and `docs/PROVENANCE.md`.
