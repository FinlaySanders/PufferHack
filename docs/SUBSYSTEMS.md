# Subsystems: boundaries, costs and what an optimisation may change

This document covers how one key moves through the engine and where each subsystem starts and ends. For each subsystem it
gives what it costs and what a faster version must keep.

The numbers come from the phase-timing build (`make phases`, bench/README.md). It ran on the bench workloads: trained-policy
games, trainer fills, one 14900K P-core, and 37 games per core (the trainer's setting) unless a table says otherwise.

Costs are in TSC cycles (3.19 GHz). Each phase is timed exclusive of the phases it calls, with the timer's own cost removed.
A key costs:
- **young** (keys 0-999): 9,292 cycles, 2.9 us, 96 core draws;
- **mature** (keys 8,000-9,999 of long games): 23,615 cycles, 7.4 us, 346 core draws.

## One key, end to end

`ph_step` resumes the game's coroutine with the key. The key goes to whatever is waiting for it:
- the command parser (`rhack`);
- or a prompt: `yn_function`, `getobj`, `getpos`, a menu or `--More--`.

A command that uses game time runs the turn loop (`moveloop`, allmain.c) until the hero can act again:

1. **Monster movement** (`movemon`). Each monster with enough movement acts once per pass. `dochugw` sends most monsters
   to the data-oriented fast path (`dochug_fast`, `m_move_fast`). The rest go to stock's `dochug`, which calls `m_move`,
   `dog_move` for pets, and `mattacku` for attacks on the hero; `mfndpos` lists the candidate squares.
2. **A new turn**, once the hero and the monsters are all out of movement:
   - `mcalcdistress`: regeneration, shape changes, and the timeouts of blindness, fear and paralysis;
   - the movement allotment: one draw per monster (`mcalcmove`);
   - the random spawn check (`makemon`);
   - the hero's movement, regeneration and encumbrance;
   - `nh_timeout`: timers and intrinsics;
   - `run_regions` (gas clouds), `dosounds`, and autosearch (`dosearch0`).
3. **Before the hero's next input:**
   - `see_monsters`;
   - `vision_recalc`: line of sight, lighting, and redrawing the cells that changed through `newsym`;
   - the status line (`bot`), the map flush (`flush_screen`) and the overview (`recalc_mapseen`).
4. The game asks for a key. `nle_yield` fills the observation (`fill_obs`, full or partial), and `ph_step` returns.

Level changes (`goto_level`, with `mklev` for a new level) and the game's start and end sit outside this loop.

## Three kinds of boundary

What a faster version of a subsystem must keep depends on what crosses its boundary.

| kind | subsystems | must keep | free to change |
|---|---|---|---|
| **Draw-coupled simulation** | monster turns, turn upkeep, the hero's command, level and monster creation | every core RNG draw, in order, with the same range; the same state afterwards | the code between draws: data layout, cheaper tests in the same order, skipping work that provably draws nothing and changes nothing |
| **Derived state** | vision, the display memory (`newsym`), monster sight, the overview | the same derived state whenever the rules read it: could-see bits, seen angles, `waslit`, remembered glyphs, `lastseentyp`. These make no core draws. | the implementation: incremental, cached or vectorised, checked against the stock computation at the boundary |
| **Output** | status line, map flush, observation fill, message text | the same bytes in the observation and the terminal at every key | when and how the bytes are produced, as long as they match where they are read |

The draw counts confirm the split. Vision, display, status, flush and the observation fill make no core draws in either
workload. Monster turns and turn upkeep make 96% of the draws in young play and over 99% in mature play.

### Verifying a change at its boundary

A whole-game check (`verify/certify.sh`) finds a divergence at the key where it shows. A boundary check finds it at the
call that caused it.

The check build (`make shadow`, src/ph_shadow.c) already works this way for every cache. After each key it recomputes the
cache from stock's state, and it exits 86 on the first difference. A rewrite of a derived-state subsystem gets the same
kind of twin: keep the stock implementation in the check build, run both, and compare the outputs after each call. Then:
- run the quick tier and fuzzing for the whole game;
- run `ab.sh` or the history grid for speed.

## What each costs

Share of each workload at 37 games per core. Cycles per call are net of the timer.

| subsystem | phases | young | mature | young cycles/call | mature cycles/call | draws per key, young / mature |
|---|---|---|---|---|---|---|
| **monster turns** | movemon, dochugw, the far fast path, m_move, dog_move, mfndpos, mattacku | **44.9%** | **68.5%** | | | 58 / 210 |
| far fast path | `dochug_fast` | 30.6% | 53.4% | 179 | 201 | 54 / 207 |
| one monster's turn, the rest | `dochugw`, `dochug` | 5.9% | 8.6% | 33 | 27 | |
| monster movement loop | `movemon` | 3.2% | 3.9% | 65 | 161 | |
| pet move | `dog_move` | 2.6% | 0.0% | 981 | | |
| **turn upkeep** | allotment, distress, timers, regions, sounds, searching, the rest of the loop | **10.9%** | **13.7%** | | | 34 / 135 |
| movement allotment | the `mcalcmove` loop | 3.9% | 6.2% | 96 per turn | 484 per turn | 30 / 130 |
| distress | `mcalcdistress` | 2.6% | 5.7% | 65 per turn | 446 per turn | |
| **hero command** | `rhack`, `domove` | **11.1%** | **5.7%** | 950 | 2,090 | 1 / 1 |
| **levels** | goto_level, mklev, makemon | **4.3%** | **0.6%** | | | 3 / 1 |
| **derived state** | vision, its update loop, light sources, monster sight, overview | **19.3%** | **6.7%** | | | 0 / 0 |
| vision, could-see half | `vision_recalc` | 8.7% | 2.8% | 1,528 | 1,332 | |
| of which, could-see scans | `view_from`, when the position cache misses | 6.8% | 2.0% | 1,616 | 4,196 | |
| vision, update loop | in-sight bits, `newsym` | 10.2% | 2.8% | 1,810 | 1,944 | |
| **output** | status, flush, observation fill, messages | **9.4%** | **4.8%** | | | 0 / 0 |

Things to note:
- **A mature key is mostly far monsters.** There are 63 far-path acts per key at 201 cycles (63 ns) each, with 3.3 draws
  per act. About 43 monsters share each level, and a key spans 3 turns. In young play the same path runs 16 times per key.
- **Vision is the largest draw-free cost.** It is 19% of young play. The could-see computation and the update loop cost
  about the same. In mature play a third of the calls find their inputs unchanged and stop early.
- **The turn's sweeps cost about 10 cycles per monster each.** Distress and the allotment each visit every monster every
  turn, and together they are 11.9% of mature play.
- **The hero's command includes the coroutine's resume.** The phase is on the stack while the game waits, so the first
  touches of the game's state after a key land there (see the cache table below). The stack itself is small: it averages
  1.1 KB when the game waits for a key, and is under 1 KB 87% of the time. The resume's cache tax is in game state, not in
  the stack.
- **A game's start and end cost about 186,000 cycles (58 us),** about 2% of a 1,000-key young game:
  - level creation, 59K;
  - the character, 16K;
  - options, 14K;
  - the dungeon layout, 12K;
  - the opening prompts, 11K;
  - game end, 9K;
  - object shuffling, 8K;
  - everything else, 57K.

## The cache tax

Each game's state is cold when its turn comes: the other games on the core have run in between. Per key, by games per
core on one core:

| | 1 game | 37 games | 128 games |
|---|---|---|---|
| young, cycles per key | 7,901 | 9,292 (+18%) | 9,965 (+26%) |
| mature, cycles per key | 19,237 | 23,615 (+23%) | 24,653 (+28%) |

Where the extra cycles go, from 1 to 128 games per core:

| phase | young: ratio, share of the extra | mature: ratio, share of the extra |
|---|---|---|
| far fast path | 1.18x, 22% | 1.22x, 43% |
| hero command, with the resume | 1.72x, 27% | 2.11x, 17% |
| vision, both halves | 1.16x, 12% | 1.25x, 5% |
| observation fill | 1.70x, 5% | 1.95x, 4% |
| distress | 1.41x, 4% | 1.39x, 7% |
| one monster's turn, the rest | 1.20x, 5% | 1.20x, 7% |

One core understates the tax because the cache is shared. With the other seven P-cores running the same workload, as in an
8-core run, cycles per key are:

| | 1 game, one core | 37 games, loaded | 128 games, loaded |
|---|---|---|---|
| young | 7,901 | 9,944 (+26%) | 15,800 (+100%) |
| mature | 19,238 | 26,479 (+38%) | 31,528 (+64%) |

Where the extra goes at 37 games, loaded:

| phase | young: ratio, share of the extra | mature: ratio, share of the extra |
|---|---|---|
| far fast path | 1.24x, 29% | 1.33x, 48% |
| hero command, with the resume | 1.51x, 20% | 1.86x, 10% |
| vision, both halves | 1.23x, 18% | 1.34x, 5% |
| one monster's turn, the rest | 1.09x, 2% | 1.35x, 8% |
| distress | 1.43x, 4% | 1.51x, 7% |

At 128 games per core (1,024 games on 8 cores) the games no longer fit in L3. Young play then runs at half the speed of a
single game.

## Where speed can still come from

The cheapest speed needs no source change: `make pgo` (bench/README.md) is 11% faster on young play and 3% faster on mature
play, on 8 loaded P-cores.

Ceilings are each subsystem's share of the workload at 37 games per core. Gains from different items do not add: past
stacks delivered 0.55-0.75x of the sum of their separate gains.

1. **The game-switch tax: 21% of young time and 27% of mature time** at the trainer's setting (37 games per core, all
   eight cores loaded). Most of it is not data. Hardware counters in the engine campaigns measured what switching games
   costs:
   - conditional-branch mispredicts: about 60%;
   - L1 data misses: about 15%;
   - the TLB: nothing measurable (the context slabs are already on huge pages);
   - the rest is instruction state.

   A cache simulation of the bench (cachegrind, L2-sized last level) agrees on the data side: about 177 extra L1 misses per
   young key at 37 games per core, spread thin over hundreds of lines. The largest are stores into the observation, which
   are cold by design, and the RNG's 4 KB state; no other line is above 2%.

   Data-layout programs have come up flat several times, and prefetching is closed (below). What remains is cutting
   branchy work outright (items 2-4), which shrinks both the work and the predictor state it needs.
