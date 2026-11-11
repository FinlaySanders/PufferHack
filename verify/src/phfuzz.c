/* phfuzz: coverage-guided game generation over the lines PufferHack changed from stock (verify/fuzz.sh drives it).
 *
 *   phfuzz OUTDIR --lib DIR --dat DIR --cover FILE --rc FILE [--seed N] [--games N] [--maxkeys N] [--wizard PERCENT] [--all]
 *
 * Plays games on a mutant-schemata library (tools/mutate.py), whose reach record says which changed-code sites a game ran.
 * COVER is a byte per site shared by every phfuzz process (MAP_SHARED): the sites some game already ran. A game that runs a
 * site no game ran before is written to OUTDIR as a key log and joins this process's pool. Half the games continue a pool
 * game: its keys up to a random point are replayed, then the policy takes over, so the search starts from states that
 * already reach rare code. The policy is stock-diff's fuzz: prompt-aware random keys, in wizard mode also wishes, level
 * teleports, polymorphs, monster creation and maps. Every key log replays on stock (verify/certify.sh --corpus). --all keeps
 * every game (for replaying surviving mutants on them: tools/mutate.py run --extra). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <sys/mman.h>
#include "nletypes.h"
#include "keylog.h"

static nle_ctx_t *(*f_start)(nle_obs *, FILE *, nle_settings *);
static nle_ctx_t *(*f_step)(nle_ctx_t *, nle_obs *);
static void (*f_end)(nle_ctx_t *);
static void (*m_reset)(void), (*m_setkey)(unsigned);
static int (*m_n)(void);
static const unsigned char *(*m_reached)(void);

static unsigned long long rs;
static unsigned rnd32(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned) (rs >> 11); }
static int pick(int n) { return (int) (rnd32() % (unsigned) n); }
#define CTRL(c) ((c) & 0x1f)
#define ESC 27
#define N(a) ((int) (sizeof a / sizeof *a))

static const char *wishes[] = {
    "", "wand of digging", "wand of create monster", "wand of polymorph", "wand of teleportation", "wand of fire", "wand of cold",
    "wand of lightning", "wand of sleep", "wand of striking", "wand of cancellation", "wand of wishing", "potion of water",
    "cursed potion of hallucination", "potion of polymorph", "potion of gain level", "blessed potion of see invisible",
    "scroll of stinking cloud", "scroll of genocide", "cursed scroll of teleportation", "scroll of punishment", "scroll of fire",
    "scroll of earth", "scroll of identify", "magic marker", "bag of holding", "bag of tricks", "horn of plenty", "magic lamp",
    "oil lamp", "leash", "saddle", "tinning kit", "can of grease", "stethoscope", "crystal ball", "magic whistle",
    "blindfold", "unicorn horn", "pick-axe", "grappling hook", "figurine of a dragon", "egg", "tin", "lizard corpse",
    "cockatrice corpse", "amulet of life saving", "amulet of strangulation", "ring of levitation", "ring of conflict",
    "ring of polymorph control", "ring of teleport control", "blessed +3 gray dragon scale mail", "speed boots",
    "levitation boots", "cloak of magic resistance", "Excalibur", "Sting", "Orcrist", "Grayswandir", "Magicbane",
    "loadstone", "luckstone", "boulder", "iron ball", "2 cream pies", "spellbook of force bolt", "spellbook of dig",
    "spellbook of magic mapping", "candelabrum", "athame", "silver saber", "cursed two-handed sword", "3 daggers",
    "50 arrows", "bow", "aklys", "flail", "trident", "large box", "ice box", "chest", "credit card", "tin opener",
    "wand of make invisible", "potion of levitation", "ring of free action", "amulet of ESP", "spellbook of identify",
};
static const char *monsters[] = {
    "", "jackal", "gnome lord", "floating eye", "cockatrice", "black light", "yellow light", "shopkeeper", "watchman",
    "soldier ant", "nymph", "leprechaun", "mind flayer", "purple worm", "long worm", "giant eel", "electric eel", "lich",
    "vampire lord", "green slime", "disenchanter", "rust monster", "umber hulk", "xorn", "titan", "minotaur", "arch-lich",
    "black dragon", "silver dragon", "ghost", "shade", "mimic", "giant mimic", "piercer", "trapper", "lurker above",
    "quantum mechanic", "chameleon", "doppelganger", "were-rat", "werewolf", "succubus", "incubus", "kraken", "angel",
    "Medusa", "Wizard of Yendor", "Vlad the Impaler", "priest", "aligned priest", "guard", "orc-captain", "dog", "kitten",
};
static const char *polys[] = { "", "xorn", "vampire lord", "master mind flayer", "nymph", "gelatinous cube", "purple worm",
                               "black dragon", "jackal", "ghoul", "werewolf", "cockatrice", "earth elemental", "ettin" };
static const char *ext[] = { "#pray\r", "#sit\r", "#loot\r", "#force\r", "#dip\r", "#offer\r", "#chat\r", "#turn\r",
                             "#jump\r", "#ride\r", "#untrap\r", "#monster\r", "#rub\r", "#tip\r", "#enhance\r", "#invoke\r",
                             "#wipe\r", "#name\r", "#call\r", "#adjust\r", "#twoweapon\r", "#swap\r", "#terrain\r",
                             "#conduct\r", "#annotate\r", "#pay\r" };

/* weighted command keys: movement dominates, then the full command set */
static int command_key(int wizard)
{
    static const char move[] = "hjklyubnHJKLYUBN";
    static const char cmds[] = "s.,:<>eqrzZaAwWTPRtfFdDocpix'\"=*$^_&@+EQ`;"; /* v, V: version banner and history differ by design */
    int r = pick(1000);
    if (r < 500)
        return move[pick((int) sizeof move - 1)];
    if (r < 560)
        return 's';
    if (r < 900)
        return cmds[pick((int) sizeof cmds - 1)];
    if (r < 960)
        return -1 - pick(N(ext));
    if (!wizard)
        return CTRL('d');
    static const int wiz[] = { CTRL('w'), CTRL('w'), CTRL('w'), CTRL('v'), CTRL('v'), CTRL('g'), CTRL('g'), CTRL('f'), CTRL('e'),
                               CTRL('i'), CTRL('t'), CTRL('o'), CTRL('x'), CTRL('d') };
    return wiz[pick(N(wiz))];
}

