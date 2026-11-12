/* ph_keylog.h: a game's key log in the verifier's format (verify/src/keylog.h), for certifying the games a run played:
   verify/certify.sh replays each log on the engine and on stock NLE and compares them at every key. Header-only. Open the
   log with the settings and observation the game is started with, before nle_start (the record file is read as the game will
   find it); log every action passed to nle_step, prompt answers included; close it after the game ends. Not logged, so not
   certifiable from the log: a wizkit, and a clock left unseeded (fix_moon_phase and time_seed_is_set: without both the
   game reads the date). */
#ifndef PH_KEYLOG_H
#define PH_KEYLOG_H

#include <stdio.h>
#include <string.h>
#include "nletypes.h"

static inline void
ph_keylog_lines(FILE *f, const char *tag, FILE *src)
{
    char line[4096];
    while (fgets(line, sizeof line, src)) {
        size_t n = strlen(line);
        fprintf(f, "%s %s%s", tag, line, n && line[n - 1] == '\n' ? "" : "\n");
    }
}

/* PATH's log of the game S and O start; NULL when PATH cannot be written */
static inline FILE *
ph_keylog_open(const char *path, const nle_settings *s, const nle_obs *o)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return NULL;
    const nle_seeds_init_t *z = &s->initial_seeds;
    fprintf(f, "P keylog_rec 1\nS %lx %lx %d %d %lx %d\nT %d %lx %d\nM %d %d\nB ", z->seeds[0], z->seeds[1], (int) z->reseed,
            (int) z->use_init_seeds, z->lgen_seed, (int) z->use_lgen_seed, (int) s->fix_moon_phase, s->time_seed,
            (int) s->time_seed_is_set, s->spawn_monsters, s->underfoot_glyphs);
    const void *b[19] = { o->glyphs, o->chars, o->colors, o->specials, o->blstats, o->message, o->prog_state, o->internal,
                          o->inv_glyphs, o->inv_strs, o->inv_letters, o->inv_oclasses, o->screen_descriptions, o->tty_chars,
                          o->tty_colors, o->tty_cursor, o->misc, o->inv_state, o->inv_true_glyphs };
    for (int i = 0; i < 19; i++)
        fputc(b[i] ? '1' : '0', f);
    fprintf(f, "\nG %s\n", s->true_glyphs ? "1" : "-");
    if (s->version == 367)
        fputs("V 367\n", f); /* NetHack 3.6.7 (no V line: 3.6.6) */
    FILE *r;
    if (s->options[0] == '@' && (r = fopen(s->options + 1, "r"))) {
        fputs("O @rc\n", f);
        ph_keylog_lines(f, "R", r);
        fclose(r);
    } else
        fprintf(f, "O %s\n", s->options);
    char p[8300];
    snprintf(p, sizeof p, "%s/record", s->vardir[0] ? s->vardir : s->hackdir);
    if (!(r = fopen(p, "r")))
        fputs("QX\n", f);
    else {
        long at = ftell(f);
        ph_keylog_lines(f, "Q", r);
        if (ftell(f) == at)
            fputs("Q0\n", f);
        fclose(r);
    }
    fputs("K\n", f);
    return f;
}

static inline void
ph_keylog_key(FILE *f, int key)
{
    fprintf(f, "%d\n", key);
}

static inline void
ph_keylog_close(FILE *f)
{
    fputs("E end\n", f);
    fclose(f);
}

#endif
