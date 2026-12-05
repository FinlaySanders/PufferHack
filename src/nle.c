#include <setjmp.h>
#include <stddef.h>

#include <assert.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#include <tmt.h>

#define NEED_VARARGS
#ifdef MONITOR_HEAP
#undef MONITOR_HEAP
#endif
#include "hack.h"

#include "dlb.h"

#include "nle.h"
#include "nlernd.h"

#ifdef NLE_BZ2_TTYRECS
#include <bzlib.h>
#endif

#ifndef __has_feature
#define __has_feature(x) 0 /* Compatibility with non-clang compilers. */
#endif

#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#endif

#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__)
/* ASan redzones inflate frames ~4-8x; give the game coroutine room. */
#define STACK_SIZE (1 << 20) /* 1MiB under ASan */
#else
#define STACK_SIZE (1 << 18) /* 256KiB: 64KiB overflowed on deep call chains
                              * (throw/explode cascades in rich late states);
                              * multi-KB frames can leap the guard page and
                              * zero live frames -> ret-to-0 segv. Lazily
                              * committed, so cost is virtual only. */
#endif

static size_t
effective_stack_size(void)
{
    /* create_fcontext_stack() uses the first page as a guard page.
     *
     * On systems with 64KiB pages (e.g. some aarch64 kernels),
     * STACK_SIZE=64KiB results in a single page mapping, leaving no usable
     * stack space after the guard page. Ensure at least 2 pages (guard +
     * usable).
     */
    size_t stack_size = STACK_SIZE;
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size > 0 && stack_size < 2u * (size_t) page_size) {
        stack_size = 2u * (size_t) page_size;
    }
    return stack_size;
}

/* fast-nle: reuse coroutine stacks across games. create_fcontext_stack() mmaps the stack and mprotects its guard page and nle_end
   unmapped it: three syscalls plus first-touch page faults on every reset. Finished games put their stack on a process-wide list
   and new games take one of the same size back (guard page in place; a fiber starts at the top of a stack whose old contents are
   irrelevant). NLE_STACK_POOL=0 disables. */
#include <pthread.h>
static pthread_mutex_t nle_stack_pool_mu = PTHREAD_MUTEX_INITIALIZER;
static fcontext_stack_t *nle_stack_pool;
static int nle_stack_pool_n, nle_stack_pool_cap;

static int
nle_stack_pool_on(void)
{
    return 1;
}

static fcontext_stack_t
nle_stack_get(size_t size)
{
    fcontext_stack_t s;
    int i;
    s.sptr = NULL; s.ssize = 0;
    if (nle_stack_pool_on()) {
        pthread_mutex_lock(&nle_stack_pool_mu);
        for (i = nle_stack_pool_n - 1; i >= 0; i--)
            if (nle_stack_pool[i].ssize == size) { s = nle_stack_pool[i]; nle_stack_pool[i] = nle_stack_pool[--nle_stack_pool_n]; break; }
        pthread_mutex_unlock(&nle_stack_pool_mu);
        if (s.sptr)
            return s;
    }
    return create_fcontext_stack(size);
}

static void
nle_stack_put(fcontext_stack_t *s)
{
    if (!s->sptr)
        return;
    if (nle_stack_pool_on()) {
        pthread_mutex_lock(&nle_stack_pool_mu);
        if (nle_stack_pool_n == nle_stack_pool_cap) {
            int cap = nle_stack_pool_cap ? 2 * nle_stack_pool_cap : 256;
            fcontext_stack_t *np = (fcontext_stack_t *) realloc(nle_stack_pool, (size_t) cap * sizeof *np);
            if (np) { nle_stack_pool = np; nle_stack_pool_cap = cap; }
        }
        if (nle_stack_pool_n < nle_stack_pool_cap) {
            nle_stack_pool[nle_stack_pool_n++] = *s;
            pthread_mutex_unlock(&nle_stack_pool_mu);
            s->sptr = NULL; s->ssize = 0;
            return;
        }
        pthread_mutex_unlock(&nle_stack_pool_mu);
    }
    destroy_fcontext_stack(s);
}

extern int unixmain(int, char **);

signed char
vt_char_color_extract(TMTCHAR *c)
{
    /* We pick out the colors in the enum tmt_color_t. These match the order
     * found standard in IBM color graphics, and are the same order as those
     * found in src/color.h.  */

    /* TODO: We no longer need *signed* chars. Let's change the dtype of
     * tty_chars when we change the API next. */

    signed char color;

    if (c->a.fg == TMT_COLOR_DEFAULT) {
        /* Need to make a choice for default color. To stay compatible with
           NetHack, choose black for the "null glyph", gray otherwise. */
        color = (c->c == ' ') ? CLR_BLACK : CLR_GRAY; /* 0 or 7 */
    } else if (c->a.fg < TMT_COLOR_MAX) {
        color = c->a.fg - TMT_COLOR_BLACK + CLR_BLACK; /* TMT color offset. */
        if (c->a.bold) {
            color |= BRIGHT;
        }
    } else {
        fprintf(stderr, "Illegal color %d\n", (int) c->a.fg);
        color = CLR_GRAY;
    }

    /* The above is 0..15. For "reverse" colors (bg/fg swap), let's
     * use 16..31. */
    if (c->a.reverse) {
        color += CLR_MAX;
    }
    return color;
}

void
nle_vt_callback(tmt_msg_t m, TMT *vt, const void *a, void *p)
{
    const TMTSCREEN *s = tmt_screen(vt);
    const TMTPOINT *cur = tmt_cursor(vt);

    nle_ctx_t *nle = (nle_ctx_t *) p;
    if (!nle || !nle->observation) {
        return;
    }

    switch (m) {
    case TMT_MSG_BELL:
        break;

    case TMT_MSG_UPDATE:
        for (size_t r = 0; r < s->nline; r++) {
            if (s->lines[r]->dirty) {
                for (size_t c = 0; c < s->ncol; c++) {
                    size_t offset = (r * NLE_TERM_CO) + c;
                    TMTCHAR *tmt_c = &(s->lines[r]->chars[c]);

                    if (nle->observation->tty_chars) {
                        nle->observation->tty_chars[offset] = tmt_c->c;
                    }

                    if (nle->observation->tty_colors) {
                        nle->observation->tty_colors[offset] =
                            vt_char_color_extract(tmt_c);
                    }
                }
            }
        }
        tmt_clean(vt);
        break;

    case TMT_MSG_ANSWER:
        break;

    case TMT_MSG_MOVED:
        if (nle->observation->tty_cursor) {
            /* cast from size_t is safe from overflow, since r,c < 256 */
            nle->observation->tty_cursor[0] = (unsigned char) cur->r;
            nle->observation->tty_cursor[1] = (unsigned char) cur->c;
        }
        break;

    case TMT_MSG_CURSOR:
        break;
    }
}

/* nle_prefetch: warm the next game's hot lines while the current game steps (the trainer's scheduler and ckbench know which
   game runs next). No semantic effect. v1: hero block, core RNG, the hero's level columns, the movers' monster structs. */
void
nle_prefetch(nle_ctx_t *nle)
{
    struct nh_ctx *c = (struct nh_ctx *) nle->nh;
    const char *p, *e;
    int x, x0, x1, i;
    static int mask = -1; /* NLE_PREFETCH_MASK: 1 hero block, 2 core RNG, 4 level columns around the hero, 8 movers' monster structs, 16 inventory head, 32 RNG r[] from the cursor only */
    mask = 31;
    if (!c) return;
    if (mask & 1) for (p = (const char *) &c->g_u, e = (const char *) &c->g_context + sizeof c->g_context; p < e; p += 64) __builtin_prefetch(p, 0, 2);
    if (mask & 2) for (p = (const char *) &c->g_rnd_c_rng_state[0], e = p + sizeof c->g_rnd_c_rng_state[0]; p < e; p += 64) __builtin_prefetch(p, 0, 2);
    if (mask & 32) { unsigned n = c->g_rnd_c_rng_state[0].n; if (n > 256) n = 256; for (p = (const char *) &c->g_rnd_c_rng_state[0].r[0], e = (const char *) &c->g_rnd_c_rng_state[0].r[n]; p < e; p += 64) __builtin_prefetch(p, 0, 2); }
    x0 = c->g_u.ux - 4; x1 = c->g_u.ux + 4; if (x0 < 1) x0 = 1; if (x1 > COLNO - 1) x1 = COLNO - 1;
    if (mask & 4) for (x = x0; x <= x1; x++) {
        for (p = (const char *) &c->g_level.locations[x][0], e = p + sizeof c->g_level.locations[x]; p < e; p += 64) __builtin_prefetch(p, 0, 2);
    }
    if (mask & 8) {
        if (c->g_nh_movers_valid) {
            for (i = 0; i < c->g_nh_movers_n && i < 128; i++) { const char *m = (const char *) c->g_nh_movers[i]; if (m) { __builtin_prefetch(m, 0, 2); __builtin_prefetch(m + 64, 0, 2); __builtin_prefetch(m + 128, 0, 2); } }
        } else if (c->g_level.monlist) { __builtin_prefetch(c->g_level.monlist, 0, 2); }
    }
    if ((mask & 16) && c->g_invent) __builtin_prefetch(c->g_invent, 0, 2);
}


_Static_assert(offsetof(nle_ctx_t, stack) <= 64, "nle_ctx_t's every-step fields fit one line");

void
nle_uname_made(void)
{
    if (current_nle_ctx)
        current_nle_ctx->uname_made = 1;
}

