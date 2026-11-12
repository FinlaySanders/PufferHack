/* phbench: engine throughput on recorded games, as a vector env steps them.
 *
 *   phbench LIST --lib DIR [--games-per-core G] [--cpus 0,2,4] [--passes P] [--trainer] [--sample FILE] [--version 366|367]
 *
 * LIST has one game per line: key log, first timed key, end key. Each worker is pinned to one CPU and holds G games; it steps
 * them round-robin, one key per game in turn. Keys before a game's window replay untimed (the young workload starts at key 0,
 * the mature one at key 8,000 of champion games), and a game that ends or leaves its window is replaced by the worker's next
 * game. Only window keys are timed. The library is loaded from DIR (dlopen), so one binary times any two builds (bench/ab.sh).
 * Prints keys/s and turns/s over all workers and the slowest and fastest worker.
 *
 * --trainer fills as PufferLib's env does: partial fills on every key, and one full fill (ph_refresh) whenever the game is
 * back at its command prompt (no menu, text or yes/no prompt and no --More--), which is where an agent's step ends.
 * --sample FILE samples the program counter every 200 us of CPU time (SIGPROF) and writes the samples inside the library as
 * offsets, one per line, for bench/attribute.py.
 * --version 367 plays every game as NetHack 3.6.7 (default: each log's own, 3.6.6 without a V line). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <time.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#include <link.h>
#include "pufferhack.h"
#include "../verify/src/keylog.h"

static void (*p_default)(ph_config *);
static ph_game *(*p_start)(ph_obs *, const ph_config *);
static ph_game *(*p_step)(ph_game *, ph_obs *);
static ph_game *(*p_refresh)(ph_game *, ph_obs *);
static int trainer, version;
static unsigned long lib_lo, lib_hi;
static unsigned long *samples;
static volatile long nsamples, sample_cap;
static void on_prof(int sig, siginfo_t *si, void *uc)
{
    (void) sig, (void) si;
    unsigned long pc = (unsigned long) ((ucontext_t *) uc)->uc_mcontext.gregs[REG_RIP];
    long i = __atomic_fetch_add(&nsamples, 1, __ATOMIC_RELAXED);
    if (i < sample_cap)
        samples[i] = pc >= lib_lo && pc < lib_hi ? pc - lib_lo : 0;
}
static int find_lib(struct dl_phdr_info *in, size_t sz, void *data)
{
    (void) sz, (void) data;
    if (!strstr(in->dlpi_name, "libpufferhack"))
        return 0;
    lib_lo = in->dlpi_addr;
    for (int i = 0; i < in->dlpi_phnum; i++)
        if (in->dlpi_phdr[i].p_type == PT_LOAD && in->dlpi_addr + in->dlpi_phdr[i].p_vaddr + in->dlpi_phdr[i].p_memsz > lib_hi)
            lib_hi = in->dlpi_addr + in->dlpi_phdr[i].p_vaddr + in->dlpi_phdr[i].p_memsz;
    return 1;
}
static void (*p_end)(ph_game *);
static void (*p_window)(int); /* the phase-timing build: count only window keys */

typedef struct { char *path; int start, end; } entry_t;
static entry_t *list;
static int nlist, gpc = 37, passes = 1, ncpu, cpus[256];
static const char *dat;
static long n_start, n_fail, n_empty; /* games started, ph_start refusals, games with no window keys */

typedef struct {
    keylog_t k;
    ph_game *g;
    ph_obs o;
    int at, end, live;
    long turn0;
    void *bufs[19];
    char rc[4200];
} slot_t;
typedef struct { int w; long keys, turns; double sec; pthread_t th; } worker_t;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void *buf(slot_t *s, int i, int on, size_t n)
{
    if (!s->bufs[i])
        s->bufs[i] = calloc(1, n);
    return on ? s->bufs[i] : NULL;
}

