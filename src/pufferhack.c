#include "hack.h"
#include "nle.h"
#include "nlernd.h"
#include "pufferhack.h"

#undef settings /* nle.h's current-game accessor; this file names a game's settings explicitly */

int nle_in_getpos(nle_ctx_t *);
long nle_shop_price(nle_ctx_t *);
int nle_inside_shop(nle_ctx_t *);
int nle_terrain_underfoot(nle_ctx_t *);
int nle_app_token(nle_ctx_t *, int, int);
int nle_container_at(nle_ctx_t *);
int nle_food_underfoot(nle_ctx_t *);
int nle_discoveries(nle_ctx_t *);
int nle_type_known(nle_ctx_t *, int);
int nle_peaceful_at(nle_ctx_t *, int, int);
int nle_lnc_bits(nle_ctx_t *);
void nle_weight(nle_ctx_t *, int *, int *);
int nle_spells(nle_ctx_t *, short *, signed char *, signed char *, int *, int);
int nle_cast_blocked(nle_ctx_t *);
int nle_hero_dump(nle_ctx_t *, char *, int);
int nle_intrinsics(nle_ctx_t *);
int nle_known_props(nle_ctx_t *);
long nle_moves_used(nle_ctx_t *);
void nle_route_info(nle_ctx_t *, int *, int *);
int nle_special_level(nle_ctx_t *);
void nle_identity(nle_ctx_t *, int *, int *, int *, int *);
int nle_path_drain(nle_ctx_t *, short *, int);
int nle_hole_underfoot(nle_ctx_t *);

#define SAME(f) _Static_assert(offsetof(ph_obs, f) == offsetof(nle_obs, f), "ph_obs." #f)
SAME(action); SAME(done); SAME(in_normal_game); SAME(how_done); SAME(glyphs); SAME(chars); SAME(colors); SAME(specials);
SAME(blstats); SAME(message); SAME(prog_state); SAME(internal); SAME(inv_glyphs); SAME(inv_strs); SAME(inv_letters);
SAME(inv_oclasses); SAME(screen_descriptions); SAME(tty_chars); SAME(tty_colors); SAME(tty_cursor); SAME(misc);
SAME(inv_state); SAME(inv_true_glyphs); SAME(partial);
_Static_assert(sizeof(ph_obs) == sizeof(nle_obs), "ph_obs size");
_Static_assert(PH_BLSTATS_SIZE == NLE_BLSTATS_SIZE && PH_INTERNAL_SIZE == NLE_INTERNAL_SIZE
               && PH_INVENTORY_SIZE == NLE_INVENTORY_SIZE && PH_TERM_CO == NLE_TERM_CO && PH_TERM_LI == NLE_TERM_LI
               && PH_ROWS == ROWNO && PH_COLS == COLNO - 1, "sizes");

#define G(g) ((nle_ctx_t *) (g))

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

static void remove_vardir(const char *dir);

/* this process's directory for game directories and options files, TMPDIR (else /dev/shm, else /tmp)/pufferhack-run-<pid>; made
   once, after removing the directories of processes that died, and removed when the process ends */
static char run_dir[512];
static long run_pid;
static pthread_once_t run_once = PTHREAD_ONCE_INIT;

/* when the process ends (or the library is unloaded): its options files and, unless a game's directory is still there, the
   directory itself. A forked child leaves its parent's directory alone */
static void
run_dir_remove(void)
{
    DIR *h;
    struct dirent *e;
    char path[1024];

    if ((long) getpid() != run_pid)
        return;
    if ((h = opendir(run_dir))) {
        while ((e = readdir(h)))
            if (!strncmp(e->d_name, "options-", 8)) {
                snprintf(path, sizeof path, "%s/%s", run_dir, e->d_name);
                unlink(path);
            }
        closedir(h);
    }
    rmdir(run_dir);
}

