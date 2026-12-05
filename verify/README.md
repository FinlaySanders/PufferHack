# verify: PufferHack against stock NLE 0.9.0

`verify/` checks a PufferHack build against untouched stock NLE 0.9.0 (NetHack 3.6.6, plus NetHack 3.7's one-line `attknum = 0`
fix in `hitum_cleave`). It replays recorded games, given as key logs, on both engines side by side. After every key it
compares:
- both random-number streams;
- the message, the hero's position and the turn;
- whether the game is over;
- 24 sections of game state;
- the probes: the engine's probe API against the same quantities computed from stock's state (below);
- every observation buffer.

A build passes only when every game is identical, or ends exactly as a pinned list says.

## One command

From a clean clone:

```
make                          # the engine: build/libpufferhack.so and build/dat
make -C verify                # phv, the verifier, and the special-mode tools (verify/build)
make -C verify stock          # the stock reference (downloads NLE 0.9.0's sdist) and the stock side of the digest
verify/corpora/fetch.sh       # the release corpora (CORPORA_URL, or CORPORA_DIR=directory with the tarballs)
verify/certify.sh quick build # about 3 minutes with --jobs 8
verify/certify.sh full build  # quick plus the reach and trained-policy corpora, about 11 minutes with --jobs 8
```

`make verify` at the top level runs the first three. You need:
- gcc, g++ (the engine's RL window port is C++) and GNU make;
- python3, the standard library only;
- for the stock reference: cmake, patch, and curl or network access from python;
- curl for `fetch.sh` downloads (not with `CORPORA_DIR`);
- sha256sum, GNU tar and gzip;
- a writable `/dev/shm`, where `phv` keeps its per-worker hack directories.

The tools are built with `-march=x86-64-v3`, as the engine is. `--jobs N` sets the number of worker processes (default: one per
hardware thread). `--out DIR` sets where results go (default `verify/runs/`).

## The stock reference

`stock/build.sh` (or `make -C verify stock`) rebuilds the reference from inputs pinned in `refs.toml` `[stock]`:

1. **The source.** NLE 0.9.0's sdist from PyPI: `sdist_url`, checked against `sdist_sha256`. 0.9.0 is the last NLE release
   on NetHack 3.6.6, and PyPI has no wheel for it. Set `NLE_SDIST=FILE` to use a local copy, for example one from
   `pip download nle==0.9.0 --no-binary :all: --no-deps`.
2. **One patch.** `stock/attknum.patch`, checked against `patch_sha256`. It is NetHack 3.7's `attknum = 0` in
   `hitum_cleave`; 3.6.6 reads the variable uninitialised.
3. **The build.** NLE's own CMake build, as `pip install nle==0.9.0` runs it: Release (`-O3 -DNDEBUG`), `USE_SEEDING=ON`,
   gcc and g++, target `nethack`. This step needs cmake; nothing else in `verify/` does.
4. **Two strings in the binary.** The certified reference was built with `__FILE__` mapped to `file_prefix` and with the
   build stamp of `build_epoch`. Both are strings inside the library, not paths on this machine. Neither changes play:
   `__FILE__` is only read by debug tracing, which NLE never enables.

`build.sh` checks three results and notes a fourth:
- `date.h` against `date_h_sha256`;
- the game data against `nhdat_sha256`;
- the library against `library_sha256`;
- it notes when the compiler is not `compiler`.

With the pinned compiler, gcc 13.3.0 (Ubuntu 13.3.0-6ubuntu2~24.04.1), the library is byte-identical to the reference every
earlier certification used: sha256 f0b4a412a8a3aa2f…. It installs to `stock/build/ref/` (`libnethack.so`, `nethackdir/`).

With another compiler, `build.sh` reports `STOCK_DIFFERS` and still installs what it built. `certify.sh` then refuses to run
unless you pass `--ref-any`, and its summary says the reference is not the pinned one. Earlier checks found stock's games
stable across builds:
- gcc -O2 and -O3 agree on all 10,512 ci and cov7 games;
- the NLE 1.3.0 wheel (gcc 10.2.1) agrees with gcc 13.3 on all 10,312 ci games.

Games where stock reads freed or uninitialised memory can still depend on the build. `known.tsv` D4 and the "suddenly
disappears!" games of the trainer corpus are examples. With a different compiler, a difference in such a game may come from
stock itself.

`stock/aborts.tsv` lists the games on which the reference itself panics or crashes. A game on that list must end the same way
on the engine: equal on every line stock wrote before it aborted.

**NetHack 3.6.7.** A game started with `version = 367` (`ph_config`, `nle_settings`) plays NetHack 3.6.7 as NLE 1.3.0 does.
`stock/build.sh 367` (or `make -C verify stock367`) builds that reference from `refs.toml` `[stock367]`: NLE 1.3.0's sdist,
the same attknum line, compiler, prefix and build stamp, and the commits NLE 1.3.0's CMake fetches (deboost.context and
bzip2 are compiled in; pybind11 is only configured), cloned at their pinned commits or taken from `$STOCK_DEPS/NAME`. It
installs to `stock/build367/ref/`, and `phd_stock367.so` is the same adapter compiled against its headers. `certify.sh
--version 367` certifies against it; `phv` recognises NLE 1.x's `nle_start` by its `nle_init_lgen_rng` export.
- **What differs from 3.6.6:**
  - an edged weapon or a marker engraves only as many letters as its limit (3.6.6 counted spaces);
  - a two-handed weapon welds to a monster's "hands";
  - the inventory shows a slack leash at once;
  - a priest's protection line reads "Thou hast been rewarded for thy devotion.";
  - names the player types are cut to 62 characters;
  - NLE 1.3.0 stops a launched boulder at the map's edge;
  - the version strings, the copyright year and the `hh`, `history` and `options` texts (`dat/hh367`, `dat/history367`,
    `options367`, chosen by the version).