/* start entry E in slot S and replay its untimed prefix; 0 when the game has no window keys left */
static int slot_start(slot_t *s, const entry_t *e, int w)
{
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; /* keylog_read parses in a static buffer */
    pthread_mutex_lock(&mu);
    int bad = keylog_read(e->path, &s->k) != 0;
    pthread_mutex_unlock(&mu);
    if (bad)
        return 0;
    ph_config c;
    p_default(&c);
    c.data_dir = dat;
    c.skip_gamelogs = 1;
    if (s->k.options[0] == '@') {
        snprintf(s->rc, sizeof s->rc, "/dev/shm/phbench_%d_%d.rc", (int) getpid(), w);
        FILE *f = fopen(s->rc, "w");
        fputs(s->k.rc, f);
        fclose(f);
        c.options_file = s->rc;
    } else
        c.options = s->k.options;
    c.seeded = s->k.use_init;
    c.seed_core = s->k.seed[0], c.seed_disp = s->k.seed[1], c.reseed = s->k.reseed;
    c.seeded_clock = s->k.time_set, c.clock_seed = s->k.time_seed;
    c.spawn_monsters = s->k.spawn, c.underfoot_glyphs = s->k.underfoot;
    c.true_glyphs = strcmp(s->k.trueg, "-") != 0;
    c.version = version ? version : s->k.version;
    const char *b = s->k.bind;
#define ON(i) (b[i] == '1')
    memset(&s->o, 0, sizeof s->o);
    s->o.glyphs = buf(s, 0, ON(0), PH_ROWS * PH_COLS * sizeof(short));
    s->o.chars = buf(s, 1, ON(1), PH_ROWS * PH_COLS);
    s->o.colors = buf(s, 2, ON(2), PH_ROWS * PH_COLS);
    s->o.specials = buf(s, 3, ON(3), PH_ROWS * PH_COLS);
    s->o.blstats = buf(s, 4, 1, PH_BLSTATS_SIZE * sizeof(long)); /* turns/s reads the turn */
    s->o.message = buf(s, 5, ON(5), PH_MESSAGE_SIZE);
    s->o.prog_state = buf(s, 6, ON(6), PH_PROGRAM_STATE_SIZE * sizeof(int));
    s->o.internal = buf(s, 7, ON(7), PH_INTERNAL_SIZE * sizeof(int));
    s->o.inv_glyphs = buf(s, 8, ON(8), PH_INVENTORY_SIZE * sizeof(short));
    s->o.inv_strs = buf(s, 9, ON(9), PH_INVENTORY_SIZE * PH_INVENTORY_STR_LENGTH);
    s->o.inv_letters = buf(s, 10, ON(10), PH_INVENTORY_SIZE);
    s->o.inv_oclasses = buf(s, 11, ON(11), PH_INVENTORY_SIZE);
    s->o.screen_descriptions = buf(s, 12, ON(12), PH_ROWS * PH_COLS * PH_SCREEN_DESCRIPTION_LENGTH);
    s->o.tty_chars = buf(s, 13, ON(13), PH_TERM_LI * PH_TERM_CO);
    s->o.tty_colors = buf(s, 14, ON(14), PH_TERM_LI * PH_TERM_CO);
    s->o.tty_cursor = buf(s, 15, ON(15), 2);
    s->o.misc = buf(s, 16, ON(16) || trainer, PH_MISC_SIZE * sizeof(int)); /* --trainer reads the prompt state */
    s->o.inv_state = buf(s, 17, ON(17), PH_INVENTORY_SIZE * PH_INV_STATE_FIELDS);
    s->o.inv_true_glyphs = buf(s, 18, ON(18), PH_INVENTORY_SIZE * sizeof(short));
#undef ON
    s->o.partial = (char) trainer;
    s->g = p_start(&s->o, &c);
    if (s->g && trainer)
        s->g = p_refresh(s->g, &s->o);
    __atomic_add_fetch(&n_start, 1, __ATOMIC_RELAXED);
    if (!s->g) {
        __atomic_add_fetch(&n_fail, 1, __ATOMIC_RELAXED);
        return 0;
    }
    s->end = e->end < s->k.nkeys ? e->end : s->k.nkeys;
    for (s->at = 0; s->at < e->start && s->at < s->end && !s->o.done; s->at++) {
        s->o.action = s->k.keys[s->at];
        s->g = p_step(s->g, &s->o);
    }
    s->turn0 = s->o.blstats[PH_BL_TIME];
    s->live = s->at < s->end && !s->o.done;
    if (!s->live)
        p_end(s->g), s->g = NULL, __atomic_add_fetch(&n_empty, 1, __ATOMIC_RELAXED);
    return s->live;
}

