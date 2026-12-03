# tests

`make test` builds the library and every test, and `tests/run.sh` runs them, printing `ok NAME` for each and stopping at
the first failure with its output. It then checks that no test wrote into the game data and that no game left its
private directory behind. The tests of engine internals use the engine's own interface through `engine.h`; the others
use `include/pufferhack.h` alone. Exactness against stock NLE is checked by `verify/` (see its README).

The public API:
- `smoke.c`: the API end to end, compiled with `pufferhack.h` alone (`-Wall -Wextra`).
- `build.c`: `ph_build` start states. A Valkyrie rebuilt at the Castle with a late-game kit (level, HP, attributes,
  intrinsics, worn items read back from the observation) and played on; a checkpoint of it loaded into a second game
  gives the same state; the Astral Plane with the Amulet; the Mines; and specs that must be refused.
- `kitkeep.c`: kit dropout (`kitkeep F SEED` in a `ph_build` spec). `kitkeep 0` leaves only the Amulet, with the worn items' properties gone and AC back up; `kitkeep 1` changes nothing; one seed gives the same kit twice and kits nested across F; an item kept inside a sack keeps the sack and the bag holding it.
- `movesused.c`: `ph_moves_used`, the moves the hero has spent: refused or cancelled commands leave it unchanged; a fast hero's 30 searches add 30 moves in fewer than 30 turns (why the counter, not the turn, tells a refusal).
- `floor.c`: `ph_build floor TEXT` puts the object on a square 2..12 steps from the hero (identified unless `unid`).
- `route.c`: `ph_route_info`: the Mines branch at main depth 2..4 and Minetown 3..4 levels into the Mines;
  `ph_special_level` bit 64 marks Minetown and nowhere else.
- `kprops.c`: `ph_known_props`: intrinsics plus the extrinsics whose source the player can name (an identified worn item
  or a seen artifact); an unidentified ring's or boots' property stays hidden.
- `idpref.c`: `ph_set_id_pref`: a read identify scroll identifies the chosen item first, as a player picking it in the
  menu.
- `engrid.c`: engrave-testing (DEVIATIONS X-engraveid): a message only one wand type gives identifies it; a shared message
  names the type with its candidates and identifies it once the other candidates are known.
- `wishid.c`: a wish identifies the type the player named and got (DEVIATIONS X-wishknown); a type the player did not name
  stays unidentified (a random or appearance wish, the Amulet of Yendor turned into a fake).
- `tried.c`: inventory name tags (`inv_state` byte 7): a type named after a use that did not identify it ("Call a ...
  potion:" answered "tried") reads 4; an unnamed unknown type 0.
- `ckpt_diff.c`: `ph_ckpt_diff` finds no difference between two saves of one moment, nor between a checkpoint and a fresh
  game that loaded it and saved again, and finds one a key later. The count it returns equals the differences it
  reports, both ways round, and a checkpoint cut short is refused. The loaded game then plays 200 keys as the original
  does.
- `config.c`: each `ph_config` field: the seeds, and `ph_get_seed` with reseed; an options string against the same
  options in a file; `var_dir`, with the game logs and without them (`skip_gamelogs`); the private directory a game
  without `var_dir` gets and loses at `ph_end`; the wizard-mode `wizkit`; `spawn_monsters` and `underfoot_glyphs`; the
  seeded clock's moon; the version (the `v` command names NetHack 3.6.6 or 3.6.7 as configured, and another value is
  refused).
- `keylog.c`: games played as the trainer plays them (its options and bindings, partial fills with a refresh after every
  key), each logged with `include/ph_keylog.h`; every log reads back as the verifier reads it. The logs stay in
  `build/test/keylog.d` (NetHack 3.6.6) and `build/test/keylog367.d` (3.6.7), for
  `verify/certify_run.sh build/test/keylog.d build`.

The engine:
- `badoptions.c`: options NetHack rejects play as stock does (config error, then the game) instead of crashing.
- `teardown.c`: ending a game mid-command frees it as stock would.
- `stopped.c`: `nle_settings.show_stopped` adds to a recording the top lines an ESC at `--More--` stopped, and nothing
  else: games played with and without it give the same observations after every key and the same hero, and the
  recording with the added records left out is the plain one.
- `rndargs.c`: `rn2`, `rnl`, `rnd` and `d` answer a bad argument as stock's post-release build does, without a draw.
- `caches.c`: per-process caches hold what each game reads (options files rewritten in place, two data directories, a
  refused wizard mode).
- `latebind.c`: observation buffers bound after the first step show what stock would, or are refused.
- `ckptopts.c`: a checkpoint loads only into a game started with the same options.
- `ckpt_save.c`: saving a checkpoint leaves the saving game unchanged.
- `ckpt_history.c`: a loaded game shows the saving game's `^P` message history.