boolean
nle_uname_any(void)
{
    return !current_nle_ctx || current_nle_ctx->uname_made;
}

nle_ctx_t *
init_nle(FILE *ttyrec, nle_obs *obs)
{
    /* calloc, not malloc: the struct carries per-env game-visible state
     * (rl_in_yn_function, rl_instance, ...) that stock kept in zero-init
     * statics; garbage here becomes garbage in the misc[] observation and
     * in winrl branches. */
    /* fast-nle: everything but outbuf (read only below outbuf_write_ptr) and settings is zeroed; nle_start copies settings in
       before anything reads it */
    nle_ctx_t *nle;
    if (posix_memalign((void **) &nle, 64, sizeof *nle))
        nle = NULL;
#pragma push_macro("settings")
#undef settings
    _Static_assert(offsetof(nle_ctx_t, settings) - offsetof(nle_ctx_t, outbuf) - sizeof nle->outbuf < _Alignof(nle_settings),
                   "settings follows outbuf");
    memset(nle, 0, offsetof(nle_ctx_t, outbuf));
    memset((char *) nle + offsetof(nle_ctx_t, settings) + sizeof(nle_settings), 0,
           sizeof(nle_ctx_t) - offsetof(nle_ctx_t, settings) - sizeof(nle_settings));
#pragma pop_macro("settings")

    /* fast-nle: allocate this env's migrated game state and anchor the
     * context pointer before any game code can run. */
    nle->nh = nh_ctx_new();
    assert(nle->nh);
    nh_cur = nle->nh;
    { static int nh_ctx_counter; nh_ctx_serial = nh_ctx_counter++; }

    /* Seed the per-env save/restore codec tables (they hold function
     * pointers, so they can't be zero-init or memcpy templates; the
     * helpers live in save.c / restore.c to reach the static codecs). */
    {
        extern void NDECL(nle_restoreprocs_init);
        extern void NDECL(nle_saveprocs_init);
        nle_restoreprocs_init();
        nle_saveprocs_init();
    }

    /* Set CO and LI to control ttyrec output size (used by tmt_open below).
     * They live in the migrated tc_gbl_data, so this cannot happen before
     * the ctx exists — it used to be done at the top of nle_start. */
    CO = NLE_TERM_CO;
    LI = NLE_TERM_LI;

    nle->ttyrec = ttyrec;
    nle->has_ttyrec = ttyrec != NULL;

#ifdef NLE_BZ2_TTYRECS
    if (nle->ttyrec) {
        int bzerror;
        nle->ttyrec_bz2 = BZ2_bzWriteOpen(&bzerror, ttyrec, 9, 0, 0);
        assert(bzerror == BZ_OK);
    }
#endif

    nle->observation = obs;
    nle->tty_emit =
        (ttyrec != NULL)
        || (obs && (obs->tty_chars || obs->tty_colors || obs->tty_cursor));

    /* The vterminal only consumes bytes when a tty_* obs is bound or a
     * ttyrec is recorded (see nle_write's gate); its 24x80 attributed
     * screen was ~22% of all LL write misses per episode at 341 envs.
     * Create it lazily on first use instead. */
    nle->vterminal = NULL;
    if (nle->tty_emit) {
        TMT *vterminal = tmt_open(LI, CO, nle_vt_callback, nle, NULL, true);
        assert(vterminal);
        nle->vterminal = vterminal;
    }

    nle->outbuf_write_ptr = nle->outbuf;
    nle->outbuf_write_end = nle->outbuf + sizeof(nle->outbuf);

    return nle;
}

/* settings: per-env field on nle_ctx_t (accessor in nle.h) */

/* The NLE-layer per-env pointer, thread-local like nh_cur so a thread
 * pool can step any env from any thread. macOS caveat: __thread in a
 * dylib blocks dlclose() unloading (per-env leak under the Python
 * dlopen-copy model on dev boxes; the Linux target is unaffected). */
NH_THREAD_LOCAL nle_ctx_t *current_nle_ctx;

void __attribute__((noinline))
nh_inv_touched(void)
{
    if (current_nle_ctx)
        current_nle_ctx->obs_cache.inv_dirty = 1;
}

/* TODO: Consider copying the relevant parts of main() in unixmain.c. */
void
mainloop(fcontext_transfer_t ctx_transfer)
{
    current_nle_ctx->returncontext = ctx_transfer.ctx;
    PH_GAME_START();
#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__)
    /* ASan isn't happy with fcontext's assembly.
     * See: https://bugs.llvm.org/show_bug.cgi?id=27627 and
     * https://github.com/boostorg/coroutine/issues/30#issuecomment-325578344
     * TODO: I don't understand why __sanitizer_(start/finish)_switch_fiber
     * doesn't work here.
     */
    fcontext_stack_t *stack = &current_nle_ctx->stack;
    ASAN_UNPOISON_MEMORY_REGION((char *) stack->sptr - stack->ssize,
                                stack->ssize);
#endif

    int len = strnlen(settings.hackdir, sizeof(settings.hackdir));

    if (len >= sizeof(settings.hackdir) - 1) {
        error("HACKDIR too long");
        return;
    }
    if (settings.hackdir[len - 1] != '/') {
        settings.hackdir[len] = '/';
        settings.hackdir[len + 1] = '\0';
    } else {
        settings.hackdir[len] = '\0';
    }

    char *vardir = settings.hackdir;
    len = strnlen(settings.vardir, sizeof(settings.vardir));
    if (len) {
        if (len >= sizeof(settings.vardir) - 1) {
            error("vardir too long");
            return;
        }
        if (settings.vardir[len - 1] != '/')
            settings.vardir[len] = '/', settings.vardir[len + 1] = '\0';
        vardir = settings.vardir;
    }
    char *scoreprefix = (settings.scoreprefix[0] != '\0')
                            ? settings.scoreprefix
                            : vardir;
    fqn_prefix[SYSCONFPREFIX] = settings.hackdir;
    fqn_prefix[CONFIGPREFIX] = settings.hackdir;
    fqn_prefix[HACKPREFIX] = settings.hackdir;
    fqn_prefix[SAVEPREFIX] = vardir;
    fqn_prefix[LEVELPREFIX] = vardir;
    fqn_prefix[BONESPREFIX] = vardir;
    fqn_prefix[SCOREPREFIX] = scoreprefix;
    fqn_prefix[LOCKPREFIX] = vardir;
    fqn_prefix[TROUBLEPREFIX] = vardir;
    fqn_prefix[DATAPREFIX] = settings.hackdir;

    char *argv[1] = { "nethack" };

    unixmain(1, argv);
}

boolean
write_ttyrec_data(void *buf, int length)
{
    nle_ctx_t *nle = current_nle_ctx;
#ifdef NLE_BZ2_TTYRECS
    int bzerror;
    BZ2_bzWrite(&bzerror, nle->ttyrec_bz2, buf, length);
    assert(bzerror == BZ_OK);
#else
    size_t w = fwrite(buf, 1, length, nle->ttyrec); /* not inside assert: release builds (NDEBUG) drop the call */

    assert(w == (size_t) length);
    (void) w;
#endif
    return TRUE;
}

boolean
write_ttyrec_header(int length, unsigned char channel)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);

    int buffer[3];
    buffer[0] = tv.tv_sec;
    buffer[1] = tv.tv_usec;
    buffer[2] = length;

    /* Assumes little endianness */
    write_ttyrec_data(buffer, 3 * sizeof(int));
    write_ttyrec_data(&channel, 1);

    return TRUE;
}

int nle_fflush(FILE *stream);

/* settings.show_stopped (win/tty/wintty.c tty_show_stopped): what the tty port draws between steps 0 and 2 goes to the
   recording alone, never to the terminal the tty observations read. 0: the output so far goes out as ever. 1: what was
   drawn is one record, and a channel 3 record follows it, where a player would have dismissed the --More--. 2: what was
   drawn since is one record */
void
nle_rec_only(int step)
{
    nle_ctx_t *nle = current_nle_ctx;
    char key = ' ';

    nle_fflush(stdout);
    nle->rec_only = step < 2;
    if (step == 1) {
        write_ttyrec_header(1, 3);
        write_ttyrec_data(&key, 1);
    }
}

/* win/tty only calls fflush(stdout). */
int
nle_fflush(FILE *stream)
{
    /* Only act on fflush(stdout). */
    if (stream != stdout) {
        fprintf(stderr,
                "Warning: nle_flush called with unexpected FILE pointer %p ",
                stream);
        return fflush(stream);
    }
    nle_ctx_t *nle = current_nle_ctx;

    ssize_t length = nle->outbuf_write_ptr - nle->outbuf;
    if (length == 0)
        return 0;

    if (nle->ttyrec) {
        write_ttyrec_header(length, 0);
        write_ttyrec_data(nle->outbuf, length);
    }

    nle_obs *obs = nle->observation;
    if (!nle->rec_only && (obs->tty_chars || obs->tty_colors || obs->tty_cursor)) {
        if (!nle->vterminal) { /* tty obs bound mid-game: stock's terminal, opened at init, drew its blank screen into no buffer */
            nle_obs none;

            memset(&none, 0, sizeof none);
            nle->observation = &none;
            nle->vterminal = tmt_open(LI, CO, nle_vt_callback, nle, NULL, true);
            nle->observation = obs;
            assert(nle->vterminal);
        }
        tmt_write(nle->vterminal, nle->outbuf, length);
    }
    nle->outbuf_write_ptr = nle->outbuf;

#ifdef NLE_BZ2_TTYRECS
    return 0;
#else
    return nle->ttyrec ? fflush(nle->ttyrec) : 0;
#endif
}

