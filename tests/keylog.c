/* ph_keylog.h: games played as the trainer plays them (its options, its bindings, partial fills with a full refresh after the
   start and every step), NetHack 3.6.6 or with VERSION 367 3.6.7, each logged into OUTDIR; every log must read back as the
   verifier reads it (same seeds, bindings, options, record, version and keys). verify/run.sh pass build LIST --partial
   --probes --bind-all --status-ref then certifies them against stock (LIST: the logs, one per line). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ph_keylog.h"
#include "keys.h"

nle_ctx_t *nle_start(nle_obs *, FILE *, nle_settings *); /* as the trainer declares them */
nle_ctx_t *nle_step(nle_ctx_t *, nle_obs *);
nle_ctx_t *nle_obs_refresh(nle_ctx_t *, nle_obs *);
void nle_end(nle_ctx_t *);

#define OPTS "OPTIONS=name:Agent,role:random,race:random,gender:random,align:random,autopickup,color,disclose:-i -a -v -g -c -o," \
             "!tombstone,mention_walls,nobones,nocmdassist,nolegacy,nosparkle,pickup_burden:unencumbered,pickup_types:$?!/," \
             "runmode:teleport,showexp,showscore,time,!status_updates\n"

static short glyphs[21 * 79], inv_glyphs[NLE_INVENTORY_SIZE], inv_true[NLE_INVENTORY_SIZE];
static long blstats[NLE_BLSTATS_SIZE];
static unsigned char message[NLE_MESSAGE_SIZE], inv_letters[NLE_INVENTORY_SIZE], inv_oclasses[NLE_INVENTORY_SIZE];
static int internal[NLE_INTERNAL_SIZE], misc[NLE_MISC_SIZE];
static signed char inv_state[NLE_INVENTORY_SIZE * NLE_INV_STATE_FIELDS];
static int fails;

#define CHECK(c, ...) ((c) ? (void) 0 : (void) (fails++, fprintf(stderr, "FAIL: " __VA_ARGS__), fputc('\n', stderr)))

static void touch(const char *dir, const char *name)
{
    char p[4200];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "a");
    if (f)
        fclose(f);
}

static unsigned long rng = 88172645463325252UL;
static unsigned long next(void)
{
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return rng;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return fprintf(stderr, "usage: keylog DATADIR OUTDIR [GAMES] [KEYS] [VERSION]\n"), 2;
    const char *dat = argv[1], *out = argv[2];
    int games = argc > 3 ? atoi(argv[3]) : 4, maxkeys = argc > 4 ? atoi(argv[4]) : 600, version = argc > 5 ? atoi(argv[5]) : 0;
    static nle_settings s;
    static keylog_t k;
    char p[4400], var[4200];
    mkdir(out, 0755);
    snprintf(var, sizeof var, "%s/var", out);
    mkdir(var, 0755);
    snprintf(p, sizeof p, "%s/save", var);
    mkdir(p, 0755);
    touch(var, "record"), touch(var, "logfile"), touch(var, "xlogfile"), touch(var, "perm");
    snprintf(p, sizeof p, "%s/nhrc", out);
    FILE *rc = fopen(p, "w");
    fputs(OPTS, rc);
    fclose(rc);
    const char *cmds = "hjklyubnhjklyubnhjklyubnsss,.<>:FeqrwWtTPRaiz";

    for (int g = 0; g < games; g++) {
        nle_obs o;
        memset(&o, 0, sizeof o);
        o.glyphs = glyphs, o.blstats = blstats, o.message = message, o.internal = internal, o.inv_glyphs = inv_glyphs;
        o.inv_letters = inv_letters, o.inv_oclasses = inv_oclasses, o.misc = misc, o.inv_state = inv_state;
        o.inv_true_glyphs = inv_true, o.partial = 1;
        memset(&s, 0, sizeof s);
        snprintf(s.hackdir, sizeof s.hackdir, "%s", dat);
        snprintf(s.vardir, sizeof s.vardir, "%s", var);
        snprintf(s.options, sizeof s.options, "@%s/nhrc", out);
        unsigned long seed = 0x5eed0000UL + (unsigned long) g * 7919;
        s.initial_seeds.seeds[0] = seed, s.initial_seeds.seeds[1] = seed ^ 0x9E3779B97F4A7C15UL;
        s.initial_seeds.use_init_seeds = 1;
        s.time_seed = seed, s.time_seed_is_set = 1, s.fix_moon_phase = 1; /* nethack_init_settings: */
        s.spawn_monsters = 1, s.underfoot_glyphs = 1, s.skip_gamelogs = 1;
        s.version = version;

        char log[4200];
        snprintf(log, sizeof log, "%s/g%03d.keys", out, g);
        FILE *f = ph_keylog_open(log, &s, &o);
        CHECK(f, "cannot write %s", log);
        if (!f)
            break;
        nle_ctx_t *c = nle_start(&o, NULL, &s);
        c = nle_obs_refresh(c, &o);
        int n = 0;
        for (; n < maxkeys && !o.done; n++) {
            int key = misc[2] ? "\r\033"[next() % 2] : misc[1] ? 27 : misc[0] ? "yn\033"[next() % 3] : cmds[next() % strlen(cmds)];
            ph_keylog_key(f, key);
            o.action = key;
            c = nle_step(c, &o);
            c = nle_obs_refresh(c, &o);
        }
        nle_end(c);
        ph_keylog_close(f);

        CHECK(keylog_read(log, &k) == 0, "%s does not read back", log);
        CHECK(k.seed[0] == seed && k.seed[1] == (seed ^ 0x9E3779B97F4A7C15UL) && k.use_init == 1 && k.time_seed == seed
                  && k.time_set == 1 && k.fix_moon == 1 && k.spawn == 1 && k.underfoot == 1,
              "%s: seeds and settings", log);
        CHECK(!strcmp(k.bind, "1000110110110000111"), "%s: bindings %s", log, k.bind);
        CHECK(!strcmp(k.options, "@rc") && !strcmp(k.rc, OPTS), "%s: options", log);
        CHECK(k.has_q && k.nkeys == n, "%s: record %d, %d keys of %d", log, k.has_q, k.nkeys, n);
        CHECK(k.version == (version == 367 ? 367 : 0), "%s: version %d", log, k.version);
    }
    if (!fails)
        printf("ok: %d games of NetHack %s logged and read back\n", games, version == 367 ? "3.6.7" : "3.6.6");
    return fails != 0;
}
