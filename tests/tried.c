/* inv_state byte 7 name tags: a type named after a use that did not identify it ("Call a ... potion:" answered "tried")
   reads 4; an unnamed unknown type 0 */
#include <stdio.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static unsigned char lets[PH_INVENTORY_SIZE], classes[PH_INVENTORY_SIZE];
static signed char ist[PH_INVENTORY_SIZE * PH_INV_STATE_FIELDS];
static int misc[PH_MISC_SIZE];
static int fails;
static ph_game *g;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void key(int k) { obs.action = k; g = ph_step(g, &obs); }
static int slot_of(int cls)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (classes[i] == cls)
            return i;
    return -1;
}

int
main(int argc, char **argv)
{
    ph_config cfg;
    char err[256];
    int called = 0;

    if (argc < 2) return 2;
    obs.blstats = bl, obs.message = msg, obs.misc = misc, obs.inv_strs = strs, obs.inv_letters = lets, obs.inv_oclasses = classes, obs.inv_state = ist;
    ph_config_default(&cfg);
    cfg.data_dir = argv[1], cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)) || ph_build(g, &obs, "xl 5\nitem unid uncursed potion of fruit juice\nitem unid uncursed potion of fruit juice\n", err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        return 1;
    }
    int p = slot_of(8);
    CHECK(p >= 0 && ist[p * PH_INV_STATE_FIELDS + 7] == 0, "an untried potion: tag %d", p >= 0 ? ist[p * PH_INV_STATE_FIELDS + 7] : -1);
    key('q'), key(lets[p]);
    for (int i = 0; i < 30 && (misc[0] || misc[1] || misc[2]); i++) {
        if (misc[1] && strstr((char *) msg, "Call a")) {
            for (const char *c = "tried\r"; *c; c++) key(*c);
            called = 1;
        } else
            key(misc[2] ? '\r' : 27);
    }
    p = slot_of(8);
    CHECK(called, "the game asked to call the potion");
    CHECK(p >= 0 && strstr((char *) strs + p * PH_INVENTORY_STR_LENGTH, "called tried") != 0, "the potion is called tried: '%s'",
          p >= 0 ? (char *) strs + p * PH_INVENTORY_STR_LENGTH : "");
    CHECK(p >= 0 && ist[p * PH_INV_STATE_FIELDS + 7] == 4, "tag %d", p >= 0 ? ist[p * PH_INV_STATE_FIELDS + 7] : -1);
    ph_end(g);
    printf(fails ? "tried: %d failures\n" : "ok: name tags (%d failures)\n", fails);
    return fails != 0;
}
