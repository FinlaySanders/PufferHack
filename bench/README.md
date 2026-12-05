# bench: engine throughput

## Against stock

`stock.tsv` holds the one timing against stock NLE 0.9.0 (2026-11-10, method in its header), from which the README's speed
rows are drawn. Over 1, 37 and 128 games per core, stock was faster nowhere: the closest is one game per core on young games,
where PufferHack is 3.9x faster. Where the speed comes from:
- **One copy of the code for every game.** NetHack keeps its game in global variables, so NLE loads a fresh copy of the
  library for every game: 37 games on a core run 37 copies of 3 MB of code. PufferHack moves every global into a per-game
  context (`struct nh_ctx`, `include/nh_ctx_gen.h`) and steps all the games of a process on one copy, each in its own
  coroutine. In that timing, sharing the code alone made stock 1.6-3.4x faster.
- **Faster hot paths that play the same game.** Monster turns are 45% of young play and 69% of mature play. Far monsters
  take a data-oriented fast path (`dochug_fast`) that makes the same random draws in the same order. Small allocations come
  from a size-class pool (`src/nh_pool.c`), random numbers from a buffer refilled 256 at a time, and vision and other derived
  state from caches that the check build audits.
- **Only the observations asked for.** Between keys the trainer's partial fill exports the program state, the misc flags and
  the message; the full buffers only when asked.
- **Profile-guided builds.** `make pgo`, below.

`docs/SUBSYSTEMS.md` breaks a key's cost down by subsystem and says what a faster version of each must keep.

## phbench

`phbench` times the engine the way a vector env drives it. Each worker is pinned to one CPU and holds G games. It steps
them round-robin, one key per game in turn, and only keys inside each game's window are timed. The games are recorded
trained-policy games from the verify corpora, so every run plays the same keys.

```
make bench                      # the library and bench/phbench
verify/run.sh fetch trained      # the trained-policy corpus (the workloads come from it)
bench/lists.sh                  # bench/young.tsv and bench/mature.tsv
bench/phbench bench/mature.tsv --lib build --games-per-core 37
```

There are two workloads:
- **young:** keys 0-999 of every game with at least 1,000 keys, so mostly game starts and dungeon level 1.
- **mature:** keys 8,000-9,999 of every game with at least 10,000 keys. The first 8,000 keys replay untimed.

`--games-per-core G` sets how many games each worker steps. 37 is the speed campaigns' trainer setting: 1,024 games on 28
workers. `--cpus 0,2,4` pins one worker per listed CPU (default: every CPU the process may use). On a hybrid CPU, list one
kind of core, or the slow cores set the pace. `--passes P` plays the list P times, for a longer timed window.

On a 14900K's 8 P-cores (the grid, 2026-11-12, `bench/history.tsv`):

| games per core | 1 | 37 | 128 |
|---|---|---|---|
| young, keys/s | 2.56M | 2.12M | 1.60M |
| mature, keys/s | 1.13M | 0.92M | 0.73M |

With the trainer's fills the numbers are within noise of these.

`make pgo` builds a profile-guided library in `build/pgo/` (`bench/pgo.sh`). Its profile comes from 48 young and 48
champion games bundled in `bench/pgo-train.tar.gz` (110 KB). They come from the ci corpus, not from the trained corpus the
bench plays.

On 8 loaded P-cores at 37 games per core, with trainer fills (2026-11-12, `ab.sh`, 3 rounds):
- young: +11%, outside the noise;
- mature: +3%, inside the noise.

Earlier, across the whole grid: young +6% to +14%, mature +2% to +6%.

Training on the whole ci corpus (1,178 games) gave the same speed. The build is reproducible: the same compiler and
sources give a byte-identical library. It passes the quick tier.

Where the time goes (`attribute.sh`, trainer fills, 37 games per core):
- mature: monsters 47%, game rules 19%, RNG 11%, vision 10%, observations 4%. `isaac64_update`, the RNG's buffer refill,
  takes 7%. It is at its floor: about 1.7 ns per draw, or 430 ns per 256-word refill. Stock fixes the number of draws.
- young: monsters 28%, game rules 21%, vision 20%, RNG 7%, observations 6%.

Every run plays the same keys and turns. An A/A comparison (one build against itself, 3 rounds) gave B/A 1.016, with the
two ranges overlapping: treat differences below about 3% as noise, or confirm them with callgrind.

