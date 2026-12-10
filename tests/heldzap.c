/* heldzap: a hero held by a bear trap that is no longer on its square (u.utrap set, no trap there) zaps a wand of opening
   at itself. Stock read the missing trap in openholdingtrap and crashed; here the hero is released (DEVIATIONS.md
   X-openhold). The held state is set directly, so this test reads the engine's own headers. */
#include "hack.h"
#include "nle.h"
#include <string.h>
nle_ctx_t *nle_start(nle_obs *, FILE *, nle_settings *);
nle_ctx_t *nle_step(nle_ctx_t *, nle_obs *);
int nle_build(nle_ctx_t *, nle_obs *, const char *, char *, size_t);
void nle_end(nle_ctx_t *);

static nle_obs obs;
static long bl[NLE_BLSTATS_SIZE];
static unsigned char msg[NLE_MESSAGE_SIZE], strs[NLE_INVENTORY_SIZE * NLE_INVENTORY_STR_LENGTH], lets[NLE_INVENTORY_SIZE];
static int misc[NLE_MISC_SIZE];
static char seen[4096];

static nle_ctx_t *
key(nle_ctx_t *g, int k)
{
    obs.action = k;
    g = nle_step(g, &obs);
    if (msg[0] && strlen(seen) + strlen((char *) msg) + 2 < sizeof seen) {
        strcat(seen, (char *) msg);
        strcat(seen, "\n");
    }
    return g;
}

int
main(int argc, char **argv)
{
    static nle_settings s;
    char err[256] = "";
    struct nh_ctx *saved;
    int wand = 0, held;

    if (argc < 2) {
        fprintf(stderr, "usage: heldzap DATADIR\n");
        return 2;
    }
    obs.blstats = bl, obs.message = msg, obs.inv_strs = strs, obs.inv_letters = lets, obs.misc = misc;
    snprintf(s.hackdir, sizeof s.hackdir, "%s", argv[1]);
    snprintf(s.options, sizeof s.options, "name:Agent,role:Val,race:human,gender:female,align:lawful,!autopickup,nobones,nolegacy");
    s.initial_seeds.seeds[0] = 7, s.initial_seeds.seeds[1] = 11, s.initial_seeds.use_init_seeds = 1;
    nle_ctx_t *g = nle_start(&obs, NULL, &s);
    if (!g) {
        printf("FAIL heldzap: no game started\n");
        return 1;
    }
    for (int i = 0; i < 20 && misc[2] && !obs.done; i++)
        g = key(g, '\r');
    if (nle_build(g, &obs, "item wand of opening\n", err, sizeof err)) {
        printf("FAIL heldzap: build: %s\n", err);
        return 1;
    }
    for (int i = 0; i < NLE_INVENTORY_SIZE && lets[i]; i++)
        if (strstr((char *) strs + i * NLE_INVENTORY_STR_LENGTH, "wand"))
            wand = lets[i];
    /* the hero stands on its starting square, where there is no trap */
    saved = nh_cur;
    nh_cur = (struct nh_ctx *) g->nh;
    u.utrap = 4, u.utraptype = TT_BEARTRAP;
    nh_cur = saved;
    seen[0] = 0;
    g = key(g, 'z');
    g = key(g, wand);
    g = key(g, '.');
    for (int i = 0; i < 10 && misc[2] && !obs.done; i++)
        g = key(g, '\r');
    nh_cur = (struct nh_ctx *) g->nh;
    held = u.utrap;
    nh_cur = saved;
    if (!wand || obs.done || held || !strstr(seen, "released from the bear trap")) {
        printf("FAIL heldzap: wand letter %d, game over %d, still held %d, messages:\n%s", wand, obs.done, held, seen);
        return 1;
    }
    nle_end(g);
    return 0;
}
