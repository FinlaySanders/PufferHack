/* ph_route_info: the Mines branch sits at main depth 2..4 and Minetown 3..4 levels into the Mines; ph_special_level bit 64
   marks Minetown (a hero built there) and nowhere else */
#include <stdio.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void
one(const char *dir, const char *spec, int seed, int want_mt)
{
    ph_config cfg;
    ph_game *g;
    char err[256];
    int fork = -9, mt = -9;

    ph_config_default(&cfg);
    cfg.data_dir = dir, cfg.seeded = 1, cfg.seed_core = seed, cfg.seed_disp = seed + 1;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return;
    if (spec && ph_build(g, &obs, spec, err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
    }
    ph_route_info(g, &fork, &mt);
    CHECK(fork >= 2 && fork <= 4 && mt >= fork + 3 && mt <= fork + 4, "seed %d: fork %d, minetown %d", seed, fork, mt);
    int b = ph_special_level(g);
    CHECK(!!(b & 64) == want_mt && (!want_mt || (bl[PH_BL_DEPTH] == mt && (b & 8))), "seed %d: special bits %d at depth %ld (minetown %d)", seed, b, bl[PH_BL_DEPTH], mt);
    ph_end(g);
}

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    obs.blstats = bl, obs.message = msg, obs.misc = misc;
    for (int s = 1; s <= 5; s++)
        one(argv[1], NULL, s, 0);
    one(argv[1], "xl 8\nlevel minetn at up\n", 11, 1);
    printf(fails ? "route: %d failures\n" : "ok: route facts (%d failures)\n", fails);
    return fails != 0;
}