2. **Vision, derived state: young 19%, mature 6%.**
   - The update loop: a young update visits about 73 cells, and only about 14 of them change. The redraws of those 14 are
     most of its cost. Skipping the unchanged cells exactly is worth at most about 2-3% of young play.
   - The could-see half is already cached by hero position (16 positions per vision epoch). What remains is the cache
     misses. `view_from`, the could-see scan, runs 0.39 times per young key at 1,616 cycles (6.8% of young play) and 0.11
     times per mature key at 4,196 cycles (2.0%). Its outputs are the could-see bytes and the row bounds. A faster scan,
     for example one built on per-row bitmaps, therefore has an exact reference to check against. This is the largest
     draw-free target. Sampling puts the recursion (`right_side`, `left_side`) and its line checks (`q1_body` to
     `q4_body`) at about 5% of young time.
   - A larger position cache does not help. In young play 58% of recalcs are at positions not yet seen at the current
     vision epoch. A 64-entry cache would catch another 12% of calls, about 1% of young time, and would add about 16 KB
     to each game's footprint.
3. **Turn upkeep sweeps: mature 12%.** Distress and the allotment cost about 10 cycles per monster each. Fusing them was
   tried on 2026-11-12, and it was exact. Distress listed the monsters into the movers array, the allotment walked that
   array, and the code fell back to stock whenever the monster list changed. The result:
   - the allotment fell by 58 cycles per key, but distress rose by 32;
   - net -0.1% of mature time, while instructions rose 0.9%.

   The second walk was already cheap: its monsters are in L1 and prefetched.