- **In both versions:** NetHack 3.6.7's bounded name formatting (`xcalled`, `an`, `the`, `xprname`, the discoveries list,
  `append_str`) and NLE 1.2.0's window-teardown guard. They print what 3.6.6 printed unless a string nears `BUFSZ`, where 3.6.6
  overran its buffer. The `rn2`/`rnd`/`rnl`/`d` argument checks of NLE 0.9.0 stay in 3.6.7 games too: NLE 1.3.0, a released
  build, compiles them out, so a bad argument there divides by zero.
- **Checked:** with the engine at 3.6.6, 603 of the 11,416 `ci+excluded` games differ from NLE 1.3.0; at 3.6.7 all are
  identical in default, bind-all (with the status reference), checkpoint-and-probe and partial-fill modes, the 6 stock aborts
  included. The quick tier runs these modes; the full tier adds the reach and trained-policy corpora at 3.6.7 (25/25).
- **Speed:** a 3.6.7 game steps as fast as a 3.6.6 one (8 loaded P-cores, trainer fills: young 1.006, mature 1.001), and
  3.6.6 games are as fast as before the option (young 1.009, mature 0.992).
- A checkpoint carries its game's version (checkpoint version 18), and a key log written with `ph_keylog.h` records it
  (`V 367`), so `certify_run.sh` picks the reference.

## The corpora

| corpus | games | keys | where | what |
|---|---|---|---|---|
| `regress` | 30 | 10,315 | in the repository | logs of fixed engine bugs and their controls: AUTOCOMPLETE lines, the fire trap's mhpmax, goldX, hidden gold in containers, the status_updates variant of the levitation trap game |
| `regress_bindall` | 1 | 1,802 | in the repository | `m_bare_35_fz`: bind-all mode only (see "What PASS does not cover") |
| `regress_urandom` | 6 | 230 | in the repository | the seeding logs (reseed=1 games, their reseed=0 controls, the set_seed log); reseed=1 needs /dev/urandom pinned on both sides |
| `regress_setseed`, `regress_pre`, `regress_ckpt`, `regress_probe` | 1, 3, 3, 1 | | in the repository | the special modes below |
| `ci` | 10,312 | 22,255,989 | release asset `pufferhack-corpus-ci.tar.gz` (10 MB) | with `keys_fz3` and `keys_wiz` below, the quick tier's `ci`; the stock-diff harness's 11 test corpora: scripted coverage, scenarios, fuzzing, wizard-mode fuzzing, champion-policy games |
| `keys_fz3` | 234 | 493,037 | `pufferhack-corpus-fuzz.tar.gz` (0.3 MB) | `fuzz.sh`'s games: each ran changed code no earlier game ran; part of `ci` |
| `keys_wiz` | 862 | 279,317 | `pufferhack-corpus-scenarios.tar.gz` (0.2 MB) | `tools/scenario.py`'s wizard-mode scenarios (charging, enchanting, scrolls, polymorph, altars and sacrifice, fountains, Excalibur, holy water, trapdoors, hiders, fumbling, scroll writing, random option sets, engulfing, monsters with items, vision); part of `ci` |
| `keys_excluded` | 8 | 30,844 | `pufferhack-corpus-ci.tar.gz` | 8 games kept as a corpus of their own; `ci+excluded` (11,416 games) is what the quick tier runs |
| `keys_reach`, `keys_reach_r1` | 3,222 + 2,778 | 10,041,217 | `pufferhack-corpus-reach.tar.gz` (7 MB) | the reach audit's generated games: quests, Sokoban, Minetown, the Planes, artifacts, shops |
| `keys_trained` | 1,995 | 17,659,805 | `pufferhack-corpus-trained.tar.gz` (7 MB) | games of a trained agent (champion policy, 1B steps), recorded through PufferLib's NetHack env |

