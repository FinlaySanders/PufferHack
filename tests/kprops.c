/* ph_known_props: intrinsics plus the extrinsics whose source the player can name (an identified worn item or a seen
   artifact); an unidentified ring's or boots' property stays hidden */
#include <stdio.h>
#include <string.h>
#include "pufferhack.h"

static ph_obs obs;
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE];
static int misc[PH_MISC_SIZE];
static int fails;
static const char *data_dir;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* the known-property bits of a lawful Valkyrie built from SPEC */
static int
props(const char *spec)
{
    ph_config cfg;
    ph_game *g;
    char err[256];
    int b = -1;

    ph_config_default(&cfg);
    cfg.data_dir = data_dir, cfg.seeded = 1, cfg.seed_core = 7, cfg.seed_disp = 8;
    cfg.options = "name:Agent-val-hum-law-fem,!autopickup,nobones,nolegacy,!tombstone";
    if (!(g = ph_start(&obs, &cfg)))
        return -1;
    if (ph_build(g, &obs, spec, err, sizeof err)) {
        printf("FAIL build: %s\n", err);
        fails++;
    } else
        b = ph_known_props(g);
    ph_end(g);
    return b;
}

#define BIT(b, i) (((unsigned) (b) >> (i)) & 1)

int
main(int argc, char **argv)
{
    if (argc < 2) return 2;
    data_dir = argv[1];
    obs.blstats = bl, obs.message = msg, obs.misc = misc;
    int b0 = props("xl 1\n");
    CHECK(BIT(b0, 2) && !BIT(b0, 13) && !BIT(b0, 14), "a fresh Valkyrie: cold resistance only of these (%08x)", b0);
    int b = props("xl 1\nintrinsic fire_res\n");
    CHECK(BIT(b, 1), "intrinsic fire resistance (%08x)", b);
    b = props("xl 1\nitem worn uncursed cloak of magic resistance\n");
    CHECK(BIT(b, 13), "an identified cloak of magic resistance (%08x)", b);
    b = props("xl 1\nitem worn unid uncursed cloak of magic resistance\n");
    CHECK(!BIT(b, 13), "an unidentified cloak of magic resistance stays hidden (%08x)", b);
    b = props("xl 1\nitem rring uncursed ring of free action\n");
    CHECK(BIT(b, 14), "an identified ring of free action (%08x)", b);
    b = props("xl 1\nitem rring unid uncursed ring of free action\n");
    CHECK(!BIT(b, 14), "an unidentified ring of free action stays hidden (%08x)", b);
    b = props("xl 1\nitem rring unid uncursed ring of free action\nitem lring uncursed ring of free action\n");
    CHECK(BIT(b, 14), "one identified source is enough (%08x)", b);
    b = props("xl 1\nitem worn blessed amulet of life saving\n");
    CHECK(BIT(b, 29), "an identified amulet of life saving (%08x)", b);
    b = props("xl 1\nitem worn uncursed speed boots\n");
    CHECK(BIT(b, 26) && BIT(b, 7), "identified speed boots: very fast (%08x)", b);
    b = props("xl 1\nitem worn unid uncursed speed boots\n");
    CHECK(BIT(b, 26), "speed boots identify themselves when put on (%08x)", b);
    b = props("xl 1\nitem worn gray dragon scale mail\n");
    CHECK(BIT(b, 13), "gray dragon scale mail: magic resistance (%08x)", b);
    b = props("xl 5\nitem wield the Excalibur\n");
    CHECK(BIT(b, 11), "the wielded Excalibur: drain resistance (%08x)", b);
    printf(fails ? "kprops: %d failures\n" : "ok: known properties (%d failures)\n", fails);
    return fails != 0;
}