static void
run_dir_init(void)
{
    const char *base = getenv("TMPDIR");
    DIR *h;
    struct dirent *e;

    if (!base || !*base)
        base = access("/dev/shm", W_OK) == 0 ? "/dev/shm" : "/tmp";
    if ((h = opendir(base))) {
        while ((e = readdir(h))) {
            long pid = 0;
            int n = 0;
            char dead[1024], sub[1300];
            DIR *d;
            struct dirent *f;

            if (sscanf(e->d_name, "pufferhack-run-%ld%n", &pid, &n) != 1 || e->d_name[n] || pid <= 0 || pid == (long) getpid()
                || kill((pid_t) pid, 0) == 0 || errno != ESRCH)
                continue;
            snprintf(dead, sizeof dead, "%s/%s", base, e->d_name);
            if ((d = opendir(dead))) {
                while ((f = readdir(d)))
                    if (strcmp(f->d_name, ".") && strcmp(f->d_name, "..")) {
                        snprintf(sub, sizeof sub, "%s/%s", dead, f->d_name);
                        if (rmdir(sub) != 0) {
                            remove_vardir(sub);
                            unlink(sub);
                        }
                    }
                closedir(d);
            }
            rmdir(dead);
        }
        closedir(h);
    }
    snprintf(run_dir, sizeof run_dir, "%s/pufferhack-run-%ld", base, (long) getpid());
    mkdir(run_dir, 0700);
    run_pid = (long) getpid();
    atexit(run_dir_remove);
}
static const char *
ph_run_dir(void)
{
    pthread_once(&run_once, run_dir_init);
    return run_dir;
}

/* a fresh writable directory as a fresh copy of build/dat has: empty record, logfile, xlogfile and perm, and save/ */
static int
make_vardir(char *dir, size_t cap)
{
    static const char *const files[] = { "record", "logfile", "xlogfile", "perm" };
    char path[4200];

    if (snprintf(dir, cap, "%s/game-XXXXXX", ph_run_dir()) >= (int) cap || !mkdtemp(dir))
        return 0;
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        FILE *f;

        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (!(f = fopen(path, "w")))
            return 0;
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/save", dir);
    return mkdir(path, 0700) == 0;
}

/* the directory make_vardir made: its files and save/'s files (bones, saves), then the two directories */
static void
remove_vardir(const char *dir)
{
    char sub[4200], path[4300];

    for (int pass = 0; pass < 2; pass++) {
        const char *d = pass ? dir : (snprintf(sub, sizeof sub, "%s/save", dir), sub);
        DIR *h = opendir(d);
        struct dirent *e;

        if (!h)
            continue;
        while ((e = readdir(h)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
                snprintf(path, sizeof path, "%s/%s", d, e->d_name);
                unlink(path);
            }
        closedir(h);
        rmdir(d);
    }
}

int ph_vardir_make(char *dir, size_t cap) { return make_vardir(dir, cap); }
void ph_vardir_remove(const char *dir) { if (dir && *dir) remove_vardir(dir); }

/* OPTIONS=<options> in run_dir/options-<FNV-1a of the text>, written once (a temporary file renamed into place, so games starting
   on other threads read it whole); the path lives as long as the process */
const char *
ph_options_file(const char *options)
{
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static struct { unsigned h; char *path; } *known;
    static int nknown, cap;
    unsigned hash = 2166136261u;
    const char *path = 0;

    for (const char *p = options; *p; p++)
        hash = (hash ^ (unsigned char) *p) * 16777619u;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nknown && !path; i++)
        if (known[i].h == hash)
            path = known[i].path;
    if (!path) {
        char file[600], tmp[700];
        FILE *f;

        snprintf(file, sizeof file, "%s/options-%08x", ph_run_dir(), hash);
        snprintf(tmp, sizeof tmp, "%s.tmp", file);
        if ((f = fopen(tmp, "w"))) {
            fprintf(f, "OPTIONS=%s\n", options);
            fclose(f);
            if (rename(tmp, file) == 0) {
                if (nknown == cap)
                    known = realloc(known, (size_t) (cap = cap ? 2 * cap : 64) * sizeof *known);
                known[nknown].h = hash;
                path = known[nknown++].path = strdup(file);
            }
        }
    }
    pthread_mutex_unlock(&mu);
    return path;
}