**How each log is checked.**
- `corpora/regress.tsv` and each release manifest (`ci.tsv`, `reach.tsv`, `trained.tsv`, `fuzz.tsv`, `scenarios.tsv`) give every log's sha256.
- `corpora/assets.tsv` pins each tarball's sha256 and its manifest's sha256.
- `fetch.sh` checks all three levels before it keeps anything.
- `certify.sh` checks the manifest and every log again on every run.

**Fetching.** `CORPORA_URL` is a placeholder in `fetch.sh` until the tarballs are published as release assets. Until then,
set `CORPORA_DIR` to a directory that holds them. `pack.sh` builds such a tarball from a manifest. Its output is
reproducible: sorted entries, mtime 0, root-owned files, `gzip -n`.

**The trained corpus.** Its games end the way the 100K-game trainer corpus's do: score distribution KS p = 0.36, death
classes within a percentage point. The 100K corpus itself (3.7 GB of logs) is not packaged. It is too large for a tier.

## Tiers

`certify.sh quick LIBDIR` and `certify.sh full LIBDIR` run one certification per row below, into `OUT/NAME`. `OUT/summary.txt`
has one line per run and the tier's result. The tier passes when every run gives its expected result.

| run | tier | what | expected |
|---|---|---|---|
| `regress` | quick | `regress`, default mode, one engine process (`--fork-jobs 1`: a flag leaking from one game into the next shows) | PASS |
| `regress_bindall` | quick | `regress` + `regress_bindall`, bind-all mode, one engine process | PASS |
| `ci`, `ci_bindall` | quick | `ci+excluded`, both modes | PASS |
| `ci_ckpt` | quick | `ci+excluded`, default mode, with a checkpoint transplant every 97 keys and every probe after every key (`--ckpt 97 --probes`): checkpoints and probes must not move the game, and every probe must answer the same just before a checkpoint and just after it is loaded into a fresh game (a probe reads game state only) | PASS |
| `ci_ckpt_bindall` | quick | `ci+excluded` in bind-all mode with `--ckpt 97 --probes`: every buffer the window port restores from a checkpoint (status, inventory caches, the mapped arrays) must equal stock's after the transplant | PASS |
| `ci_partial` | quick | `ci+excluded`, default mode, filled as the trainer fills (`--partial`): partial fills between keys, `nle_obs_refresh` after the start and after every key, so the refreshed observations must equal stock's | PASS |
| `regress_ckpt`, `regress_ckpt_bindall` | quick | `regress_ckpt` + `regress_probe` with `--ckpt 97 --probes`, then `regress_ckpt` in bind-all mode, one engine process | PASS |
| `urandom`, `urandom_bindall` | quick | `regress_urandom` with `build/urandom_fixed.so` preloaded: /dev/urandom reads as a fixed seed on both sides | PASS |
| `badoptions`, `badoptions_bindall` | quick | `regress_pre` with `phv_pre`: options NetHack rejects, each with a wait before any hero exists | UNCONTROLLED (see below) |
| `setseed` | quick | `tools/setseed.sh`: `nle_set_seed` before key 3 on both sides, 4 seed tuples × 2 modes (`phv_seed`) | PASS |
| `seedapi` | quick | `tools/seedapi.sh`: the seeding API with several games in one process (engine only, 14 checks) | PASS |
| `reach`, `reach_bindall` | full | `keys_reach` + `keys_reach_r1`, both modes | PASS |
| `trained` | full | `keys_trained`, default mode | PASS |

**Single runs.** `certify.sh --corpus SPEC --lib LIBDIR [--bind-all] ...` runs one certification. SPEC is one of:
- `ci` or `ci+excluded`;
- corpus names separated by commas;
- a manifest;
- a list of key logs.

**The two modes.**
- **Default mode** replays each game with the observation buffers its log recorded as bound, as the trainer binds them.
- **Bind-all mode** binds every buffer on both sides, and ignores `obs.bl` (see below).

**Controls.** Every `certify.sh` run plants negative controls in identical games, then requires each one to be reported at
exactly its key and component:
- `--controls N` faults in the comparison;
- N real state changes poked into the live engine game (`phv_poke.so`, built for the library under test).

`--controls 0` gives UNCONTROLLED, never PASS.

The badoptions runs are UNCONTROLLED. Their three games spend their first keys before the hero exists, where `phv_pre`
digests no state, so a control planted there would go unreported and void the run by chance. They use the same comparator as
the other runs. The `setseed` and `seedapi` runs are not `certify.sh` runs and plant no controls: `setseed` compares with
`phv cmpkey`, the comparator of the reruns, and `seedapi` checks the engine alone.

## Certifying a run

