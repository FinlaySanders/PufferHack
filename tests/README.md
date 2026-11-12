# tests

`make test` builds the library and runs these against it:

- `smoke.c`: the public API end to end, compiled with `pufferhack.h` alone (`-Wall -Wextra`).
- `badoptions.c`: options NetHack rejects play as stock does (config error, then the game) instead of crashing.
- `teardown.c`: ending a game mid-command frees it as stock would.
- `rndargs.c`: `rn2`, `rnl`, `rnd` and `d` answer a bad argument as stock's post-release build does, without a draw.
- `caches.c`: per-process caches hold what each game reads (options files rewritten in place, two data directories,
  a refused wizard mode).
- `latebind.c`: observation buffers bound after the first step show what stock would, or are refused.
- `ckpt_save.c`: saving a checkpoint leaves the saving game unchanged.
- `ckpt_history.c`: a loaded game shows the saving game's `^P` message history.
- `ckpt_diff.c`: through the public API, `ph_ckpt_diff` finds no difference between two saves of one moment, nor between a
  checkpoint and a fresh game that loaded it and saved again, and finds one a key later. The count it returns equals the
  differences it reports, both ways round, and a checkpoint cut short is refused. The loaded game then plays 200 keys as
  the original does.
- `ckptopts.c`: a checkpoint loads only into a game started with the same options.
- `config.c`: each `ph_config` field through the public API. It covers:
  - the seeds, and `ph_get_seed` with reseed;
  - an options string against the same options in a file;
  - `var_dir`, with the game logs and without them (`skip_gamelogs`);
  - the private directory a game without `var_dir` gets and loses at `ph_end`;
  - the wizard-mode `wizkit`;
  - `spawn_monsters` and `underfoot_glyphs`;
  - the seeded clock's moon;
  - the version: the `v` command names NetHack 3.6.6 or 3.6.7 as configured, and another value is refused.
- `keylog.c`: games played as the trainer plays them (its options and bindings, partial fills with a refresh after every
  key), each logged with `include/ph_keylog.h`; every log reads back as the verifier reads it. `make test` leaves the logs
  in `build/test/keylog.d` (NetHack 3.6.6) and `build/test/keylog367.d` (3.6.7, `V 367`), for
  `verify/certify_run.sh build/test/keylog.d build`.

The tests of engine internals use the engine's own interface through `engine.h`; programs use `include/pufferhack.h`.
Exactness against stock NLE is checked by `verify/` (see its README).