/*
 * NetHack prints most of its output via putchar. We do our
 * own buffering.
 */
int
nle_putchar(int c)
{
    nle_ctx_t *nle = current_nle_ctx;
    /* No tty obs bound and no ttyrec: the bytes would be dropped at
     * nle_fflush anyway — skip the buffer write path entirely. Most
     * emitters are gated upstream at xputc/xputs via ttyDisplay->nle_emit;
     * this is the backstop for direct putchar overrides. */
    if (!nle->tty_emit)
        return c;
    if (nle->outbuf_write_ptr >= nle->outbuf_write_end) {
        nle_fflush(stdout);
    }
    *nle->outbuf_write_ptr++ = c;
    return c;
}

/*
 * Used in place of xputs from termcap.c. Not using
 * the tputs padding logic from tclib.c.
 */
void
nle_xputs(const char *str)
{
    int c;
    const char *p = str;

    if (!p || !*p)
        return;

    nle_ctx_t *nle = current_nle_ctx;
    if (nle && !nle->tty_emit)
        return;

    while ((c = *p++) != '\0') {
        nle_putchar(c);
    }
}

/* For win/tty: the bound observation asks for the glyph plane alone (no mapped arrays or descriptions). */
int
nle_obs_glyph_only(void)
{
    const nle_obs *o = current_nle_ctx ? current_nle_ctx->observation : NULL;

    return o && !o->chars && !o->colors && !o->specials && !o->screen_descriptions;
}

/* For win/tty to cache on ttyDisplay: whether escape bytes are consumed. */
int
nle_wants_tty_output(void)
{
    nle_ctx_t *nle = current_nle_ctx;
    return nle ? nle->tty_emit : 1;
}

/*
 * puts seems to be called only by tty_raw_print and tty_raw_print_bold.
 * We could probably override this in winrl instead.
 */
int
nle_puts(const char *str)
{
    if (!*str) /* At exit, an empty string gets printed in tty_raw_print. */
        return 0;

    int val = fputs(str, stdout);
    putc('\n', stdout); /* puts includes a newline, fputs doesn't */
    return val;
}

/* Necessary for initial observation struct. */
nle_obs *
nle_get_obs()
{
    return current_nle_ctx->observation;
}

void *
nle_yield(void *notdone)
{
    nle_fflush(stdout);
    /* Capture the ctx VALUE before suspending: the env resumed after the
     * jump is by definition this same env, but the thread may differ —
     * re-reading current_nle_ctx after the jump through a TLS address the
     * compiler cached pre-jump would hit the OLD thread's slot (whatever
     * env it moved on to). The value is stable; the slot is not. */
    nle_ctx_t *nle = current_nle_ctx;
    PH_PAUSE();
    fcontext_transfer_t t = jump_fcontext(nle->returncontext, notdone);
    PH_RESUME();
#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__)
    fcontext_stack_t *stack = &nle->stack;
    ASAN_UNPOISON_MEMORY_REGION((char *) stack->sptr - stack->ssize,
                                stack->ssize);
#endif

    /* Unconditional: the guard skipped this on the final yield, so a game
       resumed after death (stray key from a multi-key macro) would yield
       through a stale record into recycled stack memory (#GP in
       jump_fcontext's ldmxcsr). The resumed-after-done case is exactly
       when the fresh record matters. */
    nle->returncontext = t.ctx;

    return t.data;
}

void
nethack_exit(int status)
{
    (void) status;
    nle_yield(NULL);
}

/* Called in really_done() in end.c to get "how". */
void
nle_done(int how)
{
    nle_ctx_t *nle = current_nle_ctx;
    if (nle->observation->internal) {
        /* killer identity for death logging; slots 9,10 are never touched
           by fill_obs. name_to_mon on the killer string: monster deaths
           store their article-free name (KILLED_BY_AN), everything else
           parses to NON_PM. */
        int mnum = (how == DIED) ? name_to_mon(killer.name) : NON_PM;
        nle->observation->internal[9] = mnum + 1; /* 0 = not a monster */
        nle->observation->internal[10] = mnum >= 0 ? mons[mnum].mlevel : 0;
    }
    nle->observation->how_done = how;
}

char *
nle_ttyrecname()
{
    return settings.ttyrecname;
}

int
nle_spawn_monsters()
{
    return current_nle_ctx->spawn_monsters;
}

int
nle_underfoot_glyphs()
{
    return current_nle_ctx->underfoot_glyphs;
}

char *
nle_getenv(const char *name)
{
    if (strcmp(name, "TERM") == 0) {
        return "ansi";
    }
    if (strcmp(name, "NETHACKOPTIONS") == 0) {
        return settings.options;
    }
    /* Don't return anything for "SHOPTYPE" or "SPLEVTYPE". */
    return (char *) 0;
}

FILE *
nle_fopen_wizkit_file()
{
    size_t len = strnlen(settings.wizkit, sizeof(settings.wizkit));
    if (!len) {
        return (FILE *) 0;
    }
    return fmemopen(settings.wizkit, len, "r");
}

/* fast-nle: the settings are 52 KB of mostly empty string buffers, read only as C strings: copy each through its terminator
   (or whole when unterminated) and the scalars, not the whole struct */
static void
nle_settings_copy(nle_settings *d, const nle_settings *s)
{
#define NLE_SET_STR(f)                                                    \
    do {                                                                  \
        size_t n_ = strnlen(s->f, sizeof s->f);                           \
        memcpy(d->f, s->f, n_ < sizeof s->f ? n_ + 1 : n_);               \
    } while (0)
    _Static_assert(offsetof(nle_settings, version) + sizeof(int) + sizeof(unsigned long) > sizeof(nle_settings)
                       && offsetof(nle_settings, version) > offsetof(nle_settings, vardir)
                       && offsetof(nle_settings, vardir) > offsetof(nle_settings, vardir_owned)
                       && offsetof(nle_settings, vardir_owned) > offsetof(nle_settings, true_glyphs)
                       && offsetof(nle_settings, true_glyphs) > offsetof(nle_settings, skip_gamelogs)
                       && offsetof(nle_settings, skip_gamelogs) > offsetof(nle_settings, time_seed_is_set)
                       && offsetof(nle_settings, time_seed) > offsetof(nle_settings, show_stopped)
                       && offsetof(nle_settings, show_stopped) > offsetof(nle_settings, fix_moon_phase)
                       && offsetof(nle_settings, initial_seeds) + sizeof(nle_seeds_init_t) <= offsetof(nle_settings, fix_moon_phase),
                   "nle_settings changed: update nle_settings_copy");
    NLE_SET_STR(hackdir);
    NLE_SET_STR(scoreprefix);
    NLE_SET_STR(options);
    NLE_SET_STR(wizkit);
    NLE_SET_STR(ttyrecname);
    NLE_SET_STR(vardir);
#undef NLE_SET_STR
    d->spawn_monsters = s->spawn_monsters;
    d->underfoot_glyphs = s->underfoot_glyphs;
    d->initial_seeds = s->initial_seeds;
    d->fix_moon_phase = s->fix_moon_phase;
    d->show_stopped = s->show_stopped;
    d->time_seed = s->time_seed;
    d->time_seed_is_set = s->time_seed_is_set;
    d->skip_gamelogs = s->skip_gamelogs;
    d->true_glyphs = s->true_glyphs;
    d->vardir_owned = s->vardir_owned;
    d->version = s->version;
}

/* the game plays NetHack 3.6.7 (nle_settings.version) */
boolean
nh_v367(void)
{
    return current_nle_ctx && settings.version == 367;
}

nle_ctx_t *
nle_start(nle_obs *obs, FILE *ttyrec, nle_settings *settings_p)
{
    /* CO/LI setup moved into init_nle: they live in the migrated
     * tc_gbl_data and need the ctx allocated first. */
    nle_ctx_t *nle = init_nle(ttyrec, obs);

    /* Anchor the ctx BEFORE the settings copy: `settings` is a per-env
     * field reached through current_nle_ctx now. */
    current_nle_ctx = nle;
    nle_settings_copy(&settings, settings_p);
    if (settings.options[0] != '@' && settings.options[0] != '/' && settings.options[0] != '\\') {
        extern unsigned nle_options_id(nle_ctx_t *);

        (void) nle_options_id(nle);
    }
    nle->obs_cache.strs_gap = !obs->inv_strs;
    nle->spawn_monsters = settings.spawn_monsters != 0; /* stock tests the int */
    if (nle->has_ttyrec && settings.show_stopped)
        nle->has_ttyrec = 2;
    nle->underfoot_glyphs = (char) settings.underfoot_glyphs;

    /* Initialise the level generation RNG */
    nle_init_lgen_rng();

    nle->stack = nle_stack_get(effective_stack_size());
    nle->generatorcontext =
        make_fcontext(nle->stack.sptr, nle->stack.ssize, mainloop);

    current_nle_ctx = nle;
    fcontext_transfer_t t = jump_fcontext(nle->generatorcontext, NULL);
    nle->generatorcontext = t.ctx;
    nle->done = (t.data == NULL);
    obs->done = nle->done;
    settings.initial_seeds.use_init_seeds = false; /* as stock: later reseeds take sys_random_seed() */
    {
        extern int nh_cmd_share(void);

        nh_cur = (struct nh_ctx *) nle->nh;
        if (!nle->cmd_shared) /* set already when the slot kept its Cmd and no option rewrote it */
            nle->cmd_shared = (char) nh_cmd_share(); /* the options have built this game's Cmd */
    }

    if (nle->ttyrec) {
        if (obs->blstats) {
            /* See comment in `nle_step`. We record the score in line with
             * the state to ensure s,r -> a -> s', r'. These lines ensure
             * we don't skip the first reward. */
            write_ttyrec_header(4, 2);
            write_ttyrec_data(&obs->blstats[9], 4);
        }
    }

    return nle;
}

