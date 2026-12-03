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
static unsigned char chars[PH_ROWS * PH_COLS];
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

/* the number on the dump's line KEY (ph_hero_dump), -999 without one */
static int
dump_int(const char *dump, const char *key)
{
    size_t k = strlen(key);

    for (const char *s = dump; (s = strstr(s, key)) != 0; s++)
        if ((s == dump || s[-1] == '\n') && s[k] == ' ')
            return atoi(s + k + 1);
    return -999;
}

static int
pets_in_view(void)
{
    int n = 0;

    for (int i = 0; i < PH_ROWS * PH_COLS; i++)
        n += chars[i] == 'f' || chars[i] == 'd';
    return n;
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

/* a new game may open on a --More-- (the full-moon or new-moon greeting): a checkpoint loads at a command prompt */
static ph_game *
start_at_prompt(ph_config *cfg)
{
    ph_game *g = start(cfg);

    for (int i = 0; g && i < 20 && misc[2] && !obs.done; i++) {
        obs.action = '\r';
        g = ph_step(g, &obs);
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
    obs.chars = chars;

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
    g = start_at_prompt(&cfg);
    if (g && ck) {
        CHECK(ph_ckpt_load(g, ck, len) == 0, "checkpoint loaded");
        g = ph_refresh(g, &obs);
        CHECK(!memcmp(saved, bl, sizeof saved), "same status after load (time %ld vs %ld, depth %ld vs %ld)", bl[PH_BL_TIME],
              saved[PH_BL_TIME], bl[PH_BL_DEPTH], saved[PH_BL_DEPTH]);
        CHECK(has_item("gray dragon scale mail (being worn)"), "kit after load");
    }
    ph_ckpt_free(ck);
    ph_end(g);

    /* know: types by name, a bag among them (the wish parser's bag comes with contents) and the imitation Amulet; a
       carried bag of holding then shows its name although the item itself is unidentified */
    g = start(&cfg);
    {
        char spec[4096] = "skipbad\n";
        for (int i = 0; i < 40; i++)
            strcat(spec, "know bag of holding\nknow wand of digging\n");
        strcat(spec, "know cheap plastic imitation of the Amulet of Yendor\nknow ring of free action\nitem unid bag of holding\n");
        rc = ph_build(g, &obs, spec, err, sizeof err);
    }
    CHECK(rc == 0 && !err[0], "know build: %d %s", rc, err);
    CHECK(has_item("bag of holding"), "a known type shows its name");
    ph_end(g);

    /* exp within the level's range, conduct counters, partly eaten food, the proofing known only when named */
    g = start(&cfg);
    rc = ph_build(g, &obs, "xl 5\nexp 300\nconduct wishes 3\nconduct killer 7\nitem partly eaten food ration\nitem rustproof +1 long sword\nitem +0 dagger\n"
                  "item left=134 partly eaten lichen corpse\nitem let=s sack\nitem in=s left=40 partly eaten apple\n"
                  "item rknown +0 scalpel\nitem known 3 uncursed eggs\n",
                  err, sizeof err);
    CHECK(rc == 0, "exp/conduct build: %s", err);
    {
        static char dump[1 << 16];
        int rk = 0;
        char *s;

        ph_hero_dump(g, dump, sizeof dump);
        for (s = dump; (s = strstr(s, "rknown=1")) != 0; s++)
            rk++;
        CHECK(dump_int(dump, "exp") == 300 && strstr(dump, " wishes 3 ") && strstr(dump, " killer 7 "), "exp and conduct\n%s", dump);
        CHECK(has_item("partly eaten food ration") && rk == 2, "partly eaten food, two items with their proofing known: named, flagged (%d)\n%s", rk, dump);
        s = strstr(dump, "eggs");
        CHECK(s && strstr(s, "known=1") && strstr(s, "known=1") < strstr(s, "dknown="), "known: identified eggs\n%s", dump);
        s = strstr(dump, "partly eaten lichen corpse");
        s = s ? strstr(s, "owt=") : 0;
        CHECK(s && atoi(s + 4) == 13, "left=134 of a lichen corpse's 200: weight 13 of 20 (%s)", s ? s : "no item");
        s = strstr(dump, "partly eaten apple");
        s = s ? strstr(s, "owt=") : 0;
        CHECK(s && atoi(s + 4) == 1, "a partly eaten item in a sack, left=40 of an apple's 50: weight 1 of 2 (%s)", s ? s : "no item");
    }
    ph_end(g);

    /* an item named without a count is one (mksobj stacks some food and ammo); a carried egg never hatches */
    g = start(&cfg);
    rc = ph_build(g, &obs, "turn 3000\nitem let=j egg\nitem let=k egg\nitem let=l egg\nitem let=m slime mold\nitem let=n slime mold\n"
                  "item let=o slime mold\nitem let=p dart\nitem let=q dart\nitem let=r arrow\nitem let=s arrow\nitem 2 slime molds\n",
                  err, sizeof err);
    CHECK(rc == 0, "count build: %s", err);
    obs.action = 's';
    g = ph_step(g, &obs);
    {
        static char dump[1 << 16];
        int eggs = 0, ones = 0, twos = 0;
        char *s;

        ph_hero_dump(g, dump, sizeof dump);
        for (s = dump; (s = strstr(s, "\ninv ")) != 0; s++) {
            char *e = strchr(s + 1, '\n'), *t = strchr(s, '\t');

            if (!e || !t || t > e) continue;
            if (!strncmp(t - 4, " egg", 4)) eggs++;
            if (!strncmp(t - 11, " slime mold", 11) || !strncmp(t - 5, " dart", 5) || !strncmp(t - 6, " arrow", 6)) ones++;
            if (!strncmp(s + 7, "2 ", 2) && !strncmp(t - 12, " slime molds", 12)) twos++;
        }
        CHECK(eggs == 3 && ones == 7 && twos == 1, "3 eggs kept, 7 single items, one pair (%d %d %d)\n%s", eggs, ones, twos, dump);
    }
    ph_end(g);

    /* hunger follows the count without the faint roll (so no deafness); 'fainted' puts the hero mid-faint; the St given
       is the one shown, which Weak lowers by one */
    g = start(&cfg);
    rc = ph_build(g, &obs, "attr St 14\nnutrition -100\n", err, sizeof err);
    {
        static char dump[1 << 16];

        ph_hero_dump(g, dump, sizeof dump);
        CHECK(rc == 0 && dump_int(dump, "hunger") == 4 && !strstr(dump, "\nprop 16 "), "nutrition -100: %s hunger %d\n%s", err, dump_int(dump, "hunger"), dump);
        CHECK(strstr(dump, "attr 0 base 15 max 15 cur 14\n"), "a Weak hero's St 14 shown is base 15\n%s", dump);
        ph_end(g);
        g = start(&cfg);
        rc = ph_build(g, &obs, "nutrition -100 fainted\nstatus deaf 12\n", err, sizeof err);
        ph_hero_dump(g, dump, sizeof dump);
        CHECK(rc == 0 && dump_int(dump, "hunger") == 5 && strstr(dump, "\nprop 16 "), "fainted: %s hunger %d\n%s", err, dump_int(dump, "hunger"), dump);
    }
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

    /* DUNGEON:last is that dungeon's bottom level: one below it does not exist */
    g = start(&cfg);
    rc = ph_build(g, &obs, "level gehennom:last at up\n", err, sizeof err);
    long bottom = bl[PH_BL_DLEVEL];
    CHECK(rc == 0 && bl[PH_BL_DNUM] == 1 && bottom >= 20, "gehennom:last: %d %s dnum %ld dlevel %ld", rc, err, bl[PH_BL_DNUM], bottom);
    ph_end(g);
    g = start(&cfg);
    char below[64];
    snprintf(below, sizeof below, "level gehennom:%ld\n", bottom + 1);
    rc = ph_build(g, &obs, below, err, sizeof err);
    CHECK(rc != 0 && strstr(err, "no such dungeon level"), "gehennom:%ld: %d %s", bottom + 1, rc, err);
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

    /* what no observation shows (ph_hero_dump): a bag's contents with a second bag inside it, skills paid for from the
       slots the levels gave, and for a Wizard the listed spells in place of the two a new one happens to know */
    {
        static const char spec[] =
            "xl 14\n"
            "turn 30000\n"
            "nospells\n"
            "spell magic missile 12000\n"
            "spell identify\n"
            "spellage 5000\n"
            "spell sleep 0\n"
            "skill attack spells expert\n"
            "skill dagger +1\n"
            "skill quarterstaff unskilled\n"
            "item let=B blessed bag of holding\n"
            "item in=B 3 uncursed potions of healing\n"
            "item in=B let=S uncursed sack\n"
            "item in=S unid uncursed ring of levitation\n"
            "item in=S uncursed wand of cancellation (0:5)\n"
            "item in=B blessed scroll of charging\n"
            "level depth 10\n";
        char dump[8192], dump2[8192], rc_path[512];
        ph_config wiz = cfg;
        FILE *f;
        int spells = 0;

        snprintf(rc_path, sizeof rc_path, "%s.wiz", argv[2]);
        if ((f = fopen(rc_path, "w")) != 0) {
            fputs("OPTIONS=name:Agent,role:Wiz,race:elf,gender:female,align:chaotic,!autopickup,nobones,nolegacy,"
                  "disclose:-i -a -v -g -c -o\n", f);
            fclose(f);
        }
        wiz.options_file = rc_path;
        g = start(&wiz);
        rc = ph_build(g, &obs, spec, err, sizeof err);
        CHECK(rc == -1 && strstr(err, "cannot hold"), "a charged wand of cancellation in a sack in a bag of holding: %d %s", rc, err);
        ph_end(g);
        char *bad = strstr(spec, "item in=S uncursed wand"), spec2[sizeof spec];
        size_t cut = strlen("item in=S uncursed wand of cancellation (0:5)\n");
        memcpy(spec2, spec, (size_t) (bad - spec));
        strcpy(spec2 + (bad - spec), bad + cut);
        g = start(&wiz);
        rc = ph_build(g, &obs, spec2, err, sizeof err);
        CHECK(rc == 0, "wizard build: %s", err);
        ph_hero_dump(g, dump, sizeof dump);
        for (char *s = dump; (s = strstr(s, "spell ")) != 0; s++)
            spells += s == dump || s[-1] == '\n';
        CHECK(spells == 3 && strstr(dump, "spell magic missile 7000\n") && strstr(dump, "spell identify 15000\n")
              && strstr(dump, "spell sleep 0\n"), "spells: only the three listed, aged 5,000 turns\n%s", dump);
        /* 13 slots from 13 levels; attack spells basic -> skilled -> expert costs 1 + 2, dagger unskilled -> basic 1, the
           kit quarterstaff's free Basic taken away gives its 1 back */
        CHECK(strstr(dump, "slots 10\n") && strstr(dump, "skill attack spells 4\n") && strstr(dump, "skill dagger 2\n")
              && strstr(dump, "skill quarterstaff 1\n"), "skills and slots\n%s", dump);
        CHECK(has_item("bag of holding containing 3 items"), "the bag's name counts its stacks");
        CHECK(strstr(dump, "in B 3 uncursed potions of healing\t") && strstr(dump, "in B an uncursed sack containing 1 item\t")
              && strstr(dump, "in B a blessed scroll of charging\t") && strstr(dump, "in S an uncursed ") && !strstr(dump, "levitation")
              && strstr(dump, "inv B a blessed bag of holding containing 3 items\t"),
              "bag contents\n%s", dump);
        /* the true fields under each object, and the rest of the hero for checking a tracker */
        CHECK(strstr(dump, "\nobj otyp=") && dump_int(dump, "nutrition") > 0 && dump_int(dump, "xl") == 14
              && strstr(dump, "\nattr 0 base ") && strstr(dump, "\nturn "), "truth lines\n%s", dump);
        size_t wl = 0;
        void *wck = ph_ckpt_save(g, &wl);
        ph_end(g);
        g = start_at_prompt(&wiz);
        if (g && wck) {
            CHECK(ph_ckpt_load(g, wck, wl) == 0, "wizard checkpoint loaded");
            g = ph_refresh(g, &obs);
            ph_hero_dump(g, dump2, sizeof dump2);
            CHECK(!strcmp(dump, dump2), "the same hidden state after a checkpoint load\n%s\n%s", dump, dump2);
        }
        ph_ckpt_free(wck);
        ph_end(g);
        g = start(&wiz);
        rc = ph_build(g, &obs, "item let=B blessed bag of holding\nitem in=B uncursed bag of holding\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "cannot hold"), "a bag of holding in a bag of holding: %d %s", rc, err);
        ph_end(g);
        g = start(&wiz);
        rc = ph_build(g, &obs, "item in=Q uncursed dagger\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "no such container"), "no container Q: %d %s", rc, err);
        ph_end(g);
    }

    /* Luck, alignment record, prayer timeout, the god's anger and genocides, read back with ph_hero_dump. The day's moon
       and Friday the 13th are part of the game's Luck, so luck is checked against a build with luck 0 */
    {
        char dump[8192], dump2[8192], rc_path[512];
        ph_config dwarf = cfg;
        FILE *f;
        int base, pets[2], days[2] = { 0, 0 };

        /* the clock seed sets the moon: luck N gives N on an ordinary day and N + 1 (at most 10) under a full moon */
        for (unsigned long s = 1; s <= 40 && !(days[0] && days[1]); s++) {
            ph_config day = cfg;

            day.seeded_clock = 1, day.clock_seed = s * 2654435761UL;
            g = start(&day);
            rc = ph_build(g, &obs, "luck 0\n", err, sizeof err);
            ph_hero_dump(g, dump, sizeof dump);
            base = dump_int(dump, "luck");
            CHECK(rc == 0 && base >= -1 && base <= 1 && !strstr(dump, "genocided "), "luck 0: %d %s base %d", rc, err, base);
            ph_end(g);
            if (base < 0 || days[base])
                continue;
            days[base] = 1;
            for (int luck = -10; luck <= 10; luck += 5) {
                char spec[64];
                int want = luck + base > 10 ? 10 : luck + base;

                snprintf(spec, sizeof spec, "luck %d\n", luck);
                g = start(&day);
                rc = ph_build(g, &obs, spec, err, sizeof err);
                ph_hero_dump(g, dump, sizeof dump);
                CHECK(rc == 0 && dump_int(dump, "luck") == want, "luck %d on a day worth %d: %d, want %d", luck, base,
                      dump_int(dump, "luck"), want);
                ph_end(g);
            }
        }
        CHECK(days[0] && days[1], "luck on an ordinary day and under a full moon: %d %d", days[0], days[1]);
        g = start(&cfg);
        rc = ph_build(g, &obs, "xl 14\nturn 30000\nalign 37\nprayer 123\nanger 2\ngenocide master mind flayer\ngenocide mind flayer\n"
                               "genocide electric eel\nlycanthropy werewolf\nlevel medusa at up\n", err, sizeof err);
        ph_hero_dump(g, dump, sizeof dump);
        CHECK(rc == 0 && dump_int(dump, "align") == 37 && dump_int(dump, "prayer") == 123 && dump_int(dump, "anger") == 2
              && strstr(dump, "genocided mind flayer\n") && strstr(dump, "genocided master mind flayer\n")
              && strstr(dump, "genocided electric eel\n"), "piety and genocides: %d %s\n%s", rc, err, dump);
        CHECK(strstr(dump, "\nlycn werewolf\n") && strstr(dump, "\nprop 9 intrinsic=") , "lycanthropy with its drain resistance:\n%s", dump);
        size_t pl = 0;
        void *pck = ph_ckpt_save(g, &pl);
        ph_end(g);
        g = start_at_prompt(&cfg);
        if (g && pck) {
            CHECK(ph_ckpt_load(g, pck, pl) == 0, "piety checkpoint loaded");
            g = ph_refresh(g, &obs);
            ph_hero_dump(g, dump2, sizeof dump2);
            CHECK(!strcmp(dump, dump2), "the same piety and genocides after a checkpoint load\n%s\n%s", dump, dump2);
        }
        ph_ckpt_free(pck);
        ph_end(g);
        /* a genocided species dies out on the level the hero stands on: the kept pet, a kitten or a little dog */
        for (int with = 0; with < 2; with++) {
            g = start(&cfg);
            rc = ph_build(g, &obs, with ? "pet keep\ngenocide kitten\ngenocide little dog\n" : "pet keep\n", err, sizeof err);
            CHECK(rc == 0, "pet build: %s", err);
            pets[with] = pets_in_view();
            ph_end(g);
        }
        CHECK(pets[0] == 1 && pets[1] == 0, "pets in view: %d kept, %d with its species genocided", pets[0], pets[1]);
        /* a pet of a given species, christened, in place of the starting pet; made beside the hero, it follows to the level */
        g = start(&cfg);
        rc = ph_build(g, &obs, "pet little dog name=Fido\nlevel depth 3 at up\n", err, sizeof err);
        CHECK(rc == 0, "pet little dog: %s", err);
        ph_hero_dump(g, dump, sizeof dump);
        CHECK(strstr(dump, "\npet little dog tame=10 name=Fido\n") && !strstr(dump, "pet kitten"), "pet dump:\n%s", dump);
        CHECK(dump_int(dump, "depth") == 3 || pets_in_view() == 1, "the pet followed: %d in view", pets_in_view());
        ph_end(g);
        g = start(&cfg);
        rc = ph_build(g, &obs, "pet grue\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "pet grue"), "pet of no species: %d %s", rc, err);
        ph_end(g);
        g = start(&cfg);
        rc = ph_build(g, &obs, "genocide grue\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "genocide grue"), "genocide of no species: %d %s", rc, err);
        ph_end(g);
        g = start(&cfg);
        rc = ph_build(g, &obs, "genocide Medusa\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "genocide Medusa"), "genocide of a unique: %d %s", rc, err);
        ph_end(g);
        snprintf(rc_path, sizeof rc_path, "%s.dwarf", argv[2]);
        if ((f = fopen(rc_path, "w")) != 0) {
            fputs("OPTIONS=name:Agent,role:Val,race:dwarf,gender:female,align:lawful,!autopickup,nobones,nolegacy,"
                  "disclose:-i -a -v -g -c -o\n", f);
            fclose(f);
        }
        dwarf.options_file = rc_path;
        g = start(&dwarf);
        rc = ph_build(g, &obs, "genocide dwarf\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "genocide dwarf"), "genocide of the hero's race: %d %s", rc, err);
        ph_end(g);
        g = start(&dwarf);
        rc = ph_build(g, &obs, "genocide dwarf lord\nanger -1\n", err, sizeof err);
        CHECK(rc == -1 && strstr(err, "anger"), "negative anger: %d %s", rc, err);
        ph_end(g);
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
    /* the kit's knowledge goes with the kit: a Wizard built without `keep` knows only the spec's named types, with it the
       kit's too (u_init.c ini_inv discovers the kit's types; ph_build drops those with the kit, not the role's or race's) */
    {
        ph_config wc = cfg;
        static char wdump[1 << 16];

        wc.options_file = NULL;
        wc.options = "name:Agent,role:Wizard,race:human,gender:male,align:neutral,nobones,!status_updates";
        for (int keep = 0; keep < 2; keep++) {
            ph_game *w = start(&wc);
            int lines = 0, wrc;

            if (!w) {
                CHECK(0, "wizard start");
                break;
            }
            wrc = ph_build(w, &obs, keep ? "keep\nitem let=x potion of water\n" : "item let=x potion of water\n", err, sizeof err);
            CHECK(wrc == 0, "wizard build: %s", err);
            int n = ph_hero_dump(w, wdump, sizeof wdump);
            if (n >= (int) sizeof wdump)
                n = sizeof wdump - 1;
            wdump[n] = 0;
            for (char *p = wdump; (p = strstr(p, "disco ")) != 0; p++)
                if (p == wdump || p[-1] == '\n')
                    lines++;
            CHECK(keep ? lines >= 9 : lines == 1, "wizard %s: %d types known", keep ? "keep" : "clear", lines);
            ph_end(w);
        }
    }

    /* status: timed conditions with the turns left (the dump's prop lines carry the timeout) */
    {
        ph_game *w = start(&cfg);
        static char sdump[1 << 16];

        if (w) {
            int wrc = ph_build(w, &obs, "status blinded 20\nstatus confusion 5\nstatus foodpois 12\n", err, sizeof err);
            CHECK(wrc == 0, "status build: %s", err);
            int n = ph_hero_dump(w, sdump, sizeof sdump);
            if (n >= (int) sizeof sdump)
                n = sizeof sdump - 1;
            sdump[n] = 0;
            CHECK(strstr(sdump, "prop 15 ") && strstr(strstr(sdump, "prop 15 "), "timeout=20") != 0, "blinded 20: %.60s", strstr(sdump, "prop 15 ") ? strstr(sdump, "prop 15 ") : "-");
            CHECK(strstr(sdump, "prop 14 ") && strstr(strstr(sdump, "prop 14 "), "timeout=5") != 0, "confusion 5");
            CHECK(strstr(sdump, "prop 17 ") && strstr(strstr(sdump, "prop 17 "), "timeout=12") != 0, "foodpois 12");
            ph_end(w);
        }
    }

    return fails ? 1 : 0;
}