The corpora are evidence about the engine; a run's own games can be certified outright. A run that logs every game it plays
(`include/ph_keylog.h`: open the log with the game's settings and observation before `nle_start`, log each action passed to
`nle_step`, close it after the game) leaves a directory of key logs, about a byte a key.
`certify_run.sh LOGDIR LIBDIR [--jobs N] [--out DIR]` replays every one on the engine and on stock NLE in the trainer's mode
(partial fills with a refresh after every key, every probe after every key), with the logs' own options on both sides, and
writes `OUT/CERT.txt`: the libraries, the digest ids, the games and keys, the verdict. Under the trainer's `!status_updates`
stock fills no status line, so blstats are compared with the stock adapter's status reference (`certify.sh --status-ref`):
what stock's status line would show, kept from stock's own state at its `bot()` and `timebot()` calls (routed through its
GOT) with botl.c's flush rule, without the line's side effects. Checked against stock's own status line: equal at every key
of all 19,453 corpus games (`phv --status-check` in default mode); the D5 games are identical with it.

"CERTIFIED" means every observation, message, RNG draw and state the run's games produced is what stock NLE produces for
the same keys, at every key, with the planted controls caught. A difference that never reaches the
observation, the probes or the state cannot have changed what the agent saw. Not certifiable from a log: a game started
with a wizkit, or with an unseeded clock (`fix_moon_phase` and `time_seed_is_set` both set, as the trainer sets them).
Throughput, probes after every key: the engine side about 12,000 keys a second per core (the probes are most of it),
stock about 24,000. A 10^9-key run takes about 35 core-hours, about an hour on 32 threads.

## Reading a certificate

Each run directory holds:
- `summary.txt`, the certificate;
- `verdict.txt`, one line per game;
- `divergences.txt`, the first differing field of each game that is not identical;
- `summary.json` and `timing.tsv`, machine-readable;
- `controls/`, the planted controls' own run.

The lines of `summary.txt`:
- `corpus`: games and logged keys, and where the logs came from. Every log was checked against its sha256, unless the line
  says `--no-hash`.
- `engine`, `stock`: the libraries and their sha256. `stock` says whether the reference is the pinned build.
- `harness`, `env`: the tools' sha256, the mode, and environment variables that could change the engine's code path.
- `pins`: present only when `--refs`, `--known` or `--aborts` named a file other than this checkout's. The pins and
  expected outcomes then come from that file, not the repository, and a run that would pass reports `UNPINNED` (exit 5)
  instead: it is not a certificate. `--ref-any` does the same.
- `digest`: both sides compute the digest with one definition, the pinned one.
  - The definition is `src/ph_digest.c`. The engine compiles it in; `phd_stock.so` compiles it against stock's headers.
  - Its id covers the source, and `refs.toml` `[digest]` pins it.
  - An edit that changes what the digest reads changes the id, and certify.sh refuses the run.
- `stock`: the verdict: identical games, aborted-both games (`stock/aborts.tsv`), known differences (`known.tsv`), and any
  other game that differs, listed.
- `fresh`: a sample of identical games was replayed in fresh processes. It must reproduce the back-to-back run, which shows
  that no state leaks from one game into the next.
- `rerun`: present only when needed.
  - `rerun FAIL`: an engine-side rerun did not reproduce the main run.
  - `rerun note`: stock is not reproducible there (it reads uninitialised memory).
- `speed`, `time`: throughput per side. Informational only, never certified.
- `poke`, `control`: the negative controls and whether each was caught.
- `result`: PASS, FAIL or UNCONTROLLED (exit 0, 1 or 4). A refused run (corpus, reference or digest not as pinned) ends at
  its FAIL line and this one.

### Verdict lines

A `verdict.txt` line has the form `NAME RESULT | STATE_RESULT`.

**Identical:**

    keys_both/g000000_696088f7aeb287f2 IDENTICAL keys 1042 (fork 1043 lines, stock 1043, log 1042 keys) | STATE_IDENTICAL keys 1043

**A divergence:**

    keys_reach/l_minetn_00_fz2 DIVERGE first at key 403 of 3033: msg@403 (...) | STATE_DIVERGE first at key 403: obs.msg@403

This line reads:
- the first key where the two engines differ is 403;
- the differing components are listed with the key where each first differs: `core` and `disp` are the random streams,
  `msg`, `xyt`, `done`;
- after the `|`, the state sections (`u`, `inv`, `mon`, `cell`, ...) and observation buffers (`obs.gl`, `obs.bl`, ...) that
  differ;
- `divergences.txt` then names the first differing record and field in each section.

**A stock abort:** `ABORTED_BOTH keys K (stock rc R, fork rc F) | STATE_ABORTED_BOTH`. Stock aborted after completing K keys, and the
engine equalled it on every line stock wrote.

## What PASS means