/* 1 if the hero is inside a shop room (any tile, merchandise or not).
 * Public information: the shopkeeper greets the player on entry. */
int
nle_inside_shop(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int r;

    nh_cur = (struct nh_ctx *) nle->nh;
    r = inside_shop(u.ux, u.uy) ? 1 : 0;
    nh_cur = saved;
    return r;
}

/* while stock getpos waits for a key: 1 = a position is required (the env answers '@' '.', the hero's own square), 2 = ESC
   aborts (the env answers ESC); 0 otherwise, including at a --More-- raised inside getpos */
int
nle_in_getpos(nle_ctx_t *nle)
{
    return nle->rl_in_getpos;
}

/* Terrain glyph under the hero, ignoring any objects piled on it. The map
 * observation shows only the TOP item of a tile (underfoot_glyphs), so a
 * scroll dropped on a staircase hides the staircase; callers that gate on
 * terrain need this. Shuffling is irrelevant for cmap glyphs. Reads only. */
int
nle_terrain_underfoot(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int g;

    nh_cur = (struct nh_ctx *) nle->nh;
    g = back_to_glyph(u.ux, u.uy);
    nh_cur = saved;
    return g;
}

/* nle_shop_price for a square in_rooms may place in a shop */
static long __attribute__((noinline))
nle_shop_bill(void)
{
    struct obj *otmp;
    struct monst *shkp;
    long price = -1L;
    char rno;
    boolean sur;

    rno = *in_rooms(u.ux, u.uy, SHOPBASE);
    shkp = rno >= ROOMOFFSET ? rooms[rno - ROOMOFFSET].resident : 0;
    /* shop_keeper() riles or pacifies to match the anger; an angry one
       quotes nothing and a peaceful one quotes without its stale surcharge */
    if (!shkp || !has_eshk(shkp) || !shkp->mpeaceful)
        return price;
    sur = ESHK(shkp)->surcharge;
    ESHK(shkp)->surcharge = FALSE;
    if (shop_object(u.ux, u.uy) != 0) {
        /* PICKUP takes the WHOLE pile (select-all), so the caller needs the
         * total bill, not the price of whichever item happens to be on top. */
        price = 0L;
        for (otmp = level.objs[u.ux][u.uy]; otmp; otmp = otmp->nexthere) {
            int nochrg = -1;
            long cost;
            if (otmp->oclass == COIN_CLASS)
                continue;
            cost = get_cost_of_shop_item(otmp, &nochrg);
            if (nochrg == 0)
                price += cost;
        }
    }
    ESHK(shkp)->surcharge = sur;
    return price;
}

/* Shop state under the hero: -1 not standing on shop goods, otherwise the
 * asking price of the unpaid item there (0 if it carries no charge). The
 * shopkeeper quotes this to the player on arrival, so it is public
 * information, not a peek at hidden state. Reads only; no RNG. */
long
nle_shop_price(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    long price = -1L;
    int rno;

    nh_cur = (struct nh_ctx *) nle->nh;
    rno = NH_TILE(u.ux, u.uy).roomno;
    /* in_rooms' one-room case: no room, or a room that is not a shop */
    if (rno != NO_ROOM && (rno < ROOMOFFSET || rooms[rno - ROOMOFFSET].rtype >= SHOPBASE))
        price = nle_shop_bill();
    nh_cur = saved;
    return price;
}

/* Tippable containers (chest/box/bag) on the hero's tile. Presence is
 * public (the container renders as its object glyph); known-empty and
 * known-locked are gated on cknown/lknown, which track what the HERO has
 * learned, so this leaks no hidden state. A tip of a locked box costs a
 * real turn for "It's locked." and sets lknown; kicking the lock open
 * clears olocked and the container counts again. Reads only; no RNG. */
/* Any FOOD_CLASS object in the pile on the hero's tile (corpses included).
 * Presence is public (pile renders as object glyphs). Reads only; no RNG. */
int
nle_food_underfoot(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *otmp;
    int n = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (otmp = level.objs[u.ux][u.uy]; otmp; otmp = otmp->nexthere)
        if (otmp->oclass == FOOD_CLASS) { n = 1; break; }
    nh_cur = saved;
    return n;
}


/* Player-knowable INTRINSIC properties as a bitfield: corpse-gained ones are
 * announced by the game ("You feel healthy"), race/role/level ones are
 * documented. Intrinsic sources only (H*), never extrinsic (E*): an
 * unidentified ring's effect would be a leak. Reads only; no RNG. */
int
nle_intrinsics(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int b = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (HPoison_resistance) b |= 1;
    if (HFire_resistance) b |= 2;
    if (HCold_resistance) b |= 4;
    if (HSleep_resistance) b |= 8;
    if (HShock_resistance) b |= 16;
    if (HTelepat) b |= 32;
    if (HSee_invisible) b |= 64;
    if (HFast) b |= 128;
    nh_cur = saved;
    return b;
}

/* Properties the player knows the hero has, 32 bits: an intrinsic (H*, as nle_intrinsics) or an extrinsic whose every
 * source the player can name: a worn or wielded item in a slot the property comes from has an identified type or is an
 * artifact the hero has seen, as enlightenment's cause_known (an unidentified ring's effect stays hidden). Bits 0-7 are
 * nle_intrinsics' properties; 26 is "very fast" (timed or extrinsic speed). Blocked properties read 0. Reads only. */
static const int nle_kprop[32] = {
    POISON_RES, FIRE_RES, COLD_RES, SLEEP_RES, SHOCK_RES, TELEPAT, SEE_INVIS, FAST,
    DISINT_RES, STONE_RES, ACID_RES, DRAIN_RES, REFLECTING, ANTIMAGIC, FREE_ACTION, TELEPORT_CONTROL,
    TELEPORT, POLYMORPH_CONTROL, POLYMORPH, REGENERATION, STEALTH, INVIS, SLOW_DIGESTION, CONFLICT,
    AGGRAVATE_MONSTER, HUNGER, FAST, WWALKING, MAGICAL_BREATHING, LIFESAVED, HALF_SPDAM, HALF_PHDAM
};

STATIC_OVL boolean
nle_ext_known(long e)
{
    struct obj *o;

    for (o = invent; o; o = o->nobj)
        if (o->dknown && ((o->oartifact && (e & (W_ART | W_ARTI)))
                          || ((o->owornmask & e & ~(W_ART | W_ARTI)) && (o->oartifact || objects[o->otyp].oc_name_known))))
            return TRUE;
    return FALSE;
}

/* allmain's moveloop, each time the hero's command or occupation step took time */
void
nle_note_move(void)
{
    if (current_nle_ctx)
        current_nle_ctx->moves_used++;
}

/* moves the hero has spent so far in this game: unchanged across a command means it was refused or cancelled */
long
nle_moves_used(nle_ctx_t *nle)
{
    return nle->moves_used;
}

int
nle_known_props(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    unsigned b = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (int i = 0; i < 32; i++) {
        struct prop *pr = &u.uprops[nle_kprop[i]];
        if (pr->blocked)
            continue;
        if (i == 26 ? (pr->intrinsic & TIMEOUT) || (pr->extrinsic && nle_ext_known(pr->extrinsic))
                    : pr->intrinsic || (pr->extrinsic && nle_ext_known(pr->extrinsic)))
            b |= 1U << i;
    }
    nh_cur = saved;
    return (int) b;
}

/* Which special level the hero currently stands on, as a bitfield.
 * Engine-truth topology (player-knowable once you are there). Reads only. */
int
nle_special_level(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int b = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (Is_medusa_level(&u.uz)) b |= 1;
    if (Is_stronghold(&u.uz)) b |= 2;   /* the Castle */
    if (In_sokoban(&u.uz)) b |= 4;
    if (In_mines(&u.uz)) b |= 8;
    if (Is_valley(&u.uz)) b |= 16;
    if (In_hell(&u.uz)) b |= 32;        /* Gehennom */
    {
        s_level *mt = find_level("minetn");
        if (mt && on_level(&u.uz, &mt->dlevel)) b |= 64; /* Minetown */
    }
    nh_cur = saved;
    return b;
}

/* The route facts a waypoint plan needs: the main-dungeon depth of the Mines branch stairs and Minetown's depth (-1 none).
 * Topology the player learns by going there; reads only. */
void
nle_route_info(nle_ctx_t *nle, int *mines_fork, int *minetown)
{
    struct nh_ctx *saved = nh_cur;
    s_level *mt;

    nh_cur = (struct nh_ctx *) nle->nh;
    *mines_fork = dungeons[mines_dnum].depth_start - 1;
    mt = find_level("minetn");
    *minetown = mt ? depth(&mt->dlevel) : -1;
    nh_cur = saved;
}

/* Total monsters vanquished this game (the end-of-game list): sum of
 * mvitals[].died. Includes deaths to traps/conflict like the real tally.
 * Reads only; no RNG. */