#ifndef PH_DATA_DIR
#define PH_DATA_DIR "build/dat"
#endif

void
ph_config_default(ph_config *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->data_dir = PH_DATA_DIR;
    cfg->options = "name:Agent-mon-hum-neu-mal,autopickup,color,disclose:+i +a +v +g +c +o,mention_walls,nobones,"
                   "nocmdassist,nolegacy,nosparkle,pickup_burden:unencumbered,pickup_types:$?!/,runmode:teleport,showexp,"
                   "showscore,time";
    cfg->spawn_monsters = 1;
}

static int
copy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);

    if (n >= cap)
        return 0;
    memcpy(dst, src, n + 1);
    return 1;
}

ph_game *
ph_start(ph_obs *obs, const ph_config *cfg)
{
    nle_settings *s = (nle_settings *) calloc(1, sizeof *s);
    nle_ctx_t *g = 0;
    char nhdat[4200];

    if (!s)
        return 0;
    if ((cfg->version == 0 || cfg->version == 366 || cfg->version == 367) && cfg->data_dir
        && snprintf(nhdat, sizeof nhdat, "%s/nhdat", cfg->data_dir) < (int) sizeof nhdat && access(nhdat, R_OK) == 0
        && copy(s->hackdir, sizeof s->hackdir, cfg->data_dir)
        && (!cfg->wizkit || copy(s->wizkit, sizeof s->wizkit, cfg->wizkit))
        && (cfg->var_dir ? copy(s->vardir, sizeof s->vardir, cfg->var_dir)
                         : (s->vardir_owned = make_vardir(s->vardir, sizeof s->vardir)))
        && (cfg->options_file ? snprintf(s->options, sizeof s->options, "@%s", cfg->options_file) < (int) sizeof s->options
                              : !cfg->options || copy(s->options, sizeof s->options, cfg->options))) {
        s->initial_seeds.seeds[0] = cfg->seed_core;
        s->initial_seeds.seeds[1] = cfg->seed_disp;
        s->initial_seeds.reseed = cfg->reseed != 0;
        s->initial_seeds.use_init_seeds = cfg->seeded != 0;
        s->fix_moon_phase = cfg->seeded_clock != 0;
        s->time_seed = cfg->clock_seed;
        s->time_seed_is_set = cfg->seeded_clock != 0;
        s->spawn_monsters = cfg->spawn_monsters;
        s->underfoot_glyphs = cfg->underfoot_glyphs;
        s->true_glyphs = cfg->true_glyphs != 0;
        s->skip_gamelogs = cfg->skip_gamelogs != 0;
        s->version = cfg->version == 367 ? 367 : 0;
        g = nle_start((nle_obs *) obs, NULL, s);
    }
    if (!g && s->vardir_owned)
        remove_vardir(s->vardir);
    free(s);
    return (ph_game *) g;
}

ph_game *ph_step(ph_game *game, ph_obs *obs) { return (ph_game *) nle_step(G(game), (nle_obs *) obs); }
ph_game *ph_refresh(ph_game *game, ph_obs *obs) { return (ph_game *) nle_obs_refresh(G(game), (nle_obs *) obs); }
void
ph_end(ph_game *game)
{
    char dir[sizeof G(game)->settings.vardir];
    int owned = G(game)->settings.vardir_owned;

    memcpy(dir, G(game)->settings.vardir, sizeof dir);
    nle_end(G(game));
    if (owned)
        remove_vardir(dir);
}
int ph_in_getpos(ph_game *game) { return nle_in_getpos(G(game)); }
int ph_build(ph_game *game, ph_obs *obs, const char *spec, char *err, size_t errlen)
{
    return nle_build(G(game), (nle_obs *) obs, spec, err, errlen);
}

void ph_set_seed(ph_game *game, unsigned long core, unsigned long disp, int reseed, unsigned long lgen)
{
    nle_set_seed(G(game), core, disp, reseed ? TRUE : FALSE, lgen);
}

