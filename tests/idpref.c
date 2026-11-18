/* ph_set_id_pref: a read identify scroll identifies the chosen item first, as a player picking it in the menu */
#include <stdio.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static unsigned char lets[PH_INVENTORY_SIZE], classes[PH_INVENTORY_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;
static ph_game *g;
static const char *data_dir;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void key(int k) { obs.action = k; g = ph_step(g, &obs); }
static int letter_of(int cls)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (classes[i] == cls)
            return lets[i];
    return 0;
}
static const char *line_of(int cls)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (classes[i] == cls)
            return (char *) strs + i * PH_INVENTORY_STR_LENGTH;
    return "";
}

/* read a cursed scroll of identify (exactly one item) with the pick on class PICK (0: none, the menu gets ESC) */
static void
read_id(int pick, const char *want_amulet, const char *want_ring)
{
    ph_config cfg;
    char err[256];

    ph_config_default(&cfg);
    cfg.data_dir = data_dir, cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return;
    if (ph_build(g, &obs, "xl 5\nitem unid uncursed ring of free action\nitem unid uncursed amulet of reflection\nitem cursed scroll of identify\n", err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
        return;
    }
    ph_set_id_pref(g, pick ? letter_of(pick) : 0);
    key('r'), key(letter_of(9));
    for (int i = 0; i < 20 && (misc[0] || misc[1] || misc[2]); i++) key(misc[2] && !strstr((char *) msg, "identify") ? '\r' : 27);
    CHECK(strstr(line_of(5), want_amulet) != 0, "pick %d: amulet '%s', wanted '%s'", pick, line_of(5), want_amulet);
    CHECK(strstr(line_of(4), want_ring) != 0, "pick %d: ring '%s', wanted '%s'", pick, line_of(4), want_ring);
    ph_end(g);
}

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    data_dir = argv[1];
    obs.blstats = bl, obs.message = msg, obs.misc = misc, obs.inv_strs = strs, obs.inv_letters = lets, obs.inv_oclasses = classes;
    read_id(5, "amulet of reflection", "ring"); /* the amulet picked: it is identified, the ring is not */
    CHECK(!strstr(line_of(4), "free action"), "the ring stays unknown");
    read_id(4, "amulet", "ring of free action");
    read_id(0, "amulet", "ring"); /* no pick: the menu comes up and is declined */
    CHECK(!strstr(line_of(5), "reflection") && !strstr(line_of(4), "free action"), "nothing picked, nothing identified");
    printf(fails ? "idpref: %d failures\n" : "ok: identify pick (%d failures)\n", fails);
    return fails != 0;
}