For every key of every game in the corpus, the two engines agree on all 46 digest components:
- both random streams, whole: position and both ISAAC64 tables;
- the message;
- position and turn;
- done;
- the 24 state sections, pointer-free and packed at full field width;
- the probe section, `probe`.
  - On the engine side it holds what the probe API answers: `nle_shop_price`, `nle_inside_shop`, `nle_terrain_underfoot`,
    `nle_food_underfoot`, `nle_container_at`, `nle_intrinsics`, `nle_special_level`, `nle_vanquished`,
    `nle_spellprot`, `nle_weight`, `nle_identity`, `nle_wield_class`, `nle_lnc_bits`, `nle_discoveries`,
    `nle_landmarks`, `nle_killed_medusa`, `nle_cast_blocked`, the spells' ids, levels and retention from `nle_spells`,
    `nle_inv_probe`, `nle_probe_state`, `nle_throw_kind` for every slot, `nle_throw_fire_kind` for every letter,
    `nle_mon_haz` and `nle_mon_name` for every species, `nle_killer_name`, and `nle_peaceful_at` on every cell. It also
    holds the `inv_state` and `inv_true_glyphs` observation buffers when the log binds them, after a normal-game fill.
  - Each probe is called with no game context current, as when an env calls it with another game's context active. A probe
    that does not switch to its own game crashes, and one that does not switch back is flagged in the section.
  - On the stock side the same quantities are computed plainly from stock's state with stock's own functions (the shop bill
    through `get_cost_of_shop_item`, the capacity through `weight_cap`, and so on), leaving stock's game as it found it.
    The two inventory buffers, which stock has no counterpart for, are computed from stock's inventory by doname's rules:
    BUC, enchantment, erosion and fooproofing only once known, and the true glyph only once the name shows.

  The engine's fast paths and caches behind each probe are thereby compared with stock at every key. The spells' failure
  rates are not compared, because stock's `percent_success` is static;
- every observation buffer bound in that mode.

The exceptions are pinned: games the reference aborts on, and games `known.tsv` lists. A listed game passes only when its
verdict line is exactly the listed one, so a known difference that changes shape fails the run. Every planted control was
caught, and every rerun reproduced the main run.

## What PASS does not cover

- **Other inputs.** Games outside the corpora: PASS is evidence about these games, not a proof about all games.
- **status_updates in default mode.** Stock fills blstats only through its status pipeline, so default mode deletes
  `!status_updates` from stock's options: it compares a `!status_updates` log on the engine against stock with status on. A
  game whose play depends on that option differs there by construction.
  - `m_bare_35_fz` is one: stuck in a bear trap while levitating, then wriggling free. Stock NLE 0.9.0's own two settings
    play it differently. Webs do the same: with status on, the flush after "You disentangle yourself." unblocks levitation
    before `reset_utrap`, so "You start to float in the air!" never comes.
  - Such games are certified in bind-all mode, where both sides keep the log's options and `obs.bl` is not compared.
  - `known.tsv` lists `m_bare_35_fz`'s default-mode line as D5.
- **Undefined behaviour in stock.** Where stock reads freed or uninitialised memory, its game can depend on its own heap
  layout, its build or its bindings. The known cases are pinned (`known.tsv`):
  - **D4**: `keys_reach_r1/x_invoke_3_fz`, default mode only. A zap at the high priestess with a wand that Moloch's lightning
    destroys during the zap: `learnwand` reads the freed wand.
  - **D6**: `l_minetn_00_fz2` in both reach corpora and both modes. `impossible("shopkeeper career change")` prints `mnum` read
    from a freed monster, so only the message differs; the state is identical.
- **Stock bugs the engine fixes.** Where stock corrupts its own memory, the engine fixes the bug (`DEVIATIONS.md`), so a game
  that reaches it plays on differently. Each such game is pinned in `known.tsv` with its exact verdict line, per mode:
  - **D7**: X-petmoved, 1 game.
  - **D8**: X-meltdrown, 43 games (most on the Valkyrie quest's ice).
  - **D9**: X-screarth, 35 games.
  - **D10**: X-guardhero, 5 games.
- **Other differences from stock.** Deliberate differences of the engine's observations are emulated on the stock side and
  compared: the glyph handling in `src/phd_stock.c`. The engraving-underfoot channel (`internal[6]`) has no stock counterpart
  and is not compared.
- **State the digest does not hash.** The per-key digest covers 24 state sections, the probes, both random streams, the
  messages and every bound buffer, but not the #overview records' feature counts (the audit's gap 6). A difference there
  shows only when the overview is displayed: the `overview` regression game checks it through `tty_chars` in bind-all mode.
- **The stock side's environment.** The stock side runs with its clock pinned (`time` and `localtime`, from each game's seed)
  and a 256 KiB coroutine stack in place of stock's 64 KiB, which deep call chains overflow. The stock-diff harness ran it
  the same way.
- **Speed.** It is reported, not certified.

## Measuring the verifier

A PASS says the corpus games play identically. Two tools measure how much that covers: one runs deliberately broken builds,
the other generates games that reach code the corpora miss.