int
nle_vanquished(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int i, total = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (i = 0; i < NUMMONS; i++)
        total += (int) mvitals[i].died;
    nh_cur = saved;
    return total;
}

/* AC granted by the protection spell (u.uspellprot); decays on its own
 * clock. Reads only; no RNG. */
int
nle_spellprot(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int n;

    nh_cur = (struct nh_ctx *) nle->nh;
    n = (int) u.uspellprot;
    nh_cur = saved;
    return n;
}

/* 1 when '>' would take the hero down here without stairs: a trap door or hole the hero has seen under it, on a level one
   can fall through (dodown's plunge, do.c). Reads only; no RNG. */
int
nle_hole_underfoot(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    struct trap *t;
    int r;

    nh_cur = (struct nh_ctx *) nle->nh;
    t = t_at(u.ux, u.uy);
    r = t && t->tseen && is_hole(t->ttyp) && Can_fall_thru(&u.uz) && !u.uswallow && !u.ustuck;
    nh_cur = saved;
    return r;
}

/* PufferHack app tokens: the shuffled-appearance slots (o_init.c obj_shuffle_range: helmets, cloaks, gloves, boots, rings,
   amulets, potions, scrolls, spellbooks, wands, in that order), numbered 0..NLE_APP_N-1; -1 for any other type */
#define NLE_APP_BASE 5977 /* MAX_GLYPH + 1 */
extern int nle_shuffled_glyph_c(int glyph); /* winrl.cc */
#define NLE_APP_N 189
int
nle_app_index(int otyp)
{
    /* obj_shuffle_range's groups as constants (no shared table: games run on several threads) */
    static const short lo[] = { HELMET, CLOAK_OF_PROTECTION, LEATHER_GLOVES, SPEED_BOOTS, RIN_ADORNMENT, AMULET_OF_ESP,
                                POT_GAIN_ABILITY, SCR_ENCHANT_ARMOR, SPE_DIG, WAN_LIGHT },
                       hi[] = { HELM_OF_TELEPATHY, CLOAK_OF_DISPLACEMENT, GAUNTLETS_OF_DEXTERITY, LEVITATION_BOOTS,
                                AMULET_OF_ESP - 1, FAKE_AMULET_OF_YENDOR - 1, POT_WATER - 1, SCR_BLANK_PAPER - 1,
                                SPE_BLANK_PAPER - 1, WAN_LIGHT + 26 };
    int k, n = 0;

    for (k = 0; k < SIZE(lo); n += hi[k] - lo[k] + 1, k++)
        if (otyp >= lo[k] && otyp <= hi[k])
            return n + otyp - lo[k];
    return -1;
}

/* the model's token for the object shown at map cell (x, y) (x 1..COLNO-1): an unidentified type of a shuffled class becomes
   NLE_APP_BASE + the index of the appearance it wears this game (never the id of an identified type); any other object its
   exported glyph (the true glyph when its type is known, else the canonical appearance). The hero's cell shows what is
   underfoot, as the exported map does. -1: no object shown there. Reads only; no RNG. */
int
nle_app_token(nle_ctx_t *nle, int x, int y)
{
    struct nh_ctx *saved = nh_cur;
    int g, otyp, slot, r = -1;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (x < 1 || x >= COLNO || y < 0 || y >= ROWNO) {
        nh_cur = saved;
        return -1;
    }
    if (x == u.ux && y == u.uy && nle_underfoot_glyphs() && !u.uswallow && !Blind && !Hallucination) {
        struct obj *under = NH_OBJS_AT(x, y);
        g = under ? obj_to_glyph(under, rn2_on_display_rng) : back_to_glyph(x, y);
    } else
        g = nle_port_glyph_at(x, y);
    if (!glyph_is_normal_object(g))
        g = NH_TILE(x, y).glyph; /* a monster or the hero on top: the object remembered there */
    if (glyph_is_normal_object(g)) {
        otyp = glyph_to_obj(g);
        slot = nle_shuffled_glyph_c(g) - GLYPH_OBJ_OFF;
        if (nle_ocg_known(otyp))
            r = g;
        else if (nle_app_index(slot) >= 0)
            r = NLE_APP_BASE + nle_app_index(slot);
        else
            r = GLYPH_OBJ_OFF + slot;
    }
    nh_cur = saved;
    return r;
}

/* Carried weight and capacity (inv_weight is relative to capacity in the
 * engine: it returns wc-adjusted; export both raw). Reads only; no RNG. */
extern int nle_shuffled_glyph_c(int glyph); /* winrl.cc: appearance (shuffled) glyph of a true-type glyph */
struct nh_vis_cache *
nh_vis_cache(void)
{
    struct nh_vis_cache *c = (struct nh_vis_cache *) nh_cur->nh_lazy[NH_VISCACHE_SLOT];

    if (!c) {
        c = (struct nh_vis_cache *) calloc(1, sizeof *c);
        nh_cur->nh_lazy[NH_VISCACHE_SLOT] = c;
    }
    return c;
}
void
nle_weight(nle_ctx_t *nle, int *wt, int *cap)
{
    struct nh_ctx *saved = nh_cur;

    nh_cur = (struct nh_ctx *) nle->nh;
    *cap = weight_cap_probe();
    if (nle->obs_cache.wt_valid) { /* computed by this step's observation fill, same state */
        *wt = nle->obs_cache.wt;
        nh_cur = saved;
        return;
    }
    {   /* public-obs convention: what a player can total from the inventory text --
           containers count empty (contents unseen), partly eaten food counts half */
        long w = 0;
        struct obj *otmp;
        for (otmp = invent; otmp; otmp = otmp->nobj) {
            long q = otmp->quan, base;
            if (otmp->oclass == COIN_CLASS) { w += (q + 50L) / 100L; continue; }
            if (otmp->otyp == CORPSE && otmp->corpsenm >= 0) base = mons[otmp->corpsenm].cwt;
            else {
                /* Public pricing (2026-09-12): the true type only while its name is displayed
                   (doname's dknown && oc_name_known); otherwise the appearance's canonical type,
                   the same object the inventory glyph shows.  Pricing every item by otyp leaked
                   the identity of unidentified boots, gloves, helmets and gray stones. */
                int typ = (otmp->dknown && objects[otmp->otyp].oc_name_known)
                              ? otmp->otyp
                              : glyph_to_obj(nle_shuffled_glyph_c(GLYPH_OBJ_OFF + otmp->otyp));
                base = object_defaults[typ].oc_weight;
            }
            base *= q;
            if (otmp->oeaten) base /= 2;
            w += base;
        }
        *wt = (int) w;
    }
    nh_cur = saved;
}

int
nle_container_at(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *otmp;
    int n = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (otmp = level.objs[u.ux][u.uy]; otmp; otmp = otmp->nexthere) {
        if (!Is_container(otmp))
            continue;
        if (otmp->cknown && !otmp->cobj)
            continue;   /* seen inside; it was/is empty */
        if (otmp->lknown && otmp->olocked)
            continue;   /* known locked: tip would waste the turn */
        n++;
    }
    nh_cur = saved;
    return n;
}

/* Slot-faithful spell summary with retention (sp_know turns, 0 = forgotten).
 * Slot index == cast menu letter. Interface-public; reads only; no RNG. */
int
nle_spells(nle, ids, levs, fails, knows, max)
nle_ctx_t *nle;
short *ids;
signed char *levs, *fails;
int *knows;
int max;
{
    struct nh_ctx *saved = nh_cur;
    int n;
    extern int nle_spell_summary();

    nh_cur = (struct nh_ctx *) nle->nh;
    n = nle_spell_summary(ids, levs, fails, knows, max);
    nh_cur = saved;
    return n;
}

/* ph_hero_dump (pufferhack.h) */
int
nle_hero_dump(nle, buf, cap)
nle_ctx_t *nle;
char *buf;
int cap;
{
    struct nh_ctx *saved = nh_cur;
    int n;

    nh_cur = (struct nh_ctx *) nle->nh;
    n = ph_build_dump(buf, cap);
    nh_cur = saved;
    return n;
}

/* 1 if the engine would refuse a cast for free before spell selection
 * (stun, chant, freehand, too-weak).  RL-mask gate; pure predicate. */
int
nle_cast_blocked(nle)
nle_ctx_t *nle;
{
    struct nh_ctx *saved = nh_cur;
    int r;
    extern int nle_cast_blocked_impl();

    nh_cur = (struct nh_ctx *) nle->nh;
    r = nle_cast_blocked_impl();
    nh_cur = saved;
    return r;
}

/* 1 if a peaceful or tame monster occupies (x,y). Farlook names attitude
 * for any monster the hero can see, so this is interface-public; callers
 * only query positions where a visible monster glyph exists. Reads only;
 * no RNG. */
int
nle_peaceful_at(nle_ctx_t *nle, int x, int y)
{
    struct nh_ctx *saved = nh_cur;
    struct monst *mtmp;
    int r = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (x >= 1 && x < COLNO && y >= 0 && y < ROWNO) {
        mtmp = m_at(x, y);
        if (mtmp && (mtmp->mpeaceful || mtmp->mtame))
            r = 1;
    }
    nh_cur = saved;
    return r;
}

/* Hazard bits for species i from mons[] attack tables: bit0 passive
 * counterattack, bit1 engulf, bit2 explosive, bit3 poisonous. Static per
 * species; used to generate NH_MON_HAZ. Reads only; no RNG. */
