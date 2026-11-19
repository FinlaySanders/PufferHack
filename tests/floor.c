/* ph_build floor TEXT: the object lies on a square 2..12 steps from the hero (identified unless unid) */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "pufferhack.h"
void nle_dump_objects(ph_game *, int); /* engine debug helper: the floor objects on stdout */

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* the Chebyshev distance from the hero of the nearest floor object of type OTYP (-1 none) */
static int
find(const char *data_dir, const char *spec, int otyp, int *known)
{
    ph_config cfg;
    ph_game *g;
    char err[256], line[256];
    int best = -1;

    ph_config_default(&cfg);
    cfg.data_dir = data_dir, cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return -2;
    if (ph_build(g, &obs, spec, err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
    } else {
        FILE *t = tmpfile();
        int saved = dup(1);
        fflush(stdout), dup2(fileno(t), 1);
        nle_dump_objects(g, 2000);
        fflush(stdout), dup2(saved, 1), close(saved);
        rewind(t);
        while (fgets(line, sizeof line, t)) {
            int ot, x, y; long q;
            const char *o = strstr(line, "otyp ");
            if (o && sscanf(o, "otyp %d quan %ld (%d,%d)", &ot, &q, &x, &y) == 4 && ot == otyp) {
                int d = abs(x - (int) bl[PH_BL_X]) > abs(y - (int) bl[PH_BL_Y]) ? abs(x - (int) bl[PH_BL_X]) : abs(y - (int) bl[PH_BL_Y]);
                if (best < 0 || d < best) best = d;
            }
        }
        fclose(t);
        *known = ph_known_props(g) >= 0 ? 1 : 0;
    }
    ph_end(g);
    return best;
}

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    obs.blstats = bl, obs.message = msg, obs.misc = misc;
    int k, d = find(argv[1], "xl 5\nfloor uncursed ring of levitation\nlevelseed 77\nlevel depth 3 at up\n", 160, &k);
    CHECK(d >= 1 && d <= 12, "a ring of levitation 2..12 steps away: distance %d", d);
    d = find(argv[1], "xl 13\nitem uncursed ring of levitation\nfloor uncursed ring of levitation\nlevelseed 1010002000\nlevel medusa at up\n", 160, &k);
    CHECK(d >= 1 && d <= 12, "on Medusa's level near the hero: distance %d", d);
    d = find(argv[1], "xl 5\nlevelseed 77\nlevel depth 3 at up\n", 160, &k);
    CHECK(d < 0, "no floor line, no ring: distance %d", d);
    printf(fails ? "floor: %d failures\n" : "ok: floor objects (%d failures)\n", fails);
    return fails != 0;
}
