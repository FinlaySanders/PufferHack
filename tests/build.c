/* ph_build: start states. A Valkyrie rebuilt at the Castle with a late-game kit (level, HP, attributes, intrinsics, worn
   items read back from the observation), played on; a checkpoint of it loaded into a second game gives the same state;
   the Astral Plane with the Amulet; the Mines; and specs that must be refused. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static unsigned char lets[PH_INVENTORY_SIZE], classes[PH_INVENTORY_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static int
has_item(const char *needle)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (strstr((char *) strs + i * PH_INVENTORY_STR_LENGTH, needle))
            return 1;
    return 0;
}

static void
dump_inv(void)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        printf("  %c - %s\n", lets[i], (char *) strs + i * PH_INVENTORY_STR_LENGTH);
}

static ph_game *
start(ph_config *cfg)
{
    ph_game *g = ph_start(&obs, cfg);
    if (!g) {
        printf("FAIL ph_start\n");
        fails++;
    }
    return g;
}

static const char castle_spec[] =
    "# a Valkyrie at the Castle\n"
    "xl 14\n"
    "hp 120 140\n"
    "pw 30 35\n"
    "attr St 18/**\n"
    "attr Dx 16\n"
    "intrinsic poison_res\n"
    "intrinsic telepat\n"
    "luck 10\n"
    "align 40\n"
    "prayer 200\n"
    "turn 25000\n"
    "skill long sword expert\n"
    "item worn blessed +2 gray dragon scale mail\n"
    "item worn blessed +2 pair of speed boots\n"
    "item worn blessed +1 helm of brilliance\n"
    "item worn uncursed +0 gauntlets of power\n"
    "item worn uncursed amulet of reflection\n"
    "item wield blessed +2 Mjollnir\n"
    "item blessed bag of holding\n"
    "item uncursed unicorn horn\n"
    "item uncursed wand of digging (0:8)\n"
    "item let=z unid uncursed ring of levitation\n"
    "item 2 blessed scrolls of charging\n"
    "level castle at random\n";

int
main(int argc, char **argv)
{
    ph_config cfg;
    char err[256];

    if (argc < 3) {
        fprintf(stderr, "usage: build DATADIR OPTIONSFILE\n");
        return 2;
    }
    ph_config_default(&cfg);
    cfg.data_dir = argv[1];
    cfg.options_file = argv[2];
    cfg.seeded = 1;
    cfg.seed_core = 7;
    cfg.seed_disp = 8;
    obs.blstats = bl;
    obs.message = msg;
    obs.inv_strs = strs;
    obs.inv_letters = lets;
    obs.inv_oclasses = classes;
    obs.misc = misc;

    /* the Castle */
    ph_game *g = start(&cfg);
    if (!g)
        return 1;
    int rc = ph_build(g, &obs, castle_spec, err, sizeof err);
    CHECK(rc == 0, "castle build: %s", err);
    printf("castle: xl %ld hp %ld/%ld pw %ld/%ld ac %ld depth %ld dnum %ld dlevel %ld time %ld str %ld\n", bl[PH_BL_XP],
           bl[PH_BL_HP], bl[PH_BL_HPMAX], bl[PH_BL_ENE], bl[PH_BL_ENEMAX], bl[PH_BL_AC], bl[PH_BL_DEPTH], bl[PH_BL_DNUM],
           bl[PH_BL_DLEVEL], bl[PH_BL_TIME], bl[PH_BL_STR125]);
    dump_inv();
    CHECK(bl[PH_BL_XP] == 14, "xl %ld", bl[PH_BL_XP]);
    CHECK(bl[PH_BL_HP] == 120 && bl[PH_BL_HPMAX] == 140, "hp %ld/%ld", bl[PH_BL_HP], bl[PH_BL_HPMAX]);
    CHECK(bl[PH_BL_DNUM] == 0 && bl[PH_BL_DEPTH] >= 25, "castle depth %ld dnum %ld", bl[PH_BL_DEPTH], bl[PH_BL_DNUM]);
    CHECK(bl[PH_BL_TIME] == 25000, "time %ld", bl[PH_BL_TIME]);
    CHECK(bl[PH_BL_AC] < -5, "ac %ld", bl[PH_BL_AC]);
    CHECK(has_item("gray dragon scale mail (being worn)"), "dragon scale mail worn");
    CHECK(has_item("Mjollnir (weapon in hand"), "Mjollnir wielded");
    CHECK(has_item("speed boots (being worn)"), "speed boots worn");
    CHECK(!has_item("ring of levitation"), "an unidentified ring shows its appearance");
    int intr = ph_intrinsics(g);
    CHECK((intr & 1) && (intr & 32) && (intr & 128), "intrinsics %x: poison, telepathy, intrinsic speed (Valkyrie XL7)", intr);
    /* a checkpoint of the built game, loaded into a fresh game with the same options, gives the same state */
    size_t len = 0;
    void *ck = ph_ckpt_save(g, &len);
    CHECK(ck && len, "checkpoint saved");
    long saved[PH_BLSTATS_SIZE];
    memcpy(saved, bl, sizeof saved);
    /* the built game plays on (late-game monsters may well kill a hero who only searches: 20 turns) */
    long t0 = bl[PH_BL_TIME];
    for (int i = 0; i < 60 && !obs.done && bl[PH_BL_TIME] < t0 + 20; i++) {
        obs.action = misc[2] ? '\r' : misc[0] ? '\033' : 's';
        g = ph_step(g, &obs);
    }
    CHECK(obs.done || bl[PH_BL_TIME] > t0, "played on: done %d time %ld", obs.done, bl[PH_BL_TIME]);
    ph_end(g);
    g = start(&cfg);
    if (g && ck) {
        CHECK(ph_ckpt_load(g, ck, len) == 0, "checkpoint loaded");
        g = ph_refresh(g, &obs);
        CHECK(!memcmp(saved, bl, sizeof saved), "same status after load (time %ld vs %ld, depth %ld vs %ld)", bl[PH_BL_TIME],
              saved[PH_BL_TIME], bl[PH_BL_DEPTH], saved[PH_BL_DEPTH]);
        CHECK(has_item("gray dragon scale mail (being worn)"), "kit after load");
    }
    ph_ckpt_free(ck);
    ph_end(g);

    /* the Astral Plane, which needs the Amulet */
    g = start(&cfg);
    rc = ph_build(g, &obs, "xl 20\nitem the Amulet of Yendor\nlevel astral\n", err, sizeof err);
    CHECK(rc == 0, "astral build: %s", err);
    printf("astral: depth %ld dnum %ld dlevel %ld\n", bl[PH_BL_DEPTH], bl[PH_BL_DNUM], bl[PH_BL_DLEVEL]);
    CHECK(bl[PH_BL_DNUM] == 7 && has_item("Amulet of Yendor"), "on the planes with the Amulet: dnum %ld", bl[PH_BL_DNUM]);
    ph_end(g);
    g = start(&cfg);
    rc = ph_build(g, &obs, "level astral\n", err, sizeof err);
    CHECK(rc == -1 && strstr(err, "Amulet"), "the planes without the Amulet refused: %d %s", rc, err);
    ph_end(g);

    /* Minetown, standing on its up stairs, with the starting kit kept and the pet left behind */
    g = start(&cfg);
    rc = ph_build(g, &obs, "keep\nlevel minetn at up\n", err, sizeof err);
    CHECK(rc == 0 && bl[PH_BL_DNUM] == 2, "minetown: %s dnum %ld depth %ld", err, bl[PH_BL_DNUM], bl[PH_BL_DEPTH]);
    CHECK(has_item("long sword"), "starting kit kept");
    ph_end(g);

    /* skipbad lists what it could not make; identical spec items stay separate stacks; a dungeon level by its depth */
    g = start(&cfg);
    rc = ph_build(g, &obs, "skipbad\nitem frobozz\nitem uncursed egg\nitem uncursed egg\nlevel gehennom depth 40\n", err, sizeof err);
    int eggs = 0;
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        eggs += strstr((char *) strs + i * PH_INVENTORY_STR_LENGTH, "egg") != 0;
    CHECK(rc == 0 && strstr(err, "frobozz"), "skipbad: %d %s", rc, err);
    CHECK(eggs == 2, "two egg stacks: %d", eggs);
    CHECK(bl[PH_BL_DNUM] == 1 && bl[PH_BL_DEPTH] == 40, "gehennom depth 40: dnum %ld depth %ld", bl[PH_BL_DNUM], bl[PH_BL_DEPTH]);
    ph_end(g);

    /* the hero arrives on the Castle's up stairs (a monster standing there is moved, as goto_level would): no two share a square */
    {
        extern int nle_check_monsters(void *, char *, size_t);
        int bad = 0;
        char why[256];
        for (int k = 0; k < 120; k++) {
            ph_config c2 = cfg;
            c2.seed_core = 1000 + k;
            ph_game *g2 = start(&c2);
            if (!g2)
                break;
            rc = ph_build(g2, &obs, "level castle at up\n", err, sizeof err);
            if (rc == 0 && nle_check_monsters(g2, why, sizeof why))
                bad++, printf("  seed %d: %s\n", 1000 + k, why);
            ph_end(g2);
        }
        CHECK(!bad, "castle arrivals with two on one square: %d", bad);
    }

    /* killed Medusa: a hero at the Castle who climbs to Medusa's level and attacks around him is not stoned by her gaze */
    {
        int stoned[2] = { 0, 0 };
        for (int k = 0; k < 16; k++)
            for (int with = 0; with < 2; with++) {
                ph_config c2 = cfg;
                c2.seed_core = 2000 + k;
                ph_game *g2 = start(&c2);
                if (!g2)
                    break;
                rc = ph_build(g2, &obs, with ? "xl 20\nkilled Medusa\nlevel castle at up\n" : "xl 20\nlevel castle at up\n", err, sizeof err);
                CHECK(rc == 0, "castle build: %s", err);
                static const char keys[] = "<FhFjFkFlFyFuFbFnssss";
                for (int i = 0; keys[i] && !obs.done && !strstr((char *) msg, "turn to stone"); i++) {
                    while ((misc[0] || misc[1] || misc[2]) && !obs.done && !strstr((char *) msg, "turn to stone")) {
                        obs.action = misc[2] ? '\r' : '\033';
                        g2 = ph_step(g2, &obs);
                    }
                    obs.action = keys[i];
                    g2 = ph_step(g2, &obs);
                }
                stoned[with] += !!strstr((char *) msg, "Medusa's gaze");
                ph_end(g2);
            }
        CHECK(stoned[0] > 0 && stoned[1] == 0, "stoned by Medusa on arrival: %d of 16 without 'killed Medusa', %d with", stoned[0], stoned[1]);
    }
    g = start(&cfg);
    rc = ph_build(g, &obs, "killed newt\n", err, sizeof err);
    CHECK(rc == -1 && strstr(err, "not a unique"), "killed newt: %d %s", rc, err);
    ph_end(g);

    /* levelseed: two different kits made with the same levelseed arrive on the same Castle; without it the levels differ */
    {
        static short ga[PH_ROWS * PH_COLS], gb[PH_ROWS * PH_COLS];
        const char *ka = "xl 14\nitem uncursed wand of cold (0:8)\nitem 2 uncursed food rations\n",
                   *kb = "xl 14\nitem uncursed ring of levitation\nitem 4 blessed potions of full healing\nitem uncursed wand of striking (0:8)\n";
        char spec[512];
        int same[2] = { 0, 0 };
        for (int k = 0; k < 8; k++)
            for (int with = 0; with < 2; with++) {
                short *gs[2] = { ga, gb };
                for (int v = 0; v < 2; v++) {
                    ph_config c2 = cfg;
                    c2.seed_core = 3000 + k;
                    ph_game *g2 = start(&c2);
                    if (!g2)
                        break;
                    obs.glyphs = gs[v];
                    snprintf(spec, sizeof spec, "%s%slevel castle at up\n", v ? kb : ka, with ? "levelseed 4242\n" : "");
                    rc = ph_build(g2, &obs, spec, err, sizeof err);
                    CHECK(rc == 0, "levelseed build: %s", err);
                    obs.glyphs = NULL;
                    ph_end(g2);
                }
                same[with] += !memcmp(ga, gb, sizeof ga);
            }
        CHECK(same[1] == 8 && same[0] < 8, "same arrival map: %d of 8 with levelseed, %d of 8 without", same[1], same[0]);
    }

    /* refusals */
    g = start(&cfg);
    rc = ph_build(g, &obs, "frobnicate 3\n", err, sizeof err);
    CHECK(rc == -1 && strstr(err, "unknown command"), "unknown command: %d %s", rc, err);
    ph_end(g);
    g = start(&cfg);
    rc = ph_build(g, &obs, "item worn uncursed wand of digging\n", err, sizeof err);
    CHECK(rc == -1 && strstr(err, "cannot be worn"), "wand worn: %d %s", rc, err);
    ph_end(g);
    printf(fails ? "build: %d FAILED\n" : "build: ok\n", fails);
    return fails ? 1 : 0;
}