int
nle_mon_haz(nle_ctx_t *nle, int i)
{
    int a, h = 0;

    (void) nle;
    if (i < 0 || i >= NUMMONS)
        return 0;
    for (a = 0; a < NATTK; a++) {
        const struct attack *at = &mons[i].mattk[a];
        if (at->aatyp == AT_NONE && (at->damn || at->damd || at->adtyp == AD_STON))
            h |= 1;
        if (at->aatyp == AT_ENGL) h |= 2;
        if (at->aatyp == AT_BOOM || at->aatyp == AT_EXPL) h |= 4;
        if (at->adtyp == AD_DRST || at->adtyp == AD_DRDX || at->adtyp == AD_DRCO)
            h |= 8;
    }
    return h;
}

/* Engine-truth species name (mons[i].mname). Reads only. */
void
nle_mon_name(nle_ctx_t *nle, int i, char *buf, int n)
{
    (void) nle;
    buf[0] = '\0';
    if (i >= 0 && i < NUMMONS) {
        strncpy(buf, mons[i].mname, n - 1);
        buf[n - 1] = '\0';
    }
}

/* Inventory-lab targets: per-slot class/flag bytes (invent chain order,
 * matching the obs slot order) and summary ints. Reads only; no RNG. */
void
nle_inv_probe(nle_ctx_t *nle, unsigned char *slot_class,
              unsigned char *slot_flags, int *out)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *o;
    int i = 0, nweap = 0, nfood = 0, ncursed = 0, nunid = 0, upg = 0;
    int wsd = -1;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (uwep && uwep->oclass == WEAPON_CLASS)
        wsd = (int) object_defaults[uwep->otyp].oc_wsdam;
    for (o = invent; o && i < 55; o = o->nobj, i++) {
        int f = 0;
        slot_class[i] = (unsigned char) o->oclass;
        if (is_ammo(o)) f |= 1;
        if (o->oclass == WEAPON_CLASS
            && object_defaults[o->otyp].oc_skill >= P_BOW
            && object_defaults[o->otyp].oc_skill <= P_CROSSBOW) f |= 2;
        if (o->oclass == FOOD_CLASS) { f |= 4; nfood++; }
        if (o->oclass == WEAPON_CLASS) {
            f |= 8; nweap++;
            if (o != uwep && (int) object_defaults[o->otyp].oc_wsdam > wsd) upg = 1;
        }
        if (o == uwep) f |= 16;
        if (o->bknown && o->cursed) { f |= 32; ncursed++; }
        if (!objects[o->otyp].oc_name_known && !o->dknown) nunid++;
        slot_flags[i] = (unsigned char) f;
    }
    for (; i < 55; i++) { slot_class[i] = 255; slot_flags[i] = 0; }
    out[0] = nle_lnc_bits(nle); /* re-enters safely: saves/restores nh_cur */
    nh_cur = (struct nh_ctx *) nle->nh;
    out[1] = uwep ? (int) uwep->otyp : -1;
    out[2] = uwep ? (int) uwep->oclass : -1;
    out[3] = upg;
    out[4] = nweap; out[5] = nfood; out[6] = ncursed; out[7] = nunid;
    nh_cur = saved;
}

/* Trunk-probe targets: prayer counter, lycanthropy, youngest corpse age at
 * the hero's cell, sickness timer. Reads only; no RNG. */
void
nle_probe_state(nle_ctx_t *nle, int *out)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *o;
    int cage = -1;

    nh_cur = (struct nh_ctx *) nle->nh;
    out[0] = (int) u.ublesscnt;
    out[1] = (int) u.ulycn; /* -1 = no lycanthropy */
    for (o = level.objs[u.ux][u.uy]; o; o = o->nexthere)
        if (o->otyp == CORPSE) {
            int a = (int) (monstermoves - o->age);
            if (cage < 0 || a < cage)
                cage = a;
        }
    out[2] = cage; /* -1 = no corpse underfoot */
    out[3] = Sick ? (int) (u.uprops[SICK].intrinsic & TIMEOUT) : 0;
    nh_cur = saved;
}

/* Copy the last death's killer string (killer.name at really_done time).
 * Reads only; valid after a terminal step. */
void
nle_killer_name(nle_ctx_t *nle, char *buf, int n)
{
    struct nh_ctx *saved = nh_cur;

    nh_cur = (struct nh_ctx *) nle->nh;
    strncpy(buf, killer.name, n - 1);
    buf[n - 1] = '\0';
    nh_cur = saved;
}

/* Classify the inventory item at position idx (invent chain order) for a
 * throw: 0 = no item, 1 = not ammo, 2 = ammo without its wielded launcher,
 * 3 = ammo matching the wielded launcher (a real "fire"). Reads only. */
int
nle_throw_kind(nle_ctx_t *nle, int idx)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *o;
    int i = 0, r = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (o = invent; o && i < idx; o = o->nobj, i++)
        ;
    if (o)
        r = !is_ammo(o) ? 1
            : (uwep && ammo_and_launcher(o, uwep)) ? 3 : 2;
    nh_cur = saved;
    return r;
}

/* Launcher/ammo readiness bits from the hero's own inventory (all
 * hero-known): bit0 = some (launcher, matching ammo) pair carried,
 * bit1 = wielding a launcher, bit2 = wielding a launcher with matching
 * ammo carried. Reads only; no RNG. */
/* Kit-census helpers (read-only, no RNG). Wielded-item class:
 * 0 none/bare, 1 launcher, 2 melee weapon (incl. weptools), 3 ammo/missile
 * (bad-wield), 4 other non-weapon. */
int
nle_wield_class(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int r;

    nh_cur = (struct nh_ctx *) nle->nh;
    if (!uwep) r = 0;
    else if (is_launcher(uwep)) r = 1;
    else if (uwep->oclass == WEAPON_CLASS
             ? !is_ammo(uwep) && !is_missile(uwep)
             : is_weptool(uwep)) r = 2;
    else if (uwep->oclass == WEAPON_CLASS) r = 3;
    else r = 4;
    nh_cur = saved;
    return r;
}

/* Fire kind of throwing the item at inventory letter `let`:
 * 0 not found/not throw-relevant, 1 FIRE (ammo matching the wielded
 * launcher), 2 ammo hand-thrown (no matching wielded launcher),
 * 3 non-ammo throw (dagger etc.). */
int
nle_throw_fire_kind(nle_ctx_t *nle, int let)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *o;
    int r = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (o = invent; o; o = o->nobj)
        if ((int) o->invlet == let)
            break;
    if (o) {
        if (is_ammo(o))
            r = (uwep && ammo_and_launcher(o, uwep)) ? 1 : 2;
        else
            r = 3;
    }
    nh_cur = saved;
    return r;
}

int
nle_lnc_bits(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *l, *a;
    int r = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (l = invent; l && !(r & 1); l = l->nobj) {
        if (!is_launcher(l))
            continue;
        for (a = invent; a; a = a->nobj)
            if (ammo_and_launcher(a, l)) {
                r |= 1;
                break;
            }
    }
    if (uwep && is_launcher(uwep)) {
        r |= 2;
        for (a = invent; a; a = a->nobj)
            if (ammo_and_launcher(a, uwep)) {
                r |= 4;
                break;
            }
    }
    nh_cur = saved;
    return r;
}

/* Number of object types the hero has discovered (the discoveries list,
 * including born-known types — callers difference per episode). Reads only;
 * no RNG. */
int
nle_discoveries(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int i, n = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    /* objects[1 .. NUM_OBJECTS - 1].oc_name_known from the bitset the discovery mirror keeps (nle_ocg_known) */
    for (i = 0; i < (int) SIZE(nh_cur->g_nh_ocg_nk); i++)
        n += __builtin_popcountll(nh_cur->g_nh_ocg_nk[i]);
    n -= nle_ocg_known(0) + nle_ocg_known(NUM_OBJECTS);
    nh_cur = saved;
    return n;
}

/* An identified object type's appearance (the discoveries list a player can view shows both): the description slot its
   unidentified objects show (oc_descr_idx), or -1 while the game has not identified otyp. Reads only; no RNG. */
int
nle_type_known(nle_ctx_t *nle, int otyp)
{
    struct nh_ctx *saved = nh_cur;
    int k;

    if (otyp <= 0 || otyp >= NUM_OBJECTS)
        return -1;
    nh_cur = (struct nh_ctx *) nle->nh;
    k = nle_ocg_known(otyp) ? objects[otyp].oc_descr_idx : -1;
    nh_cur = saved;
    return k;
}

/* Post-newgame identity: the engine's PICK_RANDOM choices (challenge
   protocol). Reads flags.init*, set by role_init for random specs. */
void
nle_identity(nle_ctx_t *nle, int *role, int *race, int *gend, int *algn)
{
    struct nh_ctx *saved = nh_cur;
    nh_cur = (struct nh_ctx *) nle->nh;
    *role = flags.initrole;
    *race = flags.initrace;
    *gend = flags.initgend;
    *algn = flags.initalign;
    nh_cur = saved;
}

/* Current special-level bits: 1=oracle 2=medusa 4=castle. Reads only. */
int
nle_landmarks(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int b;

    nh_cur = (struct nh_ctx *) nle->nh;
    b = 0;
    if (Is_oracle_level(&u.uz))
        b |= 1;
    if (Is_medusa_level(&u.uz))
        b |= 2;
    if (Is_stronghold(&u.uz))
        b |= 4;
    nh_cur = saved;
    return b;
}