The output line gives:
- keys/s and turns/s, summed over workers;
- the slowest and fastest worker;
- what ran.

`--trainer` fills as PufferLib's env does. Between keys it does partial fills (program state, misc and message). It does
one full fill (`ph_refresh`) at the start and whenever the game is back at its command prompt, which is where an agent's
step ends. Without it, every key gets a full fill, which overstates observation cost compared with training.

## The standard grid and its history

`bench/history.sh LIBDIR LABEL [CPUS]` times one build on the standard grid:
- young and mature;
- 1, 37 and 128 games per core;
- per-key fills and trainer fills;
- 3 repetitions, with the cells interleaved.

It appends to `bench/history.tsv`. `bench/report.py [LABEL]` prints each cell's median keys/s with its range, and the
ratio to the previous label. A ratio outside both labels' ranges is starred. The history records the source commit and
the library's hash, so a number can always be traced to what produced it.

## Where the time goes

`bench/attribute.sh [GAMES_PER_CORE]` builds the engine with `-g` into `build/prof/`; `-g` changes no instruction. It then
samples one pinned worker on both workloads (`phbench --sample`: the program counter every 200 us of CPU time, from
`SIGPROF`), and `attribute.py` charges each sample to the innermost function `addr2line` names. Code inlined from another
function counts against that function. Each function counts against its file's subsystem (`bench/subsystems.tsv`).
`TRAINER=--trainer` attributes the trainer-shaped workload, and `TOP=N` lists N functions instead of 15.

The subsystem numbers explain a result. They are not the judge. A change that shrinks one subsystem's share can still
slow the engine through its cache footprint, so only `ab.sh` or the grid decides.

## Time per phase of a turn

`make phases` builds the engine into `build/phases/` with a timer on each phase of a turn:
- the hero's command and the message text;
- monster movement, and under it one monster's turn, the far fast path, `m_move`, `dog_move`, `mfndpos` and `mattacku`;
- the per-turn sweeps (distress, the movement allotment, timers, regions, sounds, searching);
- vision and its update loop, monster sight, the status line, the map flush, the overview and the observation fill;
- the game start (options, dungeon, objects, character), level changes, level and monster creation, and the game end.

`phbench` prints the tables when the library has them. Use one CPU, since the counters are shared:

```
make phases
bench/phbench bench/mature.tsv --lib build/phases --cpus 2 --games-per-core 37 --trainer
```

Each phase's cycles are TSC cycles (3.19 GHz on the 14900K), exclusive of the phases it calls. The timer's own cost is
calibrated at the end (about 15 cycles per call, in the phase and again in its caller) and subtracted. Each phase also
counts the core RNG draws made in it. The clock stops while a game waits for a key, so a phase is never charged another
game's time. There are two tables:
- the timed window, which matches phbench's keys/s;
- everything else: game starts and ends, and the mature workload's untimed replay (see the per-start column).

A phase of a few tens of cycles per call is at the timer's resolution and can read slightly negative. The phases explain
where time goes; `ab.sh` judges a change. `docs/SUBSYSTEMS.md` has the tables and what they mean. In other builds the
timers compile to nothing: the release library is byte-identical with or without them.

## Comparing two builds

```
bench/ab.sh LIB_A LIB_B [young|mature] [GAMES_PER_CORE] [ROUNDS] [phbench options]
```

`ab.sh` times the two library directories in ABBA order for ROUNDS rounds. It prints each arm's median keys/s with its
range, and B/A. Order effects cancel within a round, and the range shows the run-to-run noise. Treat a B/A inside the two
ranges as no change. Run nothing else on the machine while it times.

## Profiling

`bench/attribute.sh` (above) needs no profiler. Where `perf` works (it is blocked in some containers), it can attach too,
since `phbench` is one process with plain threads:

```
perf record -g -- bench/phbench bench/mature.tsv --lib build --cpus 2 --games-per-core 37
perf report --no-children
valgrind --tool=callgrind bench/phbench bench/young.tsv --lib build --cpus 0 --games-per-core 4
```

Callgrind's instruction counts do not vary between runs, so they can show small changes that timing noise hides. They
miss cache effects, so confirm a change with `ab.sh` at the trainer's games per core.
