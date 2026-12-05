# PufferHack

PufferHack is NetHack for reinforcement learning, built for [PufferLib](https://github.com/PufferAI/PufferLib). It plays the
same game as stock [NLE](https://github.com/NetHack-LE/nle) from the same seed and keys (NetHack 3.6.6 as NLE 0.9.0, or 3.6.7
as NLE 1.3.0 with `version = 367`), except where stock corrupts its own memory and PufferHack fixes the bug
(`DEVIATIONS.md`). It steps many games in one process, about 6-7x as many keys per second as stock NetHack run its fastest
way and 11x as many as NLE runs it. How it is checked: `verify/README.md`; where the speed comes from: `bench/README.md`.

<!-- status: verify/chart.py RUNDIR --write -->
![status](docs/status.svg)

Every recorded game, replayed on PufferHack and on stock NLE (3.6.6 and 3.6.7, every verifier mode): **identical** at every key; a **stock bug** where the game reaches a memory bug in stock that PufferHack does not copy (`DEVIATIONS.md`), from there differing exactly as `verify/expected.tsv` pins; or a **stock crash**. Each corpus is replayed in every mode the verifier has, 23 passes in all, and every pass gives its expected result (the fingerprint definition is not yet re-pinned). Speed: `bench/stock.tsv`, without PGO. Engine `3e805c13c8c01591` at 9225625, checked 2026-12-05 (`verify/chart.py`).
<!-- /status -->

## Use

```
make && make test # build/libpufferhack.so, the game data and the API tests, with gcc and make only
make pgo # a profile-guided build/pgo/libpufferhack.so, about 11% faster early in games and 3% late
make verify && verify/run.sh fetch # the verifier, stock NLE built from its sdists, and the recorded games
verify/run.sh check build --unpinned --out verify/runs/check # every pass, about 40 minutes on 16 cores
verify/chart.py verify/runs/check --write # the chart above, from that check
```

The C API is `include/pufferhack.h`, with a complete example in `tests/smoke.c`, and PufferLib's NetHack environment builds
and links it for you. The recorded games are not yet published: set `CORPORA_DIR` to a directory holding their tarballs.
Until the fingerprint definition is re-pinned (`verify/README.md`), a check needs `--unpinned`.

Licensed under the NetHack General Public License. Credits are in `NOTICE` and `docs/PROVENANCE.md`.