void ph_get_seed(ph_game *game, unsigned long *core, unsigned long *disp, int *reseed, unsigned long *lgen, int *use_lgen)
{
    boolean r = FALSE;
    bool lg = false;
    nle_get_seed(G(game), core, disp, &r, lgen, &lg);
    if (reseed) *reseed = r;
    if (use_lgen) *use_lgen = lg;
}

void *ph_ckpt_save(ph_game *game, size_t *len) { return nle_ckpt_save(G(game), len); }
size_t ph_ckpt_save_into(ph_game *game, void **buf, size_t *cap) { return nle_ckpt_save_into(G(game), buf, cap); }
int ph_ckpt_load(ph_game *game, const void *buf, size_t len) { return nle_ckpt_load(G(game), buf, len); }
void ph_ckpt_free(void *buf) { nle_ckpt_free(buf); }
int ph_ckpt_diff(const void *a, size_t alen, const void *b, size_t blen) { return nle_ckpt_diff(a, alen, b, blen); }

long ph_shop_price(ph_game *game) { return nle_shop_price(G(game)); }
int ph_inside_shop(ph_game *game) { return nle_inside_shop(G(game)); }
int ph_terrain_underfoot(ph_game *game) { return nle_terrain_underfoot(G(game)); }
int ph_app_token(ph_game *game, int x, int y) { return nle_app_token(G(game), x, y); }
int ph_container_at(ph_game *game) { return nle_container_at(G(game)); }
int ph_food_underfoot(ph_game *game) { return nle_food_underfoot(G(game)); }
int ph_discoveries(ph_game *game) { return nle_discoveries(G(game)); }
int ph_type_known(ph_game *game, int otyp) { return nle_type_known(G(game), otyp); }
int ph_peaceful_at(ph_game *game, int x, int y) { return nle_peaceful_at(G(game), x, y); }
int ph_lnc_bits(ph_game *game) { return nle_lnc_bits(G(game)); }
void ph_weight(ph_game *game, int *carried, int *capacity) { nle_weight(G(game), carried, capacity); }
int ph_spells(ph_game *game, short *ids, signed char *levels, signed char *fails, int *known, int cap)
{
    return nle_spells(G(game), ids, levels, fails, known, cap);
}
int ph_hero_dump(ph_game *game, char *buf, int cap) { return nle_hero_dump(G(game), buf, cap); }
int ph_cast_blocked(ph_game *game) { return nle_cast_blocked(G(game)); }
int ph_intrinsics(ph_game *game) { return nle_intrinsics(G(game)); }
int ph_known_props(ph_game *game) { return nle_known_props(G(game)); }
long ph_moves_used(ph_game *game) { return nle_moves_used(G(game)); }
void ph_route_info(ph_game *game, int *mines_fork, int *minetown) { nle_route_info(G(game), mines_fork, minetown); }
int ph_special_level(ph_game *game) { return nle_special_level(G(game)); }
void ph_identity(ph_game *game, int *role, int *race, int *gender, int *alignment)
{
    nle_identity(G(game), role, race, gender, alignment);
}
int ph_path_drain(ph_game *game, short *out, int cap) { return nle_path_drain(G(game), out, cap); }
int ph_hole_underfoot(ph_game *game) { return nle_hole_underfoot(G(game)); }

int nle_mon_haz(nle_ctx_t *, int);
void
ph_mon_info(int species, int *difficulty, int *speed, int *hazards)
{
    int ok = species >= 0 && species < NUMMONS;

    if (difficulty) *difficulty = ok ? mons[species].difficulty : 0;
    if (speed) *speed = ok ? mons[species].mmove : 0;
    if (hazards) *hazards = ok ? nle_mon_haz(0, species) : 0;
}
int
ph_obj_armor_category(int otyp)
{
    return otyp >= 0 && otyp < NUM_OBJECTS && object_defaults[otyp].oc_class == ARMOR_CLASS ? object_defaults[otyp].oc_armcat : -1;
}