static void *worker(void *arg)
{
    worker_t *W = arg;
    cpu_set_t cs;
    CPU_ZERO(&cs);
    CPU_SET(cpus[W->w], &cs);
    pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
    slot_t *S = calloc((size_t) gpc, sizeof *S);
    int next = W->w - ncpu, total = nlist * passes, live = 0; /* this worker's entries: w, w + ncpu, ... */
    for (int i = 0; i < gpc; i++) {
        while ((next += ncpu) < total && !slot_start(&S[i], &list[next % nlist], W->w))
            ;
        live += S[i].live;
    }
    double t = 0;
    while (live) {
        double a = now();
        long k = 0;
        if (p_window)
            p_window(1);
        for (int i = 0; i < gpc; i++) {
            slot_t *s = &S[i];
            if (!s->live)
                continue;
            s->o.action = s->k.keys[s->at++];
            s->g = p_step(s->g, &s->o);
            if (trainer && !s->o.done && !s->o.misc[0] && !s->o.misc[1] && !s->o.misc[2])
                s->g = p_refresh(s->g, &s->o); /* the agent's step ends at the command prompt */
            k++;
        }
        if (p_window)
            p_window(0);
        t += now() - a;
        W->keys += k;
        for (int i = 0; i < gpc; i++) {
            slot_t *s = &S[i];
            if (!s->live || (s->at < s->end && !s->o.done))
                continue;
            W->turns += s->o.blstats[PH_BL_TIME] - s->turn0;
            p_end(s->g), s->g = NULL, s->live = 0, live--;
            while ((next += ncpu) < total && !slot_start(s, &list[next % nlist], W->w))
                ;
            live += s->live;
        }
    }
    W->sec = t;
    for (int i = 0; i < gpc; i++) {
        for (int b = 0; b < 19; b++)
            free(S[i].bufs[b]);
        free(S[i].k.keys);
        if (S[i].rc[0])
            unlink(S[i].rc);
    }
    free(S);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *lst = NULL, *lib = NULL, *cl = NULL, *sfile = NULL;
    for (int i = 1; i < argc; i++) {
#define ARG() (i + 1 < argc ? argv[++i] : "")
        if (!strcmp(argv[i], "--lib")) lib = ARG();
        else if (!strcmp(argv[i], "--games-per-core")) gpc = atoi(ARG());
        else if (!strcmp(argv[i], "--cpus")) cl = ARG();
        else if (!strcmp(argv[i], "--passes")) passes = atoi(ARG());
        else if (!strcmp(argv[i], "--dat")) dat = ARG();
        else if (!strcmp(argv[i], "--trainer")) trainer = 1;
        else if (!strcmp(argv[i], "--version")) version = atoi(ARG());
        else if (!strcmp(argv[i], "--sample")) sfile = ARG();
        else if (argv[i][0] != '-' && !lst) lst = argv[i];
        else lst = NULL, i = argc;
    }
    if (!lst || !lib || gpc < 1 || passes < 1) {
        fprintf(stderr, "usage: phbench LIST --lib DIR [--games-per-core G] [--cpus 0,2,4] [--passes P] [--dat DIR] [--trainer] "
                        "[--sample FILE]\n");
        return 2;
    }
    char p[4600];
    snprintf(p, sizeof p, "%s/libpufferhack.so", lib);
    void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "phbench: %s\n", dlerror());
        return 2;
    }
    p_default = dlsym(h, "ph_config_default"), p_start = dlsym(h, "ph_start"), p_step = dlsym(h, "ph_step");
    p_end = dlsym(h, "ph_end"), p_refresh = dlsym(h, "ph_refresh");
    p_window = (void (*)(int)) dlsym(h, "ph_phases_window");
    if (!p_default || !p_start || !p_step || !p_end || !p_refresh) {
        fprintf(stderr, "phbench: %s lacks the ph_* API\n", p);
        return 2;
    }
    static char datd[4600];
    if (!dat)
        snprintf(datd, sizeof datd, "%s/dat", lib), dat = datd;
    if (cl) {
        for (char *t = strtok(strdup(cl), ","); t && ncpu < 256; t = strtok(NULL, ","))
            cpus[ncpu++] = atoi(t);
    } else {
        cpu_set_t cs;
        sched_getaffinity(0, sizeof cs, &cs);
        for (int c = 0; c < CPU_SETSIZE && ncpu < 256; c++)
            if (CPU_ISSET(c, &cs))
                cpus[ncpu++] = c;
    }
    FILE *f = fopen(lst, "r");
    if (!f)
        return 2;
    char dir[4600], line[8192];
    snprintf(dir, sizeof dir, "%s", lst);
    char *sl = strrchr(dir, '/');
    if (sl)
        *sl = 0;
    else
        strcpy(dir, ".");
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        char path[4096];
        int a, b;
        if (line[0] == '#' || sscanf(line, "%4095s %d %d", path, &a, &b) != 3)
            continue;
        if (nlist == cap)
            list = realloc(list, (size_t) (cap = cap ? cap * 2 : 1024) * sizeof *list);
        if (path[0] != '/')
            snprintf(line, sizeof line, "%s/%s", dir, path), snprintf(path, sizeof path, "%s", line);
        list[nlist++] = (entry_t){ strdup(path), a, b };
    }
    fclose(f);
    worker_t *W = calloc((size_t) ncpu, sizeof *W);
    if (sfile) {
        dl_iterate_phdr(find_lib, NULL);
        sample_cap = 1L << 24;
        samples = calloc((size_t) sample_cap, sizeof *samples);
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = on_prof, sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigaction(SIGPROF, &sa, NULL);
        struct itimerval it = { { 0, 200 }, { 0, 200 } };
        setitimer(ITIMER_PROF, &it, NULL);
    }
    double t0 = now();
    for (int w = 0; w < ncpu; w++)
        W[w].w = w, pthread_create(&W[w].th, NULL, worker, &W[w]);
    long keys = 0, turns = 0;
    double rate = 0, lo = 1e30, hi = 0;
    for (int w = 0; w < ncpu; w++) {
        pthread_join(W[w].th, NULL);
        keys += W[w].keys, turns += W[w].turns;
        double r = W[w].sec > 0 ? W[w].keys / W[w].sec : 0;
        rate += r;
        lo = r < lo ? r : lo, hi = r > hi ? r : hi;
    }
    if (sfile) {
        struct itimerval off = { { 0, 0 }, { 0, 0 } };
        setitimer(ITIMER_PROF, &off, NULL);
        FILE *sf = fopen(sfile, "w");
        long n = nsamples < sample_cap ? nsamples : sample_cap;
        for (long i = 0; sf && i < n; i++)
            fprintf(sf, "%lx\n", samples[i]);
        if (sf)
            fclose(sf);
        long out = 0;
        for (long i = 0; i < n; i++)
            out += samples[i] == 0;
        fprintf(stderr, "phbench: %ld samples, %ld outside the library\n", n, out);
    }
    void (*report)(void) = (void (*)(void)) dlsym(h, "ph_phases_report"); /* the phase-timing build (make phases) */
    if (report)
        report();
    double tr = 0;
    for (int w = 0; w < ncpu; w++)
        tr += W[w].sec > 0 ? W[w].turns / W[w].sec : 0;
    printf("keys/s %.0f turns/s %.0f per-cpu min %.0f max %.0f | %d cpus x %d games, %ld keys, %ld turns, %ld games started "
           "(%ld refused, %ld without window keys), wall %.1f s\n", rate, tr, lo, hi, ncpu, gpc, keys, turns, n_start, n_fail, n_empty,
           now() - t0);
    return 0;
}