**`mutate.sh RUN [--jobs N] [--sample N] [--modes default,bindall]`** measures how much of the changed code the quick tier
would catch going wrong.
- `tools/mutate.py` writes a mutant for each line PufferHack changed from stock: a condition negated, one operator
  swapped, an integer moved by one, or a statement deleted.
- All the mutants compile into one library (mutant schemata). `PH_MUT=K` switches mutant K on at run time; without it the
  library plays as the engine does, and the quick tier certifies that first.
- `phv mutant` records every game's per-key hashes once, and which mutant sites each game reaches. Each mutant then replays
  only the games that reach it, and stops at the first key that differs from the record. `certify.sh` confirms that
  difference on that game, judged by its verdict on the game (`stock PASS`/`FAIL`): a one-game run has no room for its
  planted controls, so its overall result says nothing about the game.
- Replays digest the whole state every 16 keys and at a game's end (`mutate.py run --every N`; 1 digests it at every key).
  At the keys between, they compare the RNG, the message, the hero's position and turn, and the buffers the digest
  compares, and call the probes only where the state is digested.
  - The state digest is most of a replay's cost: 15.9 us a key against the game's own 3.1 us.
  - A recording shard plays 4-7 times faster: default 16.8 -> 2.3 s, bind-all 18.1 -> 4.5 s, checkpoint and probes
    40.5 -> 6.6 s.
  - A 400-mutant sample (cap 100, three modes) ran in 181 s instead of 1,208 s. With both runs judged by the game's verdict,
    their verdicts agree on every mutant.
  - A hung mutant times out after 10 s plus 30 times its game's recorded time, not certify's 900 s.
- `RUN/report.md` gives the score per file and lists the surviving mutants.

**`fuzz.sh TREE RUN [--jobs N] [--games N]`** generates games that reach changed code no corpus game reaches.
- `src/phfuzz.c` plays games with a prompt-aware random policy. In wizard mode it also wishes, level-teleports, polymorphs
  and creates monsters.
- It keeps a game that runs a mutant site no earlier game ran. Half the games continue a kept game from a random key.
- Every kept game is certified against stock.
- `tools/mutate.py run --modes extra --extra LIST` replays mutants on the kept games.

**`fuzz.sh`** starts from recorded games too: by default the trained-policy and reach corpora, without the games stock aborts
on and the known differences, since continuing those would only differ for the known reason. It plays each game in a child
process. A game that panics or crashes keeps its keys up to that point and is certified like the others: a panic stock
shares is no finding, but a crash only the engine has would be one.

Results on 2026-11-12. Mutants are taken only from compiled files: 10,040, on 109 files. Sources: the quick tier in default,
bind-all, checkpoint-and-probe and partial-fill modes; the check build; and the fuzzer's games.
- **Caught:** 5,611, which is 66.1% of the 8,490 mutants some game reaches. 41 more were caught only by the check build's
  cache audit. This and the next run's counts include about 1% of games certify passed, which the confirmation then counted
  as caught (see the corrected re-score below).
- **Survived:** 2,879. Some stopped at a cap of 100 or 300 games per mode, so the score is a lower bound.
  - In a sample, most survivors only change speed: a fast path skipped, a prefetch dropped, a pool sized differently. Play is
    identical, so no behaviour test can catch them; the benchmark is their judge.
  - The rest are of three kinds: probe and API return values, which stock has nothing to compare against
    (`API and engine loop`: 347); option and data-file variants the corpora never use (`infrastructure`: 418); and rare
    states.
- **Unreached:** 1,523 (15.2%; 1,550 before the scenarios), down from 34% before checkpoint mode, partial mode, the load-time reach record and the
  fuzzer's games. The largest groups:
  - save and restore of a player (`nle_save_player`, `nle_load_player`);
  - checkpoint comparison (`nle_ckpt_diff`);
  - `recharge`;
  - the public `ph_start` path, which `make test` covers;
  - vision row helpers;
  - command-table and character-selection variants.

| subsystem | changed lines | mutants | unreached | caught | of reached |
|---|---|---|---|---|---|
| game rules | 5,848 | 2,043 | 323 | 1,247 | 72.5% |
| monsters | 3,894 | 1,700 | 185 | 1,115 | 73.6% |
| observations | 2,651 | 1,138 | 161 | 516 | 52.8% |
| checkpoints, save, restore | 1,983 | 1,055 | 302 | 467 | 62.0% |
| level generation | 1,479 | 997 | 99 | 704 | 78.4% |
| infrastructure | 2,103 | 928 | 81 | 429 | 50.6% |
| vision and display | 1,668 | 837 | 153 | 539 | 78.8% |
| objects | 1,369 | 653 | 90 | 427 | 75.8% |
| API and engine loop | 1,323 | 563 | 118 | 98 | 22.0% |
| RNG | 381 | 126 | 38 | 69 | 78.4% |