typedef struct { int keys[64]; int n, at, kind; } queue_t; /* kind 0 text prompt, 1 extended command, 2 inventory letter */
typedef struct { unsigned long seed; int wizard, nkeys; int *keys; } game_t;

static nle_obs o;
static short glyphs[21 * 79], invg[NLE_INVENTORY_SIZE], invtrue[NLE_INVENTORY_SIZE];
static long bl[NLE_BLSTATS_SIZE];
static unsigned char msg[NLE_MESSAGE_SIZE], letters[NLE_INVENTORY_SIZE], oclasses[NLE_INVENTORY_SIZE];
static int internal[32], misc[NLE_MISC_SIZE];
static signed char invst[NLE_INVENTORY_SIZE * NLE_INV_STATE_FIELDS];

static int policy_key(int wizard, queue_t *q, long *last_turn, int *stall)
{
    int key;
    if (q->at < q->n && !misc[0] && !misc[1] && !misc[2] && (q->kind == 2 || (q->kind == 0 && q->at > 0)))
        q->n = q->at = 0; /* no prompt to type into: never leak queued keys as commands */
    if (q->at < q->n)
        key = q->keys[q->at++];
    else if (misc[2]) /* --More-- */
        key = pick(20) ? '\r' : ESC;
    else if (misc[1]) { /* text prompt */
        const char *m = (const char *) msg, *t = "";
        if (strstr(m, "wish"))
            t = wishes[pick(N(wishes))];
        else if (strstr(m, "level"))
            t = (const char *[]){ "1", "2", "3", "5", "7", "10", "12", "15", "20", "27", "35", "45", "-1" }[pick(13)];
        else if (strstr(m, "monster"))
            t = monsters[pick(N(monsters))];
        else if (strstr(m, "Become what") || strstr(m, "polymorph"))
            t = polys[pick(N(polys))];
        else if (pick(3))
            t = (const char *[]){ "Elbereth", "x", "foo", "a", "slime mold" }[pick(5)];
        else
            t = "\033";
        q->n = q->at = 0, q->kind = 0;
        for (const char *p = t; *p && q->n < 60; p++)
            q->keys[q->n++] = (unsigned char) *p;
        if (t[0] != 27)
            q->keys[q->n++] = '\r';
        key = q->keys[q->at++];
    } else if (misc[0]) { /* y/n style prompt: one of the offered characters */
        const char *lb = strrchr((const char *) msg, '[');
        char choices[64] = "yn";
        if (lb) {
            int n = 0;
            for (const char *p = lb + 1; *p && *p != ']' && n < 60; p++)
                if (*p != ' ' && *p != '-' && *p != 'o' && *p != 'r')
                    choices[n++] = *p;
            choices[n] = 0;
            if (!n)
                strcpy(choices, "yn");
        }
        key = pick(8) ? choices[pick((int) strlen(choices))] : ESC;
    } else {
        key = command_key(wizard);
        if (key < 0) {
            const char *e = ext[-1 - key];
            q->n = q->at = 0, q->kind = 1;
            for (const char *p = e; *p && q->n < 60; p++)
                q->keys[q->n++] = (unsigned char) *p;
            key = q->keys[q->at++];
        } else if (key >= 'a' && key <= 'z' && strchr("eqrzZaAwWTPRtfdpx", key) && pick(2)) {
            q->n = q->at = 0, q->kind = 2; /* object commands: an inventory letter after the command */
            q->keys[q->n++] = pick(4) ? letters[pick(8)] ? letters[pick(8)] : 'a' : '*';
        }
    }
    if ((key == 'v' || key == 'V') && !misc[0] && !misc[1] && !misc[2])
        key = 's';
    if (bl[NLE_BL_TIME] == *last_turn) {
        if (++*stall > 200)
            key = ESC, *stall = 0, q->n = q->at = 0;
    } else
        *stall = 0, *last_turn = bl[NLE_BL_TIME];
    return key;
}

