/* nle_settings.show_stopped: a recording shows the messages an ESC at --More-- stopped. Each game is played twice from one
   seed with the same keys (ESC at every --More--), recorded without the setting and with it. Every observation after
   every key is the same, the screen and its cursor included, and so is the hero's dump at the end: the game is not
   touched. Only the second recording holds channel 3 records (the dismissals nobody typed), each between an output
   record that draws a top line with its --More-- and one that puts the screen back, and the turn's last stopped line
   as two output records: the line with no --More-- before the next key, the screen put back after it. With those left
   out, the second recording is the first. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "engine.h"

int nle_hero_dump(nle_ctx_t *, char *, int);

#define OPTS "OPTIONS=name:Agent,role:random,race:random,gender:random,align:random,autopickup,color,disclose:-i -a -v -g -c -o," \
             "!tombstone,mention_walls,nobones,nocmdassist,nolegacy,nosparkle,pickup_types:$?!/,runmode:teleport,showexp,time\n"
#define MAXKEYS 4000
#define NPART 9

static short glyphs[21 * 79];
static long blstats[NLE_BLSTATS_SIZE];
static unsigned char message[NLE_MESSAGE_SIZE], ttyc[NLE_TERM_LI * NLE_TERM_CO], cur[2];
static signed char ttycol[NLE_TERM_LI * NLE_TERM_CO];
static int misc[NLE_MISC_SIZE], prog[NLE_PROGRAM_STATE_SIZE];
static unsigned char keys[MAXKEYS];
static unsigned long seen[MAXKEYS + 1][NPART];
static const char *part[NPART] = { "glyphs", "blstats", "message", "tty_chars", "tty_colors", "tty_cursor", "misc", "prog_state", "done" };
static char dump[2][1 << 20];
static unsigned char screens[MAXKEYS + 1][NLE_TERM_LI * NLE_TERM_CO]; /* the first run's, to show a difference */
static int fails;

#define CHECK(c, ...) ((c) ? (void) 0 : (void) (fails++, fprintf(stderr, "FAIL: " __VA_ARGS__), fputc('\n', stderr)))

static unsigned long rng = 88172645463325252UL;
static unsigned long next(void)
{
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return rng;
}

static unsigned long mix(unsigned long h, const void *p, size_t n)
{
    for (const unsigned char *b = p; n--; b++)
        h = (h ^ *b) * 1099511628211UL;
    return h;
}

/* the observation's parts hashed into h[]; with ref, the first part that differs from it (-1: none) */
static int obs_hash(const nle_obs *o, unsigned long *h, const unsigned long *ref)
{
    const unsigned long b = 14695981039346656037UL;
    h[0] = mix(b, glyphs, sizeof glyphs), h[1] = mix(b, blstats, sizeof blstats), h[2] = mix(b, message, sizeof message);
    h[3] = mix(b, ttyc, sizeof ttyc), h[4] = mix(b, ttycol, sizeof ttycol), h[5] = mix(b, cur, sizeof cur);
    h[6] = mix(b, misc, sizeof misc), h[7] = mix(b, prog, sizeof prog), h[8] = mix(b, &o->done, sizeof o->done);
    for (int i = 0; ref && i < NPART; i++)
        if (h[i] != ref[i])
            return i;
    return -1;
}

/* the recording as one stream: its output bytes run together, each key or score record marked where it falls. Channel 3
   records are counted and left out with the output record on either side: before, a frame saving the cursor that draws
   a --More--; after, the screen put back and the cursor restored. A frame saving the cursor with no channel 3 record
   after it is a turn's last line: counted in *lasts and left out with the next output record, which puts it back */