After the probe section, the inventory-buffer reference and the new scenarios, the tree was re-scored the same day. The run
used 9,953 mutants, the default, bind-all and checkpoint modes, and a cap of 100 games:
- **Overall:** 5,617 caught, 66.2% of the 8,486 reached. This is with fewer modes than the table above.
- **Corrected:** that run's confirmation counted any failing certify run as a catch, and a one-game run always fails on
  its unplanted controls: 50 of its catches were games certify passed. Re-scored with the game's own verdict, and with the
  later scenarios: 5,634 of 8,567 reached, 65.8%, in 52 minutes (16 with today's confirmation timeout) instead of 109.
- **Past the cap:** all 2,292 capped survivors replayed on up to 1,000 games per mode: 244 caught, 175 survive every game
  that reaches them, 1,873 survive 1,000. That makes 5,878 of 8,567 reached, 68.6%, and still a lower bound.
- **API and engine loop:** 22.0% to 70.1%.
- **Probe API alone:** 36 of 299 caught to 265 of 298 reached.
- **Inventory export (`inv_export_item`, `inv_shift`):** 1 of 48 to 37 of 48.
- **Unreached:** 1,467. Of these, 309 sit in preprocessor branches this build does not compile, such as the non-AVX2
  kernels. `mutate.py compiled` finds them by preprocessing each mutated file with the build's own command, and
  `mutate.sh` runs it after the build.
- **API layer:** `mutate.py tests TREE OUT --only IDS` runs the `tests/` programs against each mutant, the way `make test`
  checks them. That covers code the corpora cannot reach, such as `ph_start`'s configuration, the private directory, and
  the checkpoint comparison. Of the 568 API-layer mutants that no corpus game caught:
  - the programs caught 108;
  - with `config.c`, `ckpt_diff`'s report checks and `make test`'s leftover-directory and data-directory checks added,
    they caught 148;
  - `ph_start` went from 8 of 30 to 24.

  Each mutant's programs run in a directory of their own. A file left there that the programs do not write counts as a
  catch: 4 mutants write garbage-named files.

**Wizard-mode scenarios** (`tools/scenario.py LIBDIR OUTDIR [--games N] [--only NAME,...] [--seed N]`).
- **How a scenario works:** each is a short script over the public C API (ctypes, standard library only). It sets a game up
  with wizard-mode wishes, including terrain such as altars, fountains and traps. `^I ^I` identifies everything carried, so
  items can be found by name. It then answers prompts, and a random tail plays on.
- **Coverage:** the 24 scenarios aim at branches no other game reaches: charging, enchanting, object polymorph, altars and
  sacrifice, fountains and Excalibur, holy water, every scroll, trapdoors and holes, hiders zapping upward, eggs,
  engulfing, monsters with items, vision, objects slipping from a fumbling hero's grasp, writing scrolls and books
  with a magic marker, and names of 50-90 characters (NetHack 3.6.7 cuts them at 62).
- **Options:** `options` plays under a random valid option set: boolean toggles, plus pickup types and burden, run mode,
  loot sorting, pile limit, pet type and name, fruit, number pad, paranoid confirmations and menu style. The scenario's
  extra options replace the defaults of the same name, since NetHack stops on a repeated option before the hero exists.
- **Bindings:** a scenario can leave `inv_strs` unbound, as the trainer does (`fumbling` does), and then finds items by
  their inventory letters. That reaches the export path that skips doname's names, and its replay of stock's twelve name
  buffers (`rl_replay_export_ring`).
- **Results:** their 862 key logs are corpus `keys_wiz`, all identical to stock, and part of `ci`. Each scenario reaches a
  few sites. The remaining unreached code is a long tail of single branches, one scenario at a time.
- **Bones:** games that save bones are kept out of the corpora. Saving bones releases the level, and stock leaves the
  released level's cells pointing at the freed objects. Its post-mortem state digest then reads freed memory (`o=2568771744`).
  The engine clears the cells. Play is over by then, so nothing observable differs.

**Fuzzer:** about 2M games in all, from fresh starts, recorded games and starts directed at unreached code. They kept 250
games that reach new code. All play identically on stock, apart from the known difference D4. Every crash or panic among
them (about 125) is a panic stock has too, at the same key. A further 56,000 fresh games (`phfuzz --all`, 20 rounds of
2,800) were certified in default, bind-all, checkpoint and trainer-fill modes. Every game is identical, apart from:
- 8 stock aborts the engine matches at the same key, 2 of them wizard mode's "Dump core?" after `#quit`;
- 2 games of the web case of D5, in the modes that turn stock's status on (all but bind-all).

## The check build

`make shadow` builds the engine into `build/shadow/` with `-DPH_SHADOW`. After every key, `nle_step` calls
`ph_shadow_audit()` (`src/ph_shadow.c`). It recomputes each cache the engine keeps beside stock's state from that state
alone, and on a mismatch exits with status 86, naming the cache, the cell and both values. The message goes to stderr
(`phv` keeps it with `PHV_STDERR=1`) and, with `PH_SHADOW_LOG=FILE`, to FILE.

A verifier run on the check build (`verify/certify.sh quick build/shadow`) therefore fails at the key where a cache stopped
telling the truth, whether or not the game has used the wrong value yet. Nothing in the audit writes game state or draws a
random number, so the check build plays every game exactly as the release build does.

Audited so far:
- the movement summaries: per-cell piles, traps, gas, objects, engravings, track, shop bits and the column bitmaps;
- the object categories, against the reference classifier;
- the terrain plane;
- the inventory memos: hidden gold, leash count, carried weight and gold;
- the deepest-level memo;
- the object-knowledge mirror;
- `acurr()` and the status export `acurr_status()`, against stock's `acurr()` formula;
- the floor-object index: order, positions and back-pointers.

The quick and full tiers pass on it.

## Special-mode regression tests

Some of the regression logs need more than a plain replay. Each needs the following.

| logs | needs | wired |
|---|---|---|
| `seeds/f1_*` (5) and `seeds/f2_setseed` | /dev/urandom pinned on both sides: with reseed=1, stock reseeds every new level from `sys_random_seed()` | yes: `urandom`, `urandom_bindall` (`--urandom-fixed`) |
| `seeds/f2_setseed` with `nle_set_seed` | the call before key 3 on both sides (`phv_seed` = `phv.c` + `src/phv_seed.patch`, `SETSEED=K,core,disp,reseed,lgen`) | yes: `setseed` |
| the seeding API | several games in one process, the API from other threads (`src/seedapi.c`) | yes: `seedapi` |
| `badoptions/*` (3) | a digest before the hero exists. The state digest reads `youmonst.data` (via ACURR) and would crash both sides. `phv_pre` (`src/phv_pre.patch`) digests the digest line and the raw observation buffers until `in_normal_game`, and names the options file by its content, so the error text, which names the file, matches | yes: `badoptions`, `badoptions_bindall` (UNCONTROLLED) |
| `ckptrender/*` (3) | checkpoint mode: a checkpoint transplant every 97 keys and every probe after every key (`--ckpt 97 --probes`); the `ckpt_bindall_*` logs also in bind-all, where `obs.bl` is not compared. Expected: IDENTICAL \| STATE_IDENTICAL | yes: `regress_ckpt`, `regress_ckpt_bindall` |
| `weightprobe/x_drain_2_fz2` | probe mode: every probe after every key (`--probes`), against stock with status_updates (default mode), `obs.bl` compared. Expected: IDENTICAL \| STATE_IDENTICAL. The fix's wider check compared `struct nh_ctx` before and after every `nle_weight` call over 63 reach and ci logs. | yes: `regress_ckpt` |

`corpora/regress/README.md` describes each group, its fix and how it failed before.

## Files

- `certify.sh` runs the tiers and single certifications.
- `src/phv.c` is the verifier. It runs both sides, compares and reruns.
- `src/phd_stock.c` is the stock side of the digest, with the emulation of the engine's deliberate observation differences.
- `src/phv_poke.c` is the state-perturbation control.
- `src/keylog.h` holds key-log parsing and the per-worker hack directory.
- `src/appearance_canon.h` is used by `phd_stock.c`.
- `src/phv_seed.patch`, `src/phv_pre.patch`, `src/urandom_fixed.c` and `src/seedapi.c` serve the special modes.
- `tools/verdict.py` is the verdict step.
- `tools/controls.py` plans and checks the controls.
- `tools/setseed.sh` and `tools/seedapi.sh` are the special runs.
- `tools/compare_verdicts.py` compares two runs' verdict lines game by game.
- `mutate.sh`, `tools/mutate.py` and `phv mutant` are the mutation runs. `fuzz.sh` and `src/phfuzz.c` are the coverage-guided
  game generator.
- `refs.toml` holds the pins: the sdist, the patch, the compiler, the `__FILE__` prefix and build stamp, the reference library
  and its data, and the digest and stock adapter ids.
- `stock/build.sh` builds the reference; `stock/attknum.patch` is its patch; `stock/aborts.tsv` lists the reference's aborts.
- `known.tsv` lists the known differences: mode, game, class, and the exact verdict line.
- `corpora/` holds `regress/` and `regress.tsv` (in the repository), `assets.tsv`, `fetch.sh` and `pack.sh`.

## Changing the digest

The digest id covers `src/ph_digest.c` and `include/ph_digest.h`, and certify.sh refuses an id other than the one pinned in
`refs.toml`.

Re-pinning is a review step, not a build step. A new definition is pinned only after three coverage checks pass on it:
1. Static field parity against the stock-diff harness's `state_dump.c`.
2. Partition parity on 82 games, both sides: no two keys that `state_dump.c` tells apart may hash equal.
3. A poke sweep: every poke in every identical game, with and without the digest workspace.

Those checks need the stock-diff harness. They are not part of this directory.
