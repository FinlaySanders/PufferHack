/* a wish identifies the type the player named and got (DEVIATIONS X-wishknown); a type the player did not name stays
   unidentified (a random or appearance wish, the Amulet of Yendor turned into a fake) */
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
static const char *data_dir;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void key(int k) { obs.action = k; g = ph_step(g, &obs); }

/* --More-- RET, y/n n, the text prompt TEXT */
static void
ride(const char *text)
{
    for (int i = 0; i < 60 && !obs.done; i++) {
        if (misc[2]) key('\r');
        else if (misc[0]) key('n');
        else if (misc[1] && *text) key((unsigned char) *text++);
        else if (misc[1]) key('\r');
        else break;
    }
}

/* the inventory line of the last item of CLASS */
static const char *
last_of(int cls)
{
    const char *s = "";
    for (int i = 0; i < PH_INVENTORY_SIZE && lets[i]; i++)
        if (classes[i] == cls)
            s = (char *) strs + i * PH_INVENTORY_STR_LENGTH;
    return s;
}

static void
wish(const char *text, int cls, const char *want, const char *never)
{
    ph_config cfg;
    char err[256], line[PH_INVENTORY_STR_LENGTH + 1];

    ph_config_default(&cfg);
    cfg.data_dir = data_dir, cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return;
    if (ph_build(g, &obs, "xl 14\nitem uncursed wand of wishing (0:3)\n", err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
        return;
    }
    char t[128];
    snprintf(t, sizeof t, "%s\r", text);
    key('z'), key(lets[0]), ride(t);
    snprintf(line, sizeof line, "%s", last_of(cls));
    CHECK(*line, "'%s': nothing of class %d in the pack (message '%s')", text, cls, msg);
    CHECK(!want || strstr(line, want), "'%s': got '%s', wanted '%s'", text, line, want);
    CHECK(!never || !strstr(line, never), "'%s': got '%s', must not show '%s'", text, line, never);
    ph_end(g);
}

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    data_dir = argv[1];
    obs.blstats = bl, obs.message = msg, obs.misc = misc, obs.inv_strs = strs, obs.inv_letters = lets, obs.inv_oclasses = classes, obs.inv_state = ist;
    /* the named type is known (class numbers: ring 4, amulet 5, potion 8, wand 11) */
    wish("blessed amulet of life saving", 5, "amulet of life saving", 0);
    wish("2 blessed potions of full healing", 8, "potions of full healing", 0);
    wish("ring of levitation", 4, "ring of levitation", 0);
    wish("wand of digging", 11, "wand of digging", 0);
    /* types the player did not name stay unknown */
    wish("ring", 4, 0, "ring of");
    wish("ruby ring", 4, "ruby ring", "ring of");
    wish("Amulet of Yendor", 5, 0, "cheap plastic");
    printf(fails ? "wishid: %d failures\n" : "ok: wish identification (%d failures)\n", fails);
    return fails != 0;
}