static size_t stream(const char *path, unsigned char **out, long *shown, long *lasts)
{
    FILE *f = fopen(path, "rb");
    size_t cap = 1 << 20, len = 0, prev = 0, plen = 0;
    int head[3], after = 0, pch = -1, frame = 0, standing = 0;
    unsigned char ch, *s = malloc(cap);
    static unsigned char body[1 << 16];

    *shown = *lasts = 0;
    while (f && fread(head, sizeof head, 1, f) == 1 && fread(&ch, 1, 1, f) == 1) {
        size_t n = (size_t) head[2];
        if (ch > 3 || n > sizeof body || fread(body, 1, n, f) != n) {
            CHECK(0, "%s: a bad record", path);
            break;
        }
        if (len + n + 16 > cap)
            s = realloc(s, cap = 2 * (len + n + 16));
        if (frame && ch != 3) { /* the record before was a last line */
            CHECK(plen > 4 && !memcmp(s + prev + plen - 2, "\0338", 2) && !memmem(s + prev, plen, "--More--", 8) && !standing,
                  "%s: a last line with a --More--, or over another", path);
            len = prev, standing = 1, ++*lasts;
        }
        frame = 0;
        if (ch == 3) {
            CHECK(pch == 0 && plen > 10 && !memcmp(s + prev, "\0337", 2) && memmem(s + prev, plen, "--More--", 8),
                  "%s: a dismissal with no frame before it", path);
            len = prev, after = 1, ++*shown;
        } else if (after) {
            CHECK(ch == 0 && n >= 2 && !memcmp(body + n - 2, "\0338", 2), "%s: a frame not put back", path);
            after = 0;
        } else if (standing && ch == 0) {
            CHECK(n >= 4 && !memcmp(body, "\0337", 2) && !memcmp(body + n - 2, "\0338", 2), "%s: a last line not put back", path);
            standing = 0;
        } else {
            CHECK(!standing || ch == 1 || ch == 2, "%s: a last line not standing until a key", path);
            prev = len, plen = n;
            frame = ch == 0 && n >= 2 && !memcmp(body, "\0337", 2);
            if (ch)
                memcpy(s + len, "\0\0REC", 5), s[len + 5] = ch, len += 6;
            memcpy(s + len, body, n), len += n;
        }
        pch = ch;
    }
    if (frame) /* the game ended under its last line */
        len = prev, ++*lasts;
    CHECK(!after, "%s: ends inside a frame", path);
    if (f)
        fclose(f);
    *out = s;
    return len;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return fprintf(stderr, "usage: stopped DATADIR OUTDIR [GAMES] [KEYS]\n"), 2;
    const char *dat = argv[1], *out = argv[2];
    int games = argc > 3 ? atoi(argv[3]) : 12, maxkeys = argc > 4 ? atoi(argv[4]) : 3000;
    static nle_settings s;
    char p[4400], var[4200];
    long shown = 0, lasts = 0, stops = 0;

    if (maxkeys > MAXKEYS)
        maxkeys = MAXKEYS;
    mkdir(out, 0755);
    snprintf(var, sizeof var, "%s/var", out);
    mkdir(var, 0755);
    snprintf(p, sizeof p, "%s/save", var);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/nhrc", out);
    FILE *rc = fopen(p, "w");
    if (!rc)
        return fprintf(stderr, "stopped: cannot write %s\n", p), 2;
    fputs(OPTS, rc);
    fclose(rc);
    const char *cmds = "hjklyubnhjklyubnhjklyubnHJKLFFsss,.<>:eqrwWtTPRaiz";

    for (int g = 0; g < games; g++) {
        int nkeys = 0;
        for (int run = 0; run < 2; run++) {
            for (const char **n = (const char *[]) { "record", "logfile", "xlogfile", "perm", NULL }; *n; n++) {
                snprintf(p, sizeof p, "%s/%s", var, *n); /* empty for each: a game's end lists the record file */
                FILE *f = fopen(p, "w");
                if (f)
                    fclose(f);
            }
            nle_obs o;
            memset(&o, 0, sizeof o);
            o.glyphs = glyphs, o.blstats = blstats, o.message = message, o.misc = misc, o.prog_state = prog;
            o.tty_chars = ttyc, o.tty_colors = ttycol, o.tty_cursor = cur;
            memset(&s, 0, sizeof s);
            snprintf(s.hackdir, sizeof s.hackdir, "%s", dat);
            snprintf(s.vardir, sizeof s.vardir, "%s", var);
            snprintf(s.options, sizeof s.options, "@%s/nhrc", out);
            unsigned long seed = 0x570bbedUL + (unsigned long) g * 7919;
            s.initial_seeds.seeds[0] = seed, s.initial_seeds.seeds[1] = seed ^ 0x9E3779B97F4A7C15UL;
            s.initial_seeds.use_init_seeds = 1;
            s.time_seed = seed, s.time_seed_is_set = 1, s.fix_moon_phase = 1;
            s.spawn_monsters = 1, s.skip_gamelogs = 1;
            s.show_stopped = run;
            snprintf(p, sizeof p, "%s/g%02d.%d.ttyrec", out, g, run);
            FILE *rec = fopen(p, "wb");
            if (!rec)
                return fprintf(stderr, "stopped: cannot write %s\n", p), 2;
            nle_ctx_t *c = nle_start(&o, rec, &s);
            int n = 0, differ = -1, what = -1;
            unsigned long h[NPART];
            what = obs_hash(&o, run ? h : seen[0], run ? seen[0] : NULL);
            if (what >= 0)
                differ = 0;
            for (; n < (run ? nkeys : maxkeys) && !o.done; n++) {
                if (!run) {
                    keys[n] = misc[2] || misc[1] ? 27 : misc[0] ? "yn\033"[next() % 3] : cmds[next() % strlen(cmds)];
                    stops += misc[2];
                }
                o.action = keys[n];
                c = nle_step(c, &o);
                int w = obs_hash(&o, run ? h : seen[n + 1], run ? seen[n + 1] : NULL);
                if (w >= 0 && differ < 0) {
                    differ = n + 1, what = w;
                    for (int y = 0; y < NLE_TERM_LI; y++)
                        if (memcmp(screens[n + 1] + y * NLE_TERM_CO, ttyc + y * NLE_TERM_CO, NLE_TERM_CO))
                            fprintf(stderr, "row %d without: %.*s\nrow %d with:    %.*s\n", y, NLE_TERM_CO,
                                    screens[n + 1] + y * NLE_TERM_CO, y, NLE_TERM_CO, ttyc + y * NLE_TERM_CO);
                }
                if (!run)
                    memcpy(screens[n + 1], ttyc, sizeof ttyc);
            }
            if (!run)
                nkeys = n;
            CHECK(n == nkeys, "game %d: %d keys played of %d", g, n, nkeys);
            CHECK(differ < 0, "game %d: %s after key %d differs with show_stopped", g, part[what < 0 ? 0 : what], differ);
            int len = o.done ? 0 : nle_hero_dump(c, dump[run], sizeof dump[run] - 1);
            dump[run][len < (int) sizeof dump[run] ? len : (int) sizeof dump[run] - 1] = 0;
            nle_end(c);
            fclose(rec);
        }
        CHECK(!strcmp(dump[0], dump[1]), "game %d: the hero's dump differs with show_stopped", g);
        unsigned char *ra, *rb;
        long na, nb, nla, nlb;
        size_t la, lb;
        snprintf(p, sizeof p, "%s/g%02d.0.ttyrec", out, g);
        la = stream(p, &ra, &na, &nla);
        snprintf(p, sizeof p, "%s/g%02d.1.ttyrec", out, g);
        lb = stream(p, &rb, &nb, &nlb);
        CHECK(na == 0 && nla == 0, "game %d: %ld dismissals and %ld last lines recorded without show_stopped", g, na, nla);
        CHECK(la == lb && !memcmp(ra, rb, la), "game %d: the recording differs beyond the %ld frames shown", g, nb + nlb);
        free(ra), free(rb);
        shown += nb, lasts += nlb;
    }
    CHECK(shown > 20 && lasts > 20, "only %ld stopped top lines shown with a --More-- and %ld last", shown, lasts);
    if (!fails)
        printf("ok: %d games, %ld ESCs at --More--, %ld stopped top lines shown with a --More-- and %ld last, the games the same\n",
               games, stops, shown, lasts);
    return fails != 0;
}