int
nle_killed_medusa(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    int k;

    nh_cur = (struct nh_ctx *) nle->nh;
    k = (int) u.uachieve.killed_medusa;
    nh_cur = saved;
    return k;
}

/* Hero tiles walked during the last nle_step, oldest first, as x,y pairs.
 * Multi-move commands (rush, occupations) resolve many moves inside one step
 * and lookaround() turns corners, so the caller cannot reconstruct the path
 * from the endpoints. Returns the number of tiles written (<= max). */
int
nle_path_drain(nle_ctx_t *nle, short *out, int max)
{
    struct nh_ctx *nh = (struct nh_ctx *) nle->nh;
    int n = nh->g_nle_hero_path_n;
    if (n > max) n = max;
    for (int i = 0; i < 2 * n; i++) out[i] = nh->g_nle_hero_path[i];
    /* drain semantics: the caller's logical step may span several nle_step
     * calls (prompt drains, macro keys), so clearing per nle_step would wipe
     * the walked path before the caller reads it. Clear on read instead. */
    nh->g_nle_hero_path_n = 0;
    return n;
}

/* Out-of-band full observation export: runs the standard fill against the
 * current game state without stepping. Pairs with nle_obs.partial — a
 * wrapper that sends several keys per logical step keeps partial set (cheap
 * misc/message fills on intermediate keys) and pulls one full observation
 * here at the step boundary. */
/* ph_build (pufferhack.h): run SPEC through ph_build_run() inside the game (the window port runs it on PH_BUILD_KEY),
 * answering whatever the construction prints or asks with ESC. 0 when built; -1 with the reason in ERR. */
int
nle_build(nle_ctx_t *nle, nle_obs *obs, const char *spec, char *err, size_t errlen)
{
    int i;

    if (err && errlen)
        err[0] = 0;
    struct nh_ctx *saved = nh_cur;
    int in_game = 0, k;

    for (k = 0; k < 20 && !nle->done; k++) { /* past a --More-- before play starts (two welcome messages) */
        nh_cur = (struct nh_ctx *) nle->nh;
        in_game = program_state.in_moveloop && !program_state.gameover;
        nh_cur = saved;
        if (in_game)
            break;
        obs->action = '\033';
        if (!nle_step(nle, obs))
            break;
    }
    if (nle->done || !in_game || nle->rl_in_yn_function || nle->rl_in_getlin || nle->rl_in_getpos) {
        if (err && errlen)
            snprintf(err, errlen, "not at a command prompt");
        return -1;
    }
    nle->build_spec = spec;
    nle->build_state = 1;
    obs->action = PH_BUILD_KEY;
    for (i = 0; i < 10000 && !nle->done && nle->build_state < 2; i++) {
        if (!nle_step(nle, obs)) {
            nle->build_state = 3;
            snprintf(nle->build_err, sizeof nle->build_err, "step refused");
            break;
        }
        obs->action = '\033'; /* --More-- and any prompt the construction raises */
    }
    nle->build_spec = NULL;
    if (nle->build_state == 2 && !nle->done) {
        if (err && errlen)
            snprintf(err, errlen, "%s", nle->build_err); /* what a skipbad build skipped */
        return nle->build_state = 0, 0;
    }
    if (err && errlen)
        snprintf(err, errlen, "%s", nle->done ? "the game ended" : nle->build_state == 1 ? "no end of build" : nle->build_err);
    nle->build_state = 0;
    return -1;
}

nle_ctx_t *
nle_obs_refresh(nle_ctx_t *nle, nle_obs *obs)
{
    extern void nle_rl_fill_obs(nle_obs *);
    char p = obs->partial;
    if (obs->inv_strs && nle->obs_cache.strs_gap)
        return NULL;
    current_nle_ctx = nle;
    nh_cur = (struct nh_ctx *) nle->nh;
    obs->partial = 0;
    nle_rl_fill_obs(obs);
    obs->partial = p;
    if (nle->vterminal && (obs->tty_chars || obs->tty_colors || obs->tty_cursor)) { /* the terminal's whole screen */
        const TMTSCREEN *sc = tmt_screen(nle->vterminal);
        const TMTPOINT *cur = tmt_cursor(nle->vterminal);

        for (size_t r = 0; r < sc->nline; r++)
            for (size_t c = 0; c < sc->ncol; c++) {
                TMTCHAR *tc = &sc->lines[r]->chars[c];

                if (obs->tty_chars)
                    obs->tty_chars[r * NLE_TERM_CO + c] = tc->c;
                if (obs->tty_colors)
                    obs->tty_colors[r * NLE_TERM_CO + c] = vt_char_color_extract(tc);
            }
        if (obs->tty_cursor)
            obs->tty_cursor[0] = (unsigned char) cur->r, obs->tty_cursor[1] = (unsigned char) cur->c;
    }
    return nle;
}

nle_ctx_t *
nle_step(nle_ctx_t *nle, nle_obs *obs)
{
    if (nle->done) { /* dead games don't step; a stray macro key must not
                        resume the coroutine past its final yield */
        obs->done = 1;
        return nle;
    }
    if (!obs->inv_strs)
        nle->obs_cache.strs_gap = 1;
    else if (nle->obs_cache.strs_gap)
        return NULL; /* the names are formatted only while inv_strs is bound: a later binding cannot show stock's */
    current_nle_ctx = nle;
    nh_cur = (struct nh_ctx *) nle->nh;
    nle->observation = obs;
    nle->obs_cache.wt_valid = 0; /* the step may change the inventory; the fill at its end recomputes */
    /* tty gating tracks the CURRENT step's bindings, not nle_start's:
     * the C API lets each step pass a different obs, so tty_* fields can
     * appear/vanish mid-game. Keep ttyDisplay's cached copy in sync. */
    {
        char emit = (char) (nle->has_ttyrec
                            || (obs
                                && (obs->tty_chars || obs->tty_colors
                                    || obs->tty_cursor)));
        if (emit != nle->tty_emit) {
            extern void nle_refresh_tty_emit(void);
            nle->tty_emit = emit;
            nle_refresh_tty_emit();
        }
    }
    {
        extern void nle_refresh_glyph_only(void);
        nle_refresh_glyph_only();
    }
    if (nle->has_ttyrec) {
        write_ttyrec_header(1, 1);
        write_ttyrec_data(&obs->action, 1);
    }
    fcontext_transfer_t t = jump_fcontext(nle->generatorcontext, obs);
    nle->generatorcontext = t.ctx;
    nle->done = (t.data == NULL);
    obs->done = nle->done;
#ifdef PH_SHADOW
    if (!nle->done) {
        extern void ph_shadow_audit(void);
        ph_shadow_audit(); /* the check build: every cache against stock's state (src/ph_shadow.c) */
    }
#endif

    if (nle->has_ttyrec) {
        /* NLE ttyrec version 3 stores the action and in-game score in
         * different channels of the ttyrec. These channels are:
         *  - 0: the terminal instructions (classic ttyrec)
         *  - 1: the keypress/action (1 byte)
         *  - 2: the in-game score (4 bytes)
         *
         * We could either the note the in-game score every time we flush the
         * terminal instructions to screen, (eg writing [ 0 2 0 2 <step> 1 0 2
         * <step> 1 ]) or we can note it _just_ before resuming the game,
         * assuming no chicanery has happened to the score after it is written
         * to the array `blstats`, (eg writing [ 0 2 <step> 1 0 2 <step> 1 0 2
         * <step> ]). We chose the latter for compression & simplicity
         * reasons.
         *
         * Note: blstats[9] == botl_score which is used for score/reward fns.
         * see winrl.cc
         */
        if (obs->blstats) {
            write_ttyrec_header(4, 2);
            write_ttyrec_data(&obs->blstats[9], 4);
        }
    }

    return nle;
}

/* set while nle_end frees a game that has not ended: a panic there (freeing a mid-command game can find an object timer on an
   object in transit, obj_is_local) returns to nle_end instead of ending a game that is not running (its yield would jump
   into the stale context of the game's last step) */
static NH_THREAD_LOCAL jmp_buf *nle_teardown_jb;

void
nle_teardown_check(void)
{
    if (nle_teardown_jb)
        longjmp(*nle_teardown_jb, 1);
}

void
nle_end(nle_ctx_t *nle)
{
    PH_FORGET(nle->nh);
    /* Anchor this env before teardown: freedynamicdata, dlb_cleanup and
     * nle_fflush all reach state through the thread-locals, and nle_end
     * may run on a thread whose last nle_* call was for a DIFFERENT env
     * (vec close from a main thread, or a truncation reset right after
     * stepping a neighbor). Without this, teardown frees the wrong env's
     * live game state. */
    current_nle_ctx = nle;
    nh_cur = (struct nh_ctx *) nle->nh;

    if (!nle->done) {
        /* Reset without closing nethack. Need free memory, etc.
         * this is what nh_terminate in end.c does. I hope it's enough. */
        if (!program_state.panicking) {
            jmp_buf jb;

            /* close the window port as really_done does: frees the port's objects and tty windows, and later messages
               are raw prints (a --More-- would yield) */
            if (iflags.window_inited)
                exit_nhwindows((char *) 0);
            nle_teardown_jb = &jb;
            if (!setjmp(jb)) {
                freedynamicdata();
                dlb_cleanup();
            }
            nle_teardown_jb = (jmp_buf *) 0;
        }
    }
    nle_fflush(stdout);
    {
        extern int nh_cmd_keep(void);

        if (nle->cmd_shared && !program_state.panicking && nh_cmd_keep())
            nh_ctx_cmd_keep((struct nh_ctx *) nle->nh); /* this Cmd equals nh_cmd_shared, which is the from-zero build */
    }

#ifdef NLE_BZ2_TTYRECS
    if (nle->ttyrec) {
        int bzerror;
        BZ2_bzWriteClose(&bzerror, nle->ttyrec_bz2, 0, NULL, NULL);
        assert(bzerror == BZ_OK);
    }
#endif

    if (nle->vterminal)
        tmt_close(nle->vterminal);

    nh_memlev_release();
    nle_stack_put(&nle->stack);
    nh_cur = (struct nh_ctx *) 0;
    current_nle_ctx = (nle_ctx_t *) 0;
    nh_ctx_free((struct nh_ctx *) nle->nh);
    free(nle);
}