4. **Output: young 9%, mature 5%.** These are already cache pumps, so little is left to take.
5. **The far act: mature 53%.** Exact rewrites of its instructions stopped paying in the engine campaigns. They cut
   instructions, but the act's time is stalls from the breadth of NetHack's rules: dependent tests, mispredicts, and a hot
   path larger than L1i. Its share of the switch tax is item 1.
6. **Game start and end: about 2% of young play,** and less for longer games.

Closed, with the measurements in the engine's history:
- the RNG (ISAAC64 at 1.7 ns per draw; the draws are fixed by stock);
- lazy off-screen simulation (15% of monster cycles are never observed, and skipping them is inexact);
- event-driven waking (2.7% of monster cycles are no-op turns);
- per-monster RNG streams and monster batching (random-decided branches are under 1% of cycles);
- lockstep or SIMD across games (interleaving games on one core was slower);
- constant-divisor draws (already multiplies);
- software prefetch of a game's state before its step (six variants, all neutral or slower: the step is miss-bound, and
  prefetches compete with its demand misses).
- build-level variants on top of `make pgo` (2026-11-12, 8 loaded P-cores, PGO as the base):
  - llvm-bolt layout from a callgrind profile: young 0.99-1.01, mature 1.01;
  - single-partition LTO: instructions -0.2%, speed within noise;
  - `-fipa-pta`: no change in instructions.

  The version script that keeps everything but the API internal (`src/pufferhack.map`) is in the build. It shrank the
  library by 11%, and its speed effect is within noise.
- a larger vision position cache: 58% of young recalcs are at new positions, so it is worth about 1%;
- an exact rewrite of the could-see scan's line checks: they are already branch-free and are 1.7% of young instructions,
  so even a 3x faster check is worth only about 1-1.5% of young time.

## Adding a phase

1. Add an entry to `enum ph_phase` (include/ph_phases.h).
2. Add its name to `ph_name` (src/ph_phases.c).
3. Put one `PH_SCOPE(PH_NAME);` line at the top of the function or block.

The scope ends where the block ends. A function that never returns, because it ends the game, is cleared when the game
ends. In other builds `PH_SCOPE` declares nothing that generates code. The mutation tool skips these lines.
