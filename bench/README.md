# bench: engine throughput

`phbench` times the engine the way a vector env drives it. Each worker is pinned to one CPU and holds G games. It steps
them round-robin, one key per game in turn, and only keys inside each game's window are timed. The games are recorded
trained-policy games from the verify corpora, so every run plays the same keys.

```
make bench                      # the library and bench/phbench
verify/corpora/fetch.sh         # the trained-policy corpus (the workloads come from it)
bench/lists.sh                  # bench/young.tsv and bench/mature.tsv
bench/phbench bench/mature.tsv --lib build --games-per-core 37
```

There are two workloads:
- **young:** keys 0-999 of every game with at least 1,000 keys, so mostly game starts and dungeon level 1.
- **mature:** keys 8,000-9,999 of every game with at least 10,000 keys. The first 8,000 keys replay untimed.

`--games-per-core G` sets how many games each worker steps. 37 is the speed campaigns' trainer setting: 1,024 games on 28
workers. `--cpus 0,2,4` pins one worker per listed CPU (default: every CPU the process may use). On a hybrid CPU, list one
kind of core, or the slow cores set the pace. `--passes P` plays the list P times, for a longer timed window.

On a 14900K, 8 P-cores at 37 games per core, with `--passes 4` (young) and `--passes 2` (mature):
- young: 2.1-2.3M keys/s;
- mature: 0.92-0.95M keys/s.

Every run plays the same keys and turns. An A/A comparison (one build against itself, 3 rounds) gave B/A 1.016, with the
two ranges overlapping: treat differences below about 3% as noise, or confirm them with callgrind.

The output line gives:
- keys/s and turns/s, summed over workers;
- the slowest and fastest worker;
- what ran.

## Comparing two builds

```
bench/ab.sh LIB_A LIB_B [young|mature] [GAMES_PER_CORE] [ROUNDS] [phbench options]
```

`ab.sh` times the two library directories in ABBA order for ROUNDS rounds. It prints each arm's median keys/s with its
range, and B/A. Order effects cancel within a round, and the range shows the run-to-run noise. Treat a B/A inside the two
ranges as no change. Run nothing else on the machine while it times.

## Profiling

`phbench` is one process with plain threads, so any profiler can attach. For example:

```
perf record -g -- bench/phbench bench/mature.tsv --lib build --cpus 2 --games-per-core 37
perf report --no-children
valgrind --tool=callgrind bench/phbench bench/young.tsv --lib build --cpus 0 --games-per-core 4
```

Callgrind's instruction counts do not vary between runs, so they can show small changes that timing noise hides. They
miss cache effects, so confirm a change with `ab.sh` at the trainer's games per core.
