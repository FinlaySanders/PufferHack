/* engrave-test deduction (DEVIATIONS X-engraveid): a message only one wand type gives identifies it; a shared message names
   the type with its candidates and identifies it once the other candidates are known */
#include <stdio.h>
#include <string.h>
#include "pufferhack.h"
int nle_app_index(int otyp); /* engine internal, exported for this test */

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static unsigned char lets[PH_INVENTORY_SIZE], classes[PH_INVENTORY_SIZE];
static signed char ist[PH_INVENTORY_SIZE * PH_INV_STATE_FIELDS];
static int misc[PH_MISC_SIZE];
static int fails;
static ph_game *g;
static const char *data_dir;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void key(int k) { obs.action = k; g = ph_step(g, &obs); }

/* answer what follows: --More-- RET, "add to the current engraving?" n, the text prompt TEXT */
static void
ride(const char *text)
{
    for (int i = 0; i < 40 && !obs.done; i++) {
        if (misc[2]) key('\r');
        else if (misc[0] && strstr((char *) msg, "add to the current")) key('n');
        else if (misc[1] && *text) key((unsigned char) *text++);
        else if (misc[1]) key('\r');
        else break;
    }
}

/* inventory state byte 7 (the engrave-test tag) of the item with LETTER */
static int
tag_of(int letter)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (lets[i] == letter)
            return ist[i * PH_INV_STATE_FIELDS + 7];
    return -1;
}

static const char *
inv_of(int letter)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (lets[i] == letter)
            return (char *) strs + i * PH_INVENTORY_STR_LENGTH;
    return "";
}

/* the letter of the n-th wand in inventory */
static int
wand(int n)
{
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (classes[i] == 11 && n-- == 0)
            return lets[i];
    return 0;
}

/* a hero off the up stairs with SPEC's items (a, b, ... in order); 0 when the build fails */
static int
hero(const char *spec)
{
    ph_config cfg;
    char err[256];

    ph_config_default(&cfg);
    cfg.data_dir = data_dir, cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8, cfg.underfoot_glyphs = 1, cfg.true_glyphs = 1;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return 0;
    if (ph_build(g, &obs, spec, err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
        return 0;
    }
    long x = bl[PH_BL_X], y = bl[PH_BL_Y];
    for (const char *d = "lhjkyubn"; *d && bl[PH_BL_X] == x && bl[PH_BL_Y] == y; d++)
        key(*d), ride("");
    return 1;
}

static void
engrave(int stylus)
{
    key('E');
    key(stylus);
    ride("Elbereth\r");
}

static void
expect(const char *type, const char *extra, int dust, const char *want)
{
    char spec[512];

    snprintf(spec, sizeof spec, "xl 14\nitem unid uncursed wand of %s (0:5)\n%s", type, extra);
    if (!hero(spec))
        return;
    CHECK(!strstr(inv_of(wand(0)), "wand of "), "%s: identified before the test: '%s'", type, inv_of(wand(0)));
    if (dust)
        engrave('-');
    engrave(wand(0));
    const char *s = inv_of(wand(0));
    CHECK(strstr(s, want) != 0, "%s%s: inventory '%s', wanted '%s' (last message '%s')", type, dust ? "" : " (blank square)", s, want, msg);
    int t = tag_of(wand(0)), wt = strstr(s, "called sleep or death") ? 1 : strstr(s, "or make invisible") ? 2 : strstr(s, "or cold") ? 3 : 0;
    CHECK(t == wt, "%s: inventory tag byte %d, wanted %d ('%s')", type, t, wt, s);
    ph_end(g);
}

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    data_dir = argv[1];
    obs.blstats = bl, obs.message = msg, obs.misc = misc, obs.inv_strs = strs, obs.inv_letters = lets, obs.inv_oclasses = classes, obs.inv_state = ist;
    /* one type per message */
    expect("striking", "", 1, "wand of striking");
    expect("slow monster", "", 1, "wand of slow monster");
    expect("speed monster", "", 1, "wand of speed monster");
    expect("magic missile", "", 1, "wand of magic missile");
    expect("cold", "", 1, "wand of cold");
    expect("polymorph", "", 1, "wand of polymorph");
    /* a shared message names the type with its candidates */
    expect("sleep", "", 1, "called sleep or death");
    expect("death", "", 1, "called sleep or death");
    expect("teleportation", "", 1, "called teleportation, cancellation or make invisible");
    expect("make invisible", "", 1, "called teleportation, cancellation or make invisible");
    /* ... and identifies it when the other candidates are known */
    expect("sleep", "know wand of death\n", 1, "wand of sleep");
    expect("cancellation", "know wand of teleportation\nknow wand of make invisible\n", 1, "wand of cancellation");
    /* no message proves nothing: these stay plain wands */
    expect("teleportation", "", 0, "wand");
    CHECK(!strstr(inv_of(wand(0)), "called"), "blank-square teleportation got a name");
    expect("opening", "", 1, "wand");
    /* a type tagged earlier is identified when its last other candidate becomes known later */
    if (hero("xl 14\nitem unid uncursed wand of sleep (0:5)\nitem unid uncursed wand of death (0:5)\nintrinsic sleep_res\n")) {
        engrave('-');
        int a = wand(0), b = wand(1);
        engrave(a);
        engrave(b);
        CHECK(strstr(inv_of(a), "called sleep or death") && strstr(inv_of(b), "called sleep or death"),
              "both tagged: a '%s', b '%s'", inv_of(a), inv_of(b));
        key('z'), key(a), key('.'), ride(""); /* sleep at yourself, resisted: the sleep ray is seen and identified */
        CHECK(strstr(inv_of(a), "wand of sleep") && strstr(inv_of(b), "wand of death"),
              "after the self-zap: a '%s', b '%s' (message '%s')", inv_of(a), inv_of(b), msg);
        ph_end(g);
    }
    /* the model's token for an object on the map: an unidentified wand underfoot is 5977 + its appearance index, an
       identified one its true glyph (wand of striking, otyp 389) */
    if (hero("xl 14\nitem unid uncursed wand of striking (0:5)\n")) {
        int w = wand(0);
        key('d'), key(w), ride("");
        int t = ph_app_token(g, (int) bl[PH_BL_X] + 1, (int) bl[PH_BL_Y]);
        CHECK(t >= 5977 && t < 5977 + 189, "unidentified wand underfoot: token %d", t);
        key(','), ride(""); /* pick it up (a single object: no menu) */
        for (int i = 0; i < 4 && misc[2]; i++) key('\r');
        w = wand(0);
        engrave('-');
        engrave(w);
        key('d'), key(w), ride("");
        t = ph_app_token(g, (int) bl[PH_BL_X] + 1, (int) bl[PH_BL_Y]);
        CHECK(t == 1906 + 389, "identified wand of striking underfoot: token %d ('%s')", t, inv_of(w));
        CHECK(ph_app_token(g, 0, 0) == -1, "off-map token");
        /* nle_app_index's constant groups match the engine's obj_shuffle_range (189 slots) */
        CHECK(nle_app_index(77) == -1 && nle_app_index(78) == 0 && nle_app_index(409) == 188 && nle_app_index(410) == -1
              && nle_app_index(297) == -1 && nle_app_index(339) == -1 && nle_app_index(187) == -1,
              "app index ends: %d %d %d %d", nle_app_index(78), nle_app_index(409), nle_app_index(297), nle_app_index(187));
        ph_end(g);
    }
    printf(fails ? "engrid: %d failures\n" : "ok: engrave-test deduction (%d failures)\n", fails);
    return fails != 0;
}
