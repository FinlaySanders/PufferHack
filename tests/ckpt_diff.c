/* ph_ckpt_diff and the checkpoint round trip, through the public API: two saves of one moment differ in no field; a checkpoint
   loaded into a fresh game of other seeds saves back without a difference; a key later the checkpoint differs; and the
   original and the loaded game, given the same keys, save equal checkpoints at every step; the count it returns is the number
   of differences it reports, the same both ways round, and a checkpoint cut short is refused */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pufferhack.h"

/* ph_ckpt_diff(a, b) with its stderr report captured: the count it returns, and LINES the report lines */
static int diff_report(const void *a, size_t al, const void *b, size_t bl, int *lines)
{
    FILE *t = tmpfile();
    int keep = dup(2), n, c, prev = '\n';
    fflush(stderr);
    dup2(fileno(t), 2);
    n = ph_ckpt_diff(a, al, b, bl);
    fflush(stderr);
    dup2(keep, 2), close(keep);
    rewind(t);
    *lines = 0;
    while ((c = fgetc(t)) != EOF)
        *lines += prev == '\n' && c == 'N', prev = c;
    fclose(t);
    return n;
}

static const char moves[] = "hjklyubnsss.";

static ph_game *start(ph_obs *o, const char *dat, unsigned long seed)
{
    ph_config c;
    ph_config_default(&c);
    c.data_dir = dat;
    c.seeded = 1, c.seed_core = seed, c.seed_disp = seed * 31 + 7;
    c.seeded_clock = 1, c.clock_seed = seed;
    c.skip_gamelogs = 1;
    return ph_start(o, &c);
}

static void *save(ph_game *g, size_t *n)
{
    void *b = ph_ckpt_save(g, n);
    if (!b) {
        fprintf(stderr, "FAIL: ph_ckpt_save\n");
        exit(1);
    }
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: ckpt_diff DATADIR\n");
        return 2;
    }
    static long bl[2][PH_BLSTATS_SIZE];
    static int misc[2][PH_MISC_SIZE];
    static unsigned char msg[2][PH_MESSAGE_SIZE];
    ph_obs o[2];
    memset(o, 0, sizeof o);
    for (int i = 0; i < 2; i++)
        o[i].blstats = bl[i], o[i].misc = misc[i], o[i].message = msg[i];
    ph_game *a = start(&o[0], argv[1], 4242);
    if (!a)
        return fprintf(stderr, "FAIL: ph_start\n"), 1;
    unsigned r = 1;
    for (int i = 0; i < 300 && !o[0].done; i++) { /* to a command prompt somewhere into the game */
        r = r * 1103515245u + 12345u;
        o[0].action = o[0].misc[2] ? '\r' : o[0].misc[0] || o[0].misc[1] ? 27 : moves[(r >> 16) % (sizeof moves - 1)];
        a = ph_step(a, &o[0]);
    }
    while (!o[0].done && (o[0].misc[0] || o[0].misc[1] || o[0].misc[2])) {
        o[0].action = o[0].misc[2] ? '\r' : 27;
        a = ph_step(a, &o[0]);
    }
    if (o[0].done)
        return fprintf(stderr, "FAIL: the game ended before the checkpoint\n"), 1;
    size_t n1, n2, n3, n4;
    void *c1 = save(a, &n1), *c2 = save(a, &n2);
    if (ph_ckpt_diff(c1, n1, c2, n2) != 0)
        return fprintf(stderr, "FAIL: two saves of one moment differ in %d fields\n", ph_ckpt_diff(c1, n1, c2, n2)), 1;
    ph_game *b = start(&o[1], argv[1], 99);
    int lr = ph_ckpt_load(b, c1, n1);
    for (int t = 0; lr == 5 && t < 50; t++) { /* the fresh game's opening prompts first */
        o[1].action = o[1].misc[2] ? '\r' : 27;
        b = ph_step(b, &o[1]);
        lr = ph_ckpt_load(b, c1, n1);
    }
    if (lr != 0)
        return fprintf(stderr, "FAIL: ph_ckpt_load returned %d\n", lr), 1;
    b = ph_refresh(b, &o[1]);
    void *c3 = save(b, &n3);
    if (ph_ckpt_diff(c1, n1, c3, n3) != 0)
        return fprintf(stderr, "FAIL: a load and a save differ from the checkpoint in %d fields\n", ph_ckpt_diff(c1, n1, c3, n3)), 1;
    int steps = 0;
    for (int i = 0; i < 200 && !o[0].done && !o[1].done; i++, steps++) {
        r = r * 1103515245u + 12345u;
        int k = o[0].misc[2] ? '\r' : o[0].misc[0] || o[0].misc[1] ? 27 : moves[(r >> 16) % (sizeof moves - 1)];
        o[0].action = o[1].action = k;
        a = ph_step(a, &o[0]), b = ph_step(b, &o[1]);
        if (i == 0) {
            void *c4 = save(a, &n4);
            int l1, l2, d1 = diff_report(c1, n1, c4, n4, &l1), d2 = diff_report(c4, n4, c1, n1, &l2);
            if (d1 <= 0)
                return fprintf(stderr, "FAIL: a key later the checkpoint shows no difference\n"), 1;
            if (d1 != d2 || d1 != l1 || d2 != l2)
                return fprintf(stderr, "FAIL: the diff a key later: %d fields (%d lines), reversed %d (%d lines)\n", d1, l1, d2, l2), 1;
            if (ph_ckpt_diff(c1, 16, c4, n4) != -1 || ph_ckpt_diff(c1, n1, c4, 16) != -1)
                return fprintf(stderr, "FAIL: a checkpoint cut short is not refused\n"), 1;
            ph_ckpt_free(c4);
        }
        size_t na, nb;
        void *ca = save(a, &na), *cb = save(b, &nb);
        int d = ph_ckpt_diff(ca, na, cb, nb);
        ph_ckpt_free(ca), ph_ckpt_free(cb);
        if (d != 0 || o[0].done != o[1].done || memcmp(bl[0], bl[1], sizeof bl[0]) || memcmp(msg[0], msg[1], sizeof msg[0]))
            return fprintf(stderr, "FAIL: the loaded game left the original at key %d (%d fields)\n", i, d), 1;
    }
    ph_ckpt_free(c1), ph_ckpt_free(c2), ph_ckpt_free(c3);
    ph_end(a), ph_end(b);
    printf("ok: ph_ckpt_diff finds no difference between two saves, a load and a save, and %d keys of the loaded game\n", steps);
    return 0;
}
