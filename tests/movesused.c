/* ph_moves_used: the moves the hero has spent. A refused or cancelled command (nothing to drink, nothing to read, a
   cancelled prompt) leaves it unchanged; each search adds one, and for a fast hero 30 searches add 30 moves while the
   game's turn counter advances by fewer (extra moves in a turn), which is why the counter, not the turn, tells a refusal. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* one key, then any --More-- or prompt answered with ESC */
static ph_game *
key(ph_game *g, int k)
{
    obs.action = k;
    g = ph_step(g, &obs);
    for (int i = 0; g && i < 20 && (misc[0] || misc[1] || misc[2]) && !obs.done; i++) {
        obs.action = 27;
        g = ph_step(g, &obs);
    }
    return g;
}

int
main(int argc, char **argv)
{
    ph_config cfg;
    char err[256];

    if (argc < 3) {
        fprintf(stderr, "usage: movesused DATADIR OPTIONSFILE\n");
        return 2;
    }
    ph_config_default(&cfg);
    cfg.data_dir = argv[1];
    cfg.options_file = argv[2];
    cfg.seeded = 1, cfg.seed_core = 21, cfg.seed_disp = 22, cfg.seeded_clock = 1, cfg.clock_seed = 23;
    obs.blstats = bl, obs.message = msg, obs.misc = misc;
    ph_game *g = ph_start(&obs, &cfg);
    for (int i = 0; g && i < 20 && misc[2] && !obs.done; i++) {
        obs.action = '\r';
        g = ph_step(g, &obs);
    }
    CHECK(g && ph_build(g, &obs, "keep\nintrinsic fast\nhp 300 300\n", err, sizeof err) == 0, "build: %s", err);

    long m0 = ph_moves_used(g), t0 = bl[PH_BL_TIME];
    g = key(g, 'q'); /* nothing to drink */
    g = key(g, 'r'); /* nothing to read */
    g = key(g, 'P'); /* nothing to put on */
    CHECK(ph_moves_used(g) == m0, "refused commands spent %ld moves", ph_moves_used(g) - m0);
    CHECK(bl[PH_BL_TIME] == t0, "refused commands moved the clock %ld -> %ld", t0, bl[PH_BL_TIME]);

    m0 = ph_moves_used(g), t0 = bl[PH_BL_TIME];
    for (int i = 0; i < 30 && !obs.done; i++)
        g = key(g, 's');
    long dm = ph_moves_used(g) - m0, dt = bl[PH_BL_TIME] - t0;
    CHECK(!obs.done, "the hero died while searching");
    CHECK(dm == 30, "30 searches spent %ld moves", dm);
    CHECK(dt < 30 && dt > 0, "a fast hero's 30 searches took %ld turns (fewer than 30 expected)", dt);
    ph_end(g);
    if (fails)
        return 1;
    printf("movesused: ok (refusals 0 moves; 30 searches = 30 moves in %ld turns)\n", dt);
    return 0;
}
