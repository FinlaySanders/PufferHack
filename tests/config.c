/* each ph_config field through the public API: the seeds (and ph_get_seed), the options string against the same options in a
   file, var_dir with and without the game logs, the private directory a game without var_dir gets and loses at ph_end, the
   wizard-mode wizkit (its item list), spawn_monsters, underfoot_glyphs, the seeded clock and the version */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "pufferhack.h"

static short glyphs[PH_ROWS * PH_COLS];
static long bl[PH_BLSTATS_SIZE];
static unsigned char msg[PH_MESSAGE_SIZE], strs[PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH];
static int misc[PH_MISC_SIZE];
static ph_obs o;
static const char *dat, *work;
static int fails;

#define CHECK(c, ...) ((c) ? (void) 0 : (void) (fails++, fprintf(stderr, "FAIL: " __VA_ARGS__), fputc('\n', stderr)))

static void base(ph_config *c)
{
    ph_config_default(c);
    c->data_dir = dat;
    c->seeded = 1, c->seed_core = 11, c->seed_disp = 12;
    c->seeded_clock = 1, c->clock_seed = 13;
    c->options = "name:Agent,role:Val,race:human,gender:female,align:neutral,!autopickup,nobones,nolegacy";
}

static ph_game *start(const ph_config *c)
{
    memset(&o, 0, sizeof o);
    o.glyphs = glyphs, o.blstats = bl, o.message = msg, o.inv_strs = strs, o.misc = misc;
    return ph_start(&o, c);
}

static ph_game *keys(ph_game *g, const char *k, int n)
{
    for (int i = 0; i < n && !o.done; i++) {
        o.action = o.misc[2] ? '\r' : o.misc[0] || o.misc[1] ? 27 : k[i % strlen(k)];
        g = ph_step(g, &o);
    }
    return g;
}

static unsigned long long hash(void)
{
    unsigned long long h = 1469598103934665603ULL;
    const unsigned char *p[3] = { (const unsigned char *) glyphs, (const unsigned char *) bl, msg };
    size_t n[3] = { sizeof glyphs, sizeof bl, sizeof msg };
    for (int b = 0; b < 3; b++)
        for (size_t i = 0; i < n[b]; i++)
            h = (h ^ p[b][i]) * 1099511628211ULL;
    return h;
}

/* exactly the keys K, prompts or not */
static ph_game *raw(ph_game *g, const char *k)
{
    for (int i = 0; k[i] && !o.done; i++) {
        o.action = k[i];
        g = ph_step(g, &o);
    }
    return g;
}

/* a game's observation hash after N keys */
static unsigned long long play(const ph_config *c, const char *k, int n)
{
    ph_game *g = start(c);
    if (!g)
        return fails++, fprintf(stderr, "FAIL: ph_start refused a configuration\n"), 0;
    g = keys(g, k, n);
    unsigned long long h = hash();
    ph_end(g);
    return h;
}

static long fsize(const char *dir, const char *name)
{
    char p[4096];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return stat(p, &st) ? -1 : (long) st.st_size;
}

static int entries(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d)
        return -1;
    while ((e = readdir(d)))
        n += strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
    closedir(d);
    return n;
}

static void vardir(const char *dir)
{
    static const char *const files[] = { "record", "logfile", "xlogfile", "perm" };
    char p[4200];
    mkdir(dir, 0700);
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, files[i]);
        fclose(fopen(p, "w"));
    }
    snprintf(p, sizeof p, "%s/save", dir);
    mkdir(p, 0700);
}