/* From unixtty.c */
/* fatal error */
/*VARARGS1*/
void error
VA_DECL(const char *, s)
{
    VA_START(s);
    VA_INIT(s, const char *);

    if (iflags.window_inited)
        exit_nhwindows((char *) 0); /* for tty, will call settty() */

    fprintf(stderr, s, VA_ARGS);
    fprintf(stderr, "\n");
    VA_END();
    nethack_exit(EXIT_FAILURE);
}

/* From unixtty.c */
char erase_char, intr_char, kill_char;

void
gettty()
{
    /* Should set erase_char, intr_char, kill_char */
}

void
settty(const char *s)
{
    end_screen();
    if (s)
        raw_print(s);
}

void
setftty()
{
    start_screen();

    iflags.cbreak = ON;
    iflags.echo = OFF;
}

void
intron()
{
}

void
introff()
{
}

#ifdef __linux__ /* via Jesse Thilo and Ben Gertzfield */
#include <sys/ioctl.h>
#include <sys/vt.h>

int linux_flag_console = 0;

void NDECL(linux_mapon);
void NDECL(linux_mapoff);
void NDECL(check_linux_console);
void NDECL(init_linux_cons);

void
linux_mapon()
{
#ifdef TTY_GRAPHICS
    if (WINDOWPORT("tty") && linux_flag_console) {
        write(1, "\033(B", 3);
    }
#endif
}

void
linux_mapoff()
{
#ifdef TTY_GRAPHICS
    if (WINDOWPORT("tty") && linux_flag_console) {
        write(1, "\033(U", 3);
    }
#endif
}

void
check_linux_console()
{
    struct vt_mode vtm;

    if (isatty(0) && ioctl(0, VT_GETMODE, &vtm) >= 0) {
        linux_flag_console = 1;
    }
}

void
init_linux_cons()
{
#ifdef TTY_GRAPHICS
    if (WINDOWPORT("tty") && linux_flag_console) {
        atexit(linux_mapon);
        linux_mapoff();
#ifdef TEXTCOLOR
        /*if (has_colors())*/ /* Assume true in NLE. */
        iflags.use_color = TRUE;
#endif
    }
#endif
}
#endif /* __linux__ */
/* debugging: an FNV-1a digest of the current level as made (terrain, monsters, floor objects, traps), so two builds can be
 * checked for the same level */
unsigned long
nle_level_digest(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    unsigned long h = 1469598103934665603UL;
    struct monst *m;
    struct obj *o;
    struct trap *t;
    int x, y;

#define DIG(v) (h = (h ^ (unsigned long) (v)) * 1099511628211UL)
    nh_cur = (struct nh_ctx *) nle->nh;
    for (x = 1; x < COLNO; x++)
        for (y = 0; y < ROWNO; y++)
            DIG(level.locations[x][y].typ);
    for (m = fmon; m; m = m->nmon)
        if (!DEADMONSTER(m) && m != u.usteed) {
            DIG(monsndx(m->data)); DIG(m->mx); DIG(m->my); DIG(m->mhpmax); DIG(m->m_lev); DIG(m->mpeaceful); DIG(m->msleeping);
        }
    for (o = fobj; o; o = o->nobj) {
        DIG(o->otyp); DIG(o->ox); DIG(o->oy); DIG(o->quan); DIG(o->spe); DIG(o->blessed); DIG(o->cursed);
    }
    for (t = ftrap; t; t = t->ntrap) {
        DIG(t->ttyp); DIG(t->tx); DIG(t->ty);
    }
#undef DIG
    nh_cur = saved;
    return h;
}

/* debugging: the floor chain's head object (fobj) */
void *
nle_debug_fobj(nle_ctx_t *nle)
{
    struct nh_ctx *saved = nh_cur;
    void *r;

    nh_cur = (struct nh_ctx *) nle->nh;
    r = (void *) fobj;
    nh_cur = saved;
    return r;
}

/* debugging: the first N floor objects (o_id otyp quan (x,y) -> next o_id) on stdout */
void
nle_dump_objects(nle_ctx_t *nle, int n)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *o;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (o = fobj; o && n-- > 0; o = o->nobj)
        printf("    obj %u @%p otyp %d quan %ld (%d,%d) where %d -> %u%s\n", o->o_id, (void *) o, o->otyp, o->quan, o->ox, o->oy, o->where,
               o->nobj ? o->nobj->o_id : 0, o == NH_OBJS_AT(o->ox, o->oy) ? " [pile top]" : "");
    nh_cur = saved;
}

/* debugging: the floor object chain (fobj) and every square's pile end (no cycle; each pile object is on fobj at its
 * square). 0, or the first violation written to buf */
int
nle_check_objects(nle_ctx_t *nle, char *buf, size_t len)
{
    struct nh_ctx *saved = nh_cur;
    struct obj *slow, *fast, *o, *f;
    int x, y, n, bad = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (slow = fast = fobj; fast && fast->nobj && !bad;) {
        slow = slow->nobj, fast = fast->nobj->nobj;
        if (slow == fast) {
            snprintf(buf, len, "fobj chain cycle at o_id %u otyp %d (%d,%d)", slow->o_id, slow->otyp, slow->ox, slow->oy);
            bad = 1;
        }
    }
    for (x = 1; x < COLNO && !bad; x++)
        for (y = 0; y < ROWNO && !bad; y++)
            for (o = NH_OBJS_AT(x, y), n = 0; o && !bad; o = o->nexthere) {
                if (++n > 100000) {
                    snprintf(buf, len, "pile cycle at (%d,%d)", x, y);
                    bad = 1;
                    break;
                }
                for (f = fobj; f && f != o; f = f->nobj)
                    ;
                if (!f || o->ox != x || o->oy != y) {
                    snprintf(buf, len, "pile object o_id %u otyp %d at (%d,%d): %s", o->o_id, o->otyp, x, y,
                             !f ? "not on fobj" : "coordinates differ");
                    bad = 1;
                }
            }
    nh_cur = saved;
    return bad;
}

/* debugging: the level's monster grid and list agree (every grid monster is on fmon at its square with a mons[] species, every
 * fmon monster with a square is in the grid, long worms own exactly their segments' cells). 0, or the first violation written to buf */
int
nle_check_monsters(nle_ctx_t *nle, char *buf, size_t len)
{
    struct nh_ctx *saved = nh_cur;
    struct monst *m, *g;
    int x, y, bad = 0;

    nh_cur = (struct nh_ctx *) nle->nh;
    for (x = 1; x < COLNO && !bad; x++)
        for (y = 0; y < ROWNO && !bad; y++) {
            if (!(g = NH_MON_CELL(x, y)))
                continue;
            for (m = fmon; m && m != g; m = m->nmon)
                ;
            if (!m) {
                snprintf(buf, len, "grid %d,%d holds %p, not on fmon (turn %ld, dnum %d dlevel %d)", x, y, (void *) g, moves,
                         u.uz.dnum, u.uz.dlevel);
                bad = 1;
            } else if (g->data < &mons[0] || g->data >= &mons[NUMMONS]
                       || ((g->mx != x || g->my != y) && g->data != &mons[PM_LONG_WORM])) {
                snprintf(buf, len, "grid %d,%d monster %p data %p at %d,%d (turn %ld)", x, y, (void *) g, (void *) g->data, g->mx,
                         g->my, moves);
                bad = 1;
            }
        }
    for (m = fmon; m && !bad; m = m->nmon) {
        if (m->data < &mons[0] || m->data >= &mons[NUMMONS]) {
            snprintf(buf, len, "fmon %p data %p (turn %ld)", (void *) m, (void *) m->data, moves);
            bad = 1;
        } else if (!DEADMONSTER(m) && m->mx && isok(m->mx, m->my) && NH_MON_CELL(m->mx, m->my) != m && m != u.usteed) {
            snprintf(buf, len, "fmon %s at %d,%d not in the grid (holds %p, turn %ld)", m->data->mname, m->mx, m->my,
                     (void *) NH_MON_CELL(m->mx, m->my), moves);
            bad = 1;
        }
    }
    if (!bad) {
        extern int nle_check_worms(char *, size_t);
        bad = nle_check_worms(buf, len);
    }
    if (!bad && !u.uswallow && !iflags.save_uswallow /* detection's map view clears u.uswallow */ && isok(u.ux, u.uy)
        && (m = NH_MON_CELL(u.ux, u.uy)) != 0 && m != u.usteed) {
        snprintf(buf, len, "%s on the hero's square %d,%d", m->data ? m->data->mname : "?", u.ux, u.uy);
        bad = 1;
    }
    nh_cur = saved;
    return bad;
}
