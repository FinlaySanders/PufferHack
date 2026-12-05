# Regression logs

Key logs found while auditing the engine against stock NLE 0.9.0. Most reproduce a bug that has since been fixed: before its
fix the log differed from stock or crashed, after it the log is identical to stock. The rest are their controls, identical
before and after: the `_noline` twins, the reseed=0 seeds logs and `m_bare_35_fz_su`. `../games.tsv` assigns each log to
a corpus and gives its sha256 and key count; `../run.sh` (PASSES) runs each corpus in its modes.

| group | logs | before the fix | the fix |
|---|---|---|---|
| `autocomplete` | `ac_test` (the audit's repro), `ac_eff`, `ac_last`, `ac_menu`, each with an `_noline` twin | an options file with an AUTOCOMPLETE line segfaulted the engine in `initoptions`, before key 0 (exit 139) | AUTOCOMPLETE lines flip bits in a per-game bitmap over the read-only command table. The `_noline` twins are the same games without the lines; played back to back in one engine process (`--fork-jobs 1`), they show any flag that leaks into the next game |
| `firetrap` | `fire1_*` (6 vampire revivals), `ls2_*` (5 life-saved kobolds), `g060292_*` (a trainer game) | `mon` differs in mhpmax: the engine clamped a fire trap's mhpmax loss at mhp | mintrap lowers mhpmax by `rn2(num + 1)` again, as stock does, including down to 0 or below |
| `goldx` | `goldX_on` (rc file), `goldX_optstr` (options string), `opthelp` (the `?` options list) | DIVERGE at key 4: the engine ignored goldX; `opthelp` differed in `obs.tc` from key 2 | goldX's option entry points at the per-game flag |
| `hiddengold` | `hg2`, `hg3`, `hg5`, `hg5a`, `hg5n`, `hg6`, `hg6s` | `obs.bl` (default mode) or `obs.tc` (bind-all) differed at the key where gold merged into gold in a carried container: the cached hidden-gold total was stale | the container's merge branch marks the container dirty |
| `statusupdates` | `m_bare_35_fz` (rc `!status_updates`), `m_bare_35_fz_su` (the same log with the option on) | bind-all: DIVERGE at key 1688 (turn 513 against stock's 512). A hero whose levitation a bear trap blocks wriggles free, and the status pump's capacity refresh unblocked levitation before the move did, so stock's "You start to float in the air!" never came | the RL port's status pumps read capacity without touching game state. In default mode `m_bare_35_fz` differs by construction (`../../README.md`), so it runs in bind-all mode only |
| `seeds` | `f1_reseed*` (reseed=1, revisited levels, a samurai), `f1_reseed0*` (the same with reseed=0), `f2_setseed`, and `f2_setseed_a` to `_c` and `_u`: the same game with a `!seed` event before key 3 (`_u` with reseed and lgen, under the pinned /dev/urandom) | DIVERGE at key 10: the engine restarted both random streams from the initial seeds at every new level, where NLE 0.9.0 takes `sys_random_seed()`. `nle_set_seed` before key 3 diverged at key 5 | the initial seeds are in force only until `nle_start` returns, `nle_set_seed` and `nle_get_seed` act on the game passed in, and `lgen` is a start-time choice. The reseed=1 games need /dev/urandom pinned on both sides |
| `badoptions` | `badopt_rc_unknown`, `badopt_inline_unknown`, `badopt_rc_numpad` | segfault in `nle_start` (DIVERGE `empty@-1`) when NetHack rejects an option and waits for a key before the window port exists | `rl_nhgetch` without a port fills the observation as stock's not-started port does |
| `ckptrender` | `ckpt_bindall_cov7_s370_0000`, `ckpt_bindall_cov7_s373_0034_status_on`, `ckpt_probes_reach_l_air_00` | checkpoint mode: after a load the terminal, map and status buffers showed the target game's screen (STATE_DIVERGE at key 100 or 99 in `obs.ch co sp tc tk tu`); on the Plane of Air a load turned bubbles around (`cell`/`vis` at 212, `core` at 277) | checkpoint version 14 carries the display, and a checkpoint load skips `mv_bubble` |
| `weightprobe` | `x_drain_2_fz2` | probe mode: `nle_weight` set `context.botl` through `float_vs_flight`, so blstats refreshed a key early (`obs.bl` at key 2246: HP 0/-6 against stock's 24/24) | `nle_weight` puts the flags it touches back |

The `ckptrender` and `weightprobe` logs run in the checkpoint and probe passes (`regress_ckpt`, `regress_ckpt_bindall`).

## The other groups

### `boulder`

U-boulder (newcham walks on from the saved successor after each boulder drop, as stock does). Wizard-mode Valkyrie games from drv.c (scenario newcham: a hill giant picks up an item then a boulder, falls into a pit, is polymorphed into a newt that its own boulder kills; an older buried boulder lies elsewhere; DRV_OPT=,monpolycontrol,pettype:none, DRV_GEM=ruby for newcham_*, DRV_GEM=rock for rock_*). identical.list: run.sh pass LIBDIR identical.list, default and --bind-all modes, expected IDENTICAL | STATE_IDENTICAL for all seven (9f5c02281: newcham_s7, newcham_s17, rock_s17 STATE_DIVERGE at key 122 and newcham_s49, rock_s49 at key 121 in buried, cell, floor, vis, obs.gl (bind-all also obs.co, obs.tk): stock unburies boulder 38 onto the newt's square, the fork leaves it buried; newcham_s40 and rock_s40 are controls where the newt survives, identical on both builds). rock_s17 is the freed-successor case where the newt's death drop (a food ration from xkilled) reuses the rock's chunk (stock walks on from it, and so does the fork). stockcrash.list (rock_s7, the freed slot not reused, kept as X-boulder): both modes, expected ABORTED_BOTH keys 121 (stock rc 139, fork rc 0) on 9f5c02281 and on the fix; certify reports FAIL for it only because the abort is not on the reference's .aborts list.

### `configfile`

The options file's path in a later game's option help (gap 1, G1-2): base_ctl (@file) then cfg_strB (options string, ? g) back to back in one process, bind-all; expected IDENTICAL (fixed by the per-game configfile).

### `develstatus`

- `rndargs.c` + `rndargs.sh` (in the tree as tests/rndargs.c, run by `make test`): C test of rn2/rnl/rnd/d with bad and good arguments, built from a revision's src/rnd.c and src/isaac64.c with impossible() caught. `./rndargs.sh REPO REV BUILDDIR` (BUILDDIR: a build of REV, for its generated headers). Expected after the fix: "rndargs: ok" (each bad argument gives stock's result and impossible() text without a draw). Expected on 9f5c02281: "rndargs: FAIL" (rn2(0), rnl(0), rnd(0), d(1,0) SIGFPE; d(-1,6) timeout; rn2(-3), rnd(-1), d(2,-3) garbage draws). No key log can show this: no game is known to reach a bad argument.
- `statuslines3_g000008_881c19f466c238d2.keys`, `statuslines3_g000048_902080cd1eb4ad76.keys` (keys_both games with statuslines:3 and status_updates on instead of !status_updates; after the fix status_sanity_check runs 3,484 and 802 times and clears a flag render_status left set 3,415 and 801 times, counted with gdb): `run.sh pass LIBDIR LIST --controls 0`, default and --bind-all modes, expected IDENTICAL for both on 9f5c02281 and after the fix (5,707 keys played of 7,791 logged): the check's only effects are paniclog lines (suppressed, N28) and window-port flags no observation reads.

### `dogmove`

- `g050511_78b84175f8477096.keys` (keys_trainer3 g050511, 10,199 logged keys, 7,425 played; a confused tame purple worm engulfs the hero during its own dog_move and then moves): default and bind-all modes. Expected on 9f5c02281: DIVERGE in both (STATE_DIVERGE at key 5930 `cell` 15,9 m=0 vs stock's m=829, core RNG at 6015). Expected after the fix: IDENTICAL, in default and bind-all modes, and with the old harness's checkpoint transplant every 3, 10 or 97 keys (CKPT_EVERY with fork_replay_st, stock side src/stock_replay_st_je on ref/libnethack_stock37_gcc.so; STATE_IDENTICAL keys 7425; before the checkpoint change a transplant dropped the stale cell: `cell` from the first load).

### `mhitmbuf`

U-mhitm-buf (fix bb0466487 on 9f5c02281). Run run.sh pass LIBDIR identical.list and --corpus ub.list (absolute paths; use --controls 0, these lists are too small for planted controls), in default and --bind-all mode.
identical.list: expected IDENTICAL | STATE_IDENTICAL for all 7 logs in both modes. k8_61_*: the hero is hallucinating, with a tame leprechaun among invisible sleeping peaceful leprechauns, after 4 blessed potions of monster detection so the thief stays sensed when it teleports; this is AD_SGLD on an unseen victim with no "disappears" line. k14_91_*: the same with a tame water nymph and invisible sleeping hostile hill orcs (AD_SEDU). On 9f5c02281 every log DIVERGEs from disp at the theft key (the extra rndmonnam display draw), then glyphs and messages differ; 075, 139, 051, 143 and 196 also differ in core RNG and position.
ub.list: here stock prints its uninitialised buf. Logs: the nymph games k1_5_001, k1_5_015, k3_5_005, k3_5_007 and k3_5_011, the leprechaun game k4_9_096 (all from audit b05 scen) and trainer3 g016009. Expected for each: "DIVERGE first at key K: msg@K ... | STATE_DIVERGE first at key K: obs.msg@K", the exact lines in expected.tsv. bind-all also adds obs.tc at K, and obs.tk/obs.tu depending on stock's garbage bytes. Only the message bytes differ: the engine prints "?????? suddenly disappears!" where stock prints six bytes of a stale pointer, so RNG, key consumption and state stay equal. A stock-side rerun note is expected for these games, because the garbage changes between stock processes. On 9f5c02281 (before_9f5c02281.tsv), the longer name's extra --More-- changes core/xyt/u/ctx in k1_5_015, k3_5_005/007/011 and g016009, and the hallucinated name draw changes disp in k1_5_001 and k4_9_096.
mbscen.c + rc_b05: the generator (audit b05scen.c plus kinds 8/9/13/14). Build it with gcc -I<tree>/include -I<tree>/third_party/fcontext/include -I<build>/include -o mbscen mbscen.c -L<build> -lnethack. Then NETHACKDIR=<build>/dat ./mbscen OUT 8 61 150 450 rc_b05 makes k8_61_*, and ./mbscen OUT 14 91 200 500 rc_b05 makes k14_91_*. Both sets were generated on a 9f5c02281 build.

### `occupation`

N01 (dochugw takes already_saw_mon at any range while an occupation runs, as stock does). f1_icemelt.keys and f1_icemelt2.keys are the audit's b01 key logs (wizard-mode Valkyrie, seed 60554c1: a pool frozen by a wand of cold, a ring of invisibility, a wolf corpse eaten on the ice; a hell hound pup at distu 82 moves and breathes fire, the ice melts and the hero crawls out to distu 81). identical.list: run.sh pass LIBDIR identical.list --controls 0, default and --bind-all modes, expected IDENTICAL | STATE_IDENTICAL for both after the fix. On 9f5c02281 both modes give DIVERGE: f1_icemelt first at key 114 (fork "You stop eating the wolf corpse." at T:23, stock finishes at T:33), f1_icemelt2 first at key 157.

### `overview`

End-of-game overview after a death outside the dungeon (gap 6, G1): f101_0005_ovy bind-all (the overview is visible only in tty_chars; v0.1 differs at key 739), f101_0005_ov default and bind-all (life-saved control); expected IDENTICAL.

### `small`

N16 spawn_monsters stored as char (sp256.keys has M 256; sp1.keys, M 1, is the control): run.sh pass LIBDIR LIST default mode, expected IDENTICAL for both (9f5c02281: sp256 DIVERGE first at key 3: core@3, msg@6, xyt@6; sp1 IDENTICAL).
N26 #wizwhere 'Floating branches' (wizwhere.keys, wizard mode): run.sh pass with --bind-all, expected IDENTICAL | STATE_IDENTICAL (9f5c02281: STATE_DIVERGE first at key 11: obs.tc@11 obs.tk@11); default mode does not compare the terminal and is IDENTICAL before and after.
N27 lock and bones names (bones1.keys, rc without nobones, dies on DL5): ./fslog.sh fork LIBDIR bones1.keys OUT and ./fslog.sh stock LIBDIR bones1.keys OUT (LD_PRELOAD audit/verify/b12/shim/fslog.so; absolute paths), expected the fork's trace equal to stock's except stock's creat/unlink 1lock.1 (level files live in memory, R-files): unlink 1lock.0, creat 1lock.bn, rename 1lock.bn -> bonD0.5 (9f5c02281: unlink .0, creat .bn, rename .bn -> bonD0.5); certify verdicts are the same before and after in both modes: IDENTICAL keys 29 | STATE_DIVERGE first at key 27: cell@27, an object on stock's cell 8,6 at the bones save that a fresh stock process does not reproduce (RERUN_DIFFERS stock side).
N29 teardown dmonsfree (teardown_g000354.keys = keys_both/g000354, in the tree as tests/teardown.keys): make test, whose tests/teardown.c plays it, calls ph_end and looks for "dmonsfree: 1 removed doesn't match 0 pending" in tty_chars, expected "ok" (9f5c02281: FAIL); certify is IDENTICAL before and after (teardown follows the last compared key).
N30 apple joke on macOS: ./n30_check.sh ENGINE_SRC BUILDDIR preprocesses eat.c with and without MACOSX, expected "MACOSX: ... 1 time(s)" and "LINUX: ... 0 time(s)" as stock's eat.c (9f5c02281: 0 and 0); no key log shows it on Linux.
N31 toptenentry leak (l_medusa_00.keys, keys_reach, reaches Medusa's statues): ./vgbuild.sh ENGINE_SRC OUTDIR (pool-less -g build, malloc unwrapped), gcc -O1 -I<src>/include -I<src>/third_party/fcontext/include -I<src>/verify/src -o replay replay.c -L<out> -lnethack -Wl,-rpath,<out>, then valgrind --leak-check=full ./replay <build>/dat WORKDIR l_medusa_00.keys (absolute paths), expected no loss record in get_rnd_toptenentry (9f5c02281: 208 bytes in 1 blocks definitely lost); ckload.c the same way (two Medusa games, a checkpoint load from the first into the second) expected the same and no invalid free.

### `tinname`

Known empty tin named by the inventory export (G4-1): default and bind-all, expected IDENTICAL for all six logs (v0.1: 5 differ in core RNG, default mode).

### `windowtype`

windowtype in the options (gap 1, G1-1): wt_foo (an unknown port: stock's config error and wait; v0.1 ignored it) and wt_rl, the game waits before the hero exists; expected IDENTICAL. windowtype:tty is not testable: stock hangs reading the process's stdin (DEVIATIONS G-windowtype).