static char rc_plain[65536], rc_wiz[65536];
static struct hackdir H;
static keylog_t K0;

/* one game: PREFIX keys of PARENT replayed (none for a fresh game), then the policy up to MAXKEYS; the keys go to G */
static void play(game_t *g, const game_t *parent, int prefix, int maxkeys, const char *rcpath)
{
    static nle_settings s;
    memset(&s, 0, sizeof s);
    hd_reset(&H, &K0);
    snprintf(s.hackdir, sizeof s.hackdir, "%s", H.dir);
    snprintf(s.options, sizeof s.options, "@%s", rcpath);
    s.spawn_monsters = 1;
    s.underfoot_glyphs = 1;
    s.initial_seeds.seeds[0] = g->seed;
    s.initial_seeds.seeds[1] = g->seed ^ 0x9E3779B97F4A7C15UL;
    s.initial_seeds.use_init_seeds = 1;
    s.fix_moon_phase = 1;
    s.time_seed = g->seed;
    s.time_seed_is_set = 1;
    s.true_glyphs = 1;
    memset(&o, 0, sizeof o);
    o.glyphs = glyphs, o.blstats = bl, o.message = msg, o.internal = internal, o.inv_glyphs = invg, o.inv_letters = letters;
    o.inv_oclasses = oclasses, o.misc = misc, o.inv_state = invst, o.inv_true_glyphs = invtrue;
    m_reset();
    nle_ctx_t *c = f_start(&o, NULL, &s);
    queue_t q = { { 0 }, 0, 0, 0 };
    long last_turn = -1;
    int stall = 0;
    g->nkeys = 0;
    for (int i = 0; i < maxkeys && !o.done; i++) {
        int key = parent && i < prefix ? parent->keys[i] : policy_key(g->wizard, &q, &last_turn, &stall);
        g->keys[g->nkeys++] = key;
        o.action = key;
        m_setkey((unsigned) i + 1);
        c = f_step(c, &o);
    }
    f_end(c);
}