/* a game quit at its start, in var_dir DIR, with or without the game logs */
static void quit_in(const char *dir, int skip_logs)
{
    ph_config c;
    base(&c);
    c.var_dir = dir, c.skip_gamelogs = skip_logs;
    ph_game *g = start(&c);
    g = keys(g, "\033", 3);
    g = raw(g, "#quit\ry");
    g = keys(g, "\033", 20);
    CHECK(o.done, "the quit game in %s did not end", dir);
    ph_end(g);
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return fprintf(stderr, "usage: config DATADIR WORKDIR\n"), 2;
    dat = argv[1], work = argv[2];
    const char *walk = "hjklyubnsss";
    ph_config c, d;
    char p[4096];

    /* seeds: equal seeds play equal games, another core seed another one; ph_get_seed answers the configured seeds */
    base(&c);
    unsigned long long h1 = play(&c, walk, 300), h2 = play(&c, walk, 300);
    CHECK(h1 == h2, "two games of equal seeds differ");
    d = c, d.seed_core = 99;
    CHECK(play(&d, walk, 300) != h1, "another core seed played the same game");
    d = c, d.reseed = 1;
    {
        ph_game *g = start(&d);
        unsigned long core = 0, disp = 0, lgen = 0;
        int reseed = 0, use_lgen = 0;
        ph_get_seed(g, &core, &disp, &reseed, &lgen, &use_lgen);
        CHECK(core == 11 && disp == 12 && reseed == 1, "ph_get_seed: core %lu disp %lu reseed %d", core, disp, reseed);
        ph_end(g);
    }

    /* the options string and the same options in a file */
    snprintf(p, sizeof p, "%s/opts", work);
    FILE *f = fopen(p, "w");
    fprintf(f, "OPTIONS=%s\n", c.options);
    fclose(f);
    d = c, d.options = NULL, d.options_file = p;
    CHECK(play(&d, walk, 300) == h1, "the options file played another game than the same options string");
    d = c, d.options = "name:Agent,role:Sam,race:human,gender:male,align:lawful,!autopickup,nobones,nolegacy";
    CHECK(play(&d, walk, 300) != h1, "another role played the same game");

    /* var_dir (prepared as pufferhack.h says: empty record, logfile, xlogfile and perm, and save/): the game's record and logs
       land there, the logs only without skip_gamelogs */
    snprintf(p, sizeof p, "%s/logs", work);
    vardir(p);
    quit_in(p, 0);
    CHECK(fsize(p, "logfile") > 0 && fsize(p, "xlogfile") > 0, "no game logs in var_dir (logfile %ld, xlogfile %ld)",
          fsize(p, "logfile"), fsize(p, "xlogfile"));
    snprintf(p, sizeof p, "%s/nologs", work);
    vardir(p);
    quit_in(p, 1);
    CHECK(fsize(p, "logfile") <= 0 && fsize(p, "xlogfile") <= 0, "game logs written despite skip_gamelogs");

    /* no var_dir: a private directory in this process's run directory while the game runs, gone after ph_end. The run
       directory is chosen once per process (TMPDIR, else /dev/shm, else /tmp), so it is found through ph_vardir_make */
    {
        char run[4096], *slash;
        int before, during;
        ph_game *g;

        CHECK(ph_vardir_make(run, sizeof run), "ph_vardir_make made no directory");
        ph_vardir_remove(run);
        if ((slash = strrchr(run, '/')))
            *slash = 0;
        before = entries(run);
        g = start(&c);
        during = entries(run);
        CHECK(during == before + 1, "the game's private directory: %d entries in the run directory, %d before", during, before);
        ph_end(g);
        CHECK(entries(run) == before, "ph_end left %d entries in the run directory, %d before", entries(run), before);
    }

    /* wizkit (the item list itself): wizard mode starts with its items */
    d = c, d.options = "name:Agent,role:Val,race:human,gender:female,align:neutral,!autopickup,nobones,nolegacy,playmode:debug";
    d.wizkit = "blessed +2 silver saber\n";
    {
        ph_game *g = start(&d);
        g = keys(g, "\033", 3);
        int found = 0;
        for (int i = 0; i < PH_INVENTORY_SIZE; i++)
            found |= strstr((const char *) strs + i * PH_INVENTORY_STR_LENGTH, "silver saber") != NULL;
        CHECK(found, "the wizkit's silver saber is not carried");
        ph_end(g);
    }

    /* spawn_monsters: without the spawn check's draw the game goes another way */
    d = c, d.spawn_monsters = 0;
    CHECK(play(&d, "s", 400) != play(&c, "s", 400), "spawn_monsters 0 played the same game as 1");

    /* underfoot_glyphs: the hero's cell shows the dagger dropped there */
    {
        unsigned long long hu[2];
        for (int u = 0; u < 2; u++) {
            d = c, d.underfoot_glyphs = u;
            ph_game *g = start(&d);
            g = keys(g, "\033", 2);
            g = keys(g, "db", 2);
            hu[u] = hash();
            ph_end(g);
        }
        CHECK(hu[0] != hu[1], "underfoot_glyphs changed nothing");
    }

    /* the seeded clock: the clock seed sets the moon (some seeds give a full moon at the start, some not) */
    {
        int full = 0, other = 0;
        for (unsigned long s = 1; s <= 40 && !(full && other); s++) {
            d = c, d.clock_seed = s * 2654435761UL;
            ph_game *g = start(&d);
            int seen = 0;
            for (int i = 0; i < 6 && !o.done; i++) { /* the welcome, then the moon, behind --More-- */
                seen |= strstr((const char *) msg, "Full moon") != NULL;
                o.action = o.misc[2] ? '\r' : 27;
                g = ph_step(g, &o);
            }
            full += seen, other += !seen;
            ph_end(g);
        }
        CHECK(full && other, "the clock seed never changed the moon (%d full, %d not)", full, other);
    }

    /* version: the game plays the NetHack asked for (the v command names it); another value is refused */
    {
        static const char *const want[2] = { "Version 3.6.6-0 post-release", "Version 3.6.7 - last build" };
        for (int v = 0; v < 2; v++) {
            d = c, d.version = v ? 367 : 366;
            ph_game *g = start(&d);
            g = keys(g, "\033", 3);
            g = raw(g, "v");
            CHECK(strstr((const char *) msg, want[v]) != NULL, "version %d: the v command says \"%s\"", d.version, (char *) msg);
            ph_end(g);
        }
        d = c, d.version = 365;
        CHECK(start(&d) == NULL, "version 365 was not refused");
    }

    if (!fails)
        printf("ok: seeds, options file, var_dir and logs, private directory, wizkit, spawn_monsters, underfoot_glyphs, clock,"
               " version\n");
    return fails != 0;
}
