/* kitkeep (ph_build): kit dropout. A Valkyrie with a worn cloak of magic resistance, speed boots, a ring of free action, a
   wielded long sword, a bag of holding holding a potion and a sack holding a wand of death, the Amulet and some stacks:
   kitkeep 0 leaves only the Amulet (the properties the worn items gave are gone, AC goes back up, the object chains are
   clean); kitkeep 1 changes nothing; one seed gives the same kit twice and kits nested across F; the wand kept inside
   the sack keeps the sack and the bag. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pufferhack.h"

int nle_check_objects(void *, char *, size_t);

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static unsigned char lets[PH_INVENTORY_SIZE], classes[PH_INVENTORY_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
#define MR (1 << 13)
#define FREE_ACTION (1 << 14)
#define VERY_FAST (1 << 26)

static const char kit[] =
    "xl 14\n"
    "item worn let=a blessed +2 cloak of magic resistance\n"
    "item worn let=b uncursed +0 speed boots\n"
    "item rring let=c uncursed ring of free action\n"
    "item wield let=d uncursed +1 long sword\n"
    "item let=e uncursed bag of holding\n"
    "item in=e blessed potion of full healing\n"
    "item in=e let=f uncursed sack\n"
    "item in=f uncursed wand of death (0:5)\n"
    "item let=g Amulet of Yendor\n"
    "item let=h 3 uncursed food rations\n"
    "item let=i uncursed scroll of teleportation\n"
    "item let=j uncursed wand of digging (0:6)\n"
    "item let=k uncursed unicorn horn\n"
    "item let=l uncursed amulet of life saving\n"
    "item let=m 2 uncursed potions of extra healing\n";

/* the inventory as a string: letter and text per line */
static void
inventory(char *out, size_t cap)
{
    size_t k = 0;

    out[0] = 0;
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i] && k + PH_INVENTORY_STR_LENGTH + 4 < cap; i++)
        k += snprintf(out + k, cap - k, "%c %s\n", lets[i], (char *) strs + i * PH_INVENTORY_STR_LENGTH);
}

static int
ninv(void)
{
    int n = 0;

    while (n < PH_INVENTORY_SIZE && lets[n])
        n++;
    return n;
}

/* a new game with the kit built, then (when DROP) the dropout spec; returns the game */
static ph_game *
kitted(ph_config *cfg, const char *drop)
{
    char err[256];
    ph_game *g = ph_start(&obs, cfg);

    for (int i = 0; g && i < 20 && misc[2] && !obs.done; i++) {
        obs.action = '\r';
        g = ph_step(g, &obs);
    }
    if (!g)
        return NULL;
    CHECK(ph_build(g, &obs, kit, err, sizeof err) == 0, "build: %s", err);
    if (drop) {
        int rc = ph_build(g, &obs, drop, err, sizeof err);
        CHECK(rc == 0, "kitkeep: %s", err);
        ph_refresh(g, &obs);
    }
    return g;
}

int
main(int argc, char **argv)
{
    ph_config cfg;
    char full[8192], a[8192], b[8192], spec[128], err[256], dump[16384];
    long ac_full;
    int props_full, n_full;

    if (argc < 3) {
        fprintf(stderr, "usage: kitkeep DATADIR OPTIONSFILE\n");
        return 2;
    }
    ph_config_default(&cfg);
    cfg.data_dir = argv[1];
    cfg.options_file = argv[2];
    cfg.seeded = 1, cfg.seed_core = 11, cfg.seed_disp = 12, cfg.seeded_clock = 1, cfg.clock_seed = 13;
    obs.blstats = bl, obs.message = msg, obs.inv_strs = strs, obs.inv_letters = lets, obs.inv_oclasses = classes, obs.misc = misc;

    ph_game *g = kitted(&cfg, NULL);
    inventory(full, sizeof full);
    ac_full = bl[PH_BL_AC], props_full = ph_known_props(g), n_full = ninv();
    CHECK((props_full & (MR | FREE_ACTION | VERY_FAST)) == (MR | FREE_ACTION | VERY_FAST), "the kit gives MR, free action, speed: %x", props_full);
    ph_end(g);

    g = kitted(&cfg, "pet keep\nkeep\nkitkeep 1 7\n");
    inventory(a, sizeof a);
    CHECK(!strcmp(a, full), "kitkeep 1 changed the kit:\n%s---\n%s", full, a);
    ph_end(g);

    g = kitted(&cfg, "pet keep\nkeep\nkitkeep 0 7\n");
    inventory(a, sizeof a);
    CHECK(ninv() == 1 && strstr(a, "Amulet of Yendor"), "kitkeep 0 should leave only the Amulet:\n%s", a);
    CHECK(!(ph_known_props(g) & (MR | FREE_ACTION | VERY_FAST)), "properties left after kitkeep 0: %x", ph_known_props(g));
    CHECK(bl[PH_BL_AC] > ac_full, "AC %ld after kitkeep 0, %ld with the kit", bl[PH_BL_AC], ac_full);
    CHECK(nle_check_objects(g, err, sizeof err) == 0, "object chains after kitkeep 0: %s", err);
    ph_end(g);

    g = kitted(&cfg, NULL);
    CHECK(ph_build(g, &obs, "kitkeep 0.5 3\n", err, sizeof err) != 0, "kitkeep without keep must be refused");
    ph_end(g);

    int nested = 0, wand_kept = 0, smaller = 0;
    for (unsigned long seed = 1; seed <= 24; seed++) {
        snprintf(spec, sizeof spec, "pet keep\nkeep\nkitkeep 0.5 %lu\n", seed);
        g = kitted(&cfg, spec);
        inventory(a, sizeof a);
        int na = ninv();
        CHECK(nle_check_objects(g, err, sizeof err) == 0, "object chains, seed %lu: %s", seed, err);
        dump[0] = 0;
        ph_hero_dump(g, dump, sizeof dump);
        if (strstr(dump, "wand of death")) {
            wand_kept++;
            CHECK(strstr(a, "bag of holding") && strstr(dump, "sack"), "seed %lu: the wand stayed but not its sack and bag\n%s", seed, a);
        }
        ph_end(g);
        g = kitted(&cfg, spec);
        inventory(b, sizeof b);
        CHECK(!strcmp(a, b), "seed %lu: two kits from one seed differ", seed);
        ph_end(g);
        snprintf(spec, sizeof spec, "pet keep\nkeep\nkitkeep 0.75 %lu\n", seed);
        g = kitted(&cfg, spec);
        inventory(b, sizeof b);
        int sub = 1; /* by inventory letter: a container's text changes with what it holds */
        for (char *line = a; *line; line = strchr(line, '\n') + 1) {
            char key[4] = {'\n', line[0], ' ', 0};
            if (b[0] != line[0] && !strstr(b, key))
                sub = 0;
        }
        nested += sub;
        smaller += na < n_full;
        ph_end(g);
    }
    CHECK(nested == 24, "kits at 0.5 inside the kit at 0.75 for the same seed: %d of 24", nested);
    CHECK(smaller >= 20 && wand_kept >= 3, "kitkeep 0.5: %d of 24 kits smaller, the wand kept in %d", smaller, wand_kept);
    if (fails)
        return 1;
    printf("kitkeep: ok (%d items, nested 24/24, the wand kept %d/24 with its containers)\n", n_full, wand_kept);
    return 0;
}