static void write_log(const char *path, const game_t *g)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "S %lx %lx 0 1 0 0\nT 1 %lx 1\nM 1 1\nB 1000110110110000111\nG 1\nO @rc\n", g->seed, g->seed ^ 0x9E3779B97F4A7C15UL,
            g->seed);
    char rc[65536];
    snprintf(rc, sizeof rc, "%s", g->wizard ? rc_wiz : rc_plain);
    for (char *l = strtok(rc, "\n"); l; l = strtok(NULL, "\n"))
        fprintf(f, "R %s\n", l);
    fprintf(f, "K\n");
    for (int i = 0; i < g->nkeys; i++)
        fprintf(f, "%d\n", g->keys[i]);
    fprintf(f, "E end\n");
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *out = NULL, *lib = NULL, *dat = NULL, *cover = NULL, *rcf = NULL;
    unsigned long seed = 1;
    int games = 1000, maxkeys = 3000, wizpct = 50, all = 0;
    for (int i = 1; i < argc; i++) {
#define ARG() (i + 1 < argc ? argv[++i] : "")
        if (!strcmp(argv[i], "--lib")) lib = ARG();
        else if (!strcmp(argv[i], "--dat")) dat = ARG();
        else if (!strcmp(argv[i], "--cover")) cover = ARG();
        else if (!strcmp(argv[i], "--rc")) rcf = ARG();
        else if (!strcmp(argv[i], "--seed")) seed = strtoul(ARG(), NULL, 0);
        else if (!strcmp(argv[i], "--games")) games = atoi(ARG());
        else if (!strcmp(argv[i], "--maxkeys")) maxkeys = atoi(ARG());
        else if (!strcmp(argv[i], "--wizard")) wizpct = atoi(ARG());
        else if (!strcmp(argv[i], "--all")) all = 1;
        else if (argv[i][0] != '-' && !out) out = argv[i];
        else out = NULL, i = argc;
    }
    if (!out || !lib || !dat || !cover || !rcf) {
        fprintf(stderr, "usage: phfuzz OUTDIR --lib DIR --dat DIR --cover FILE --rc FILE [--seed N] [--games N] [--maxkeys N] "
                        "[--wizard PERCENT] [--all]\n");
        return 2;
    }
    char p[4600];
    snprintf(p, sizeof p, "%s/libpufferhack.so", lib);
    void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "phfuzz: %s\n", dlerror());
        return 2;
    }
    f_start = dlsym(h, "nle_start"), f_step = dlsym(h, "nle_step"), f_end = dlsym(h, "nle_end");
    m_reset = dlsym(h, "ph_mut_reset"), m_setkey = dlsym(h, "ph_mut_setkey"), m_n = dlsym(h, "ph_mut_n");
    m_reached = dlsym(h, "ph_mut_reached");
    if (!f_start || !f_step || !f_end || !m_reset || !m_setkey || !m_n || !m_reached) {
        fprintf(stderr, "phfuzz: %s is not a mutant-schemata library (tools/mutate.py gen)\n", p);
        return 2;
    }
    int n = m_n();
    int cfd = open(cover, O_RDWR);
    unsigned char *cov = cfd >= 0 ? mmap(NULL, (size_t) n + 1, PROT_READ | PROT_WRITE, MAP_SHARED, cfd, 0) : MAP_FAILED;
    if (cov == MAP_FAILED) {
        fprintf(stderr, "phfuzz: cover file %s (%d + 1 bytes)\n", cover, n);
        return 2;
    }
    FILE *rf = fopen(rcf, "r");
    size_t rn = rf ? fread(rc_plain, 1, sizeof rc_plain - 40, rf) : 0;
    if (rf)
        fclose(rf);
    rc_plain[rn] = 0;
    char *dbg = strstr(rc_plain, ",playmode:debug");
    if (dbg)
        memmove(dbg, dbg + 15, strlen(dbg + 15) + 1);
    snprintf(rc_wiz, sizeof rc_wiz, "%s", rc_plain);
    char *nl = strchr(rc_wiz, '\n');
    if (nl)
        memmove(nl + 15, nl, strlen(nl) + 1), memcpy(nl, ",playmode:debug", 15);
    char rcp[2][4600];
    snprintf(p, sizeof p, "/dev/shm/phfuzz_%d", (int) getpid());
    hd_rmtree(p);
    mkdir(p, 0755);
    for (int w = 0; w < 2; w++) {
        snprintf(rcp[w], sizeof rcp[w], "%s/nhrc%d", p, w);
        FILE *f = fopen(rcp[w], "w");
        fputs(w ? rc_wiz : rc_plain, f);
        fclose(f);
    }
    snprintf(p, sizeof p, "/dev/shm/phfuzz_%d/hack", (int) getpid());
    if (hd_init(&H, dat, p) != 0)
        return 2;
    game_t *pool = calloc(4096, sizeof *pool), g = { 0 };
    int npool = 0, found = 0;
    g.keys = malloc((size_t) maxkeys * sizeof(int));
    for (int gi = 0; gi < games; gi++) {
        rs = (seed * 1000003UL + (unsigned long) gi * 2654435761UL + 12345UL) * 0x9E3779B97F4A7C15ULL + 1;
        const game_t *par = NULL;
        int prefix = 0;
        if (npool && pick(2)) {
            par = &pool[pick(npool)];
            prefix = par->nkeys ? pick(par->nkeys) : 0;
            g.seed = par->seed, g.wizard = par->wizard;
        } else
            g.seed = seed * 0x100000001B3ULL + (unsigned long) gi * 7919UL + 1, g.wizard = pick(100) < wizpct;
        play(&g, par, prefix, maxkeys, rcp[g.wizard]);
        const unsigned char *re = m_reached();
        int fresh = 0;
        for (int k = 1; k <= n; k++)
            if (re[k] && !cov[k])
                cov[k] = 1, fresh++;
        if (!fresh && !all)
            continue;
        found++;
        snprintf(p, sizeof p, "%s/z%lu_%05d.keys", out, seed, gi);
        write_log(p, &g);
        printf("NEW %s sites %d keys %d prefix %d wizard %d\n", p, fresh, g.nkeys, prefix, g.wizard);
        fflush(stdout);
        if (npool < 4096) {
            pool[npool] = g;
            pool[npool].keys = malloc((size_t) g.nkeys * sizeof(int));
            memcpy(pool[npool].keys, g.keys, (size_t) g.nkeys * sizeof(int));
            npool++;
        }
    }
    snprintf(p, sizeof p, "/dev/shm/phfuzz_%d", (int) getpid());
    hd_rmtree(p);
    printf("DONE games %d new %d\n", games, found);
    return 0;
}
