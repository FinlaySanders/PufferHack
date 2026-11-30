/* ph_phases.c: the phase-timing build (make phases: -DPH_PHASES, build/phases/). Each PH_SCOPE (include/ph_phases.h) is a phase:
   its cycles are timed exclusive of the phases it calls, and the core RNG's draws are counted per phase. The timer stops while
   a game waits for a key, so each game's phases are its own. Two tables: keys inside the bench's timed window
   (ph_phases_window) and everything else (game starts and ends, untimed replay). One worker: the counters are plain globals
   (bench/phbench --cpus with one CPU). ph_phases_report() prints both. */
#ifdef PH_PHASES
#include "hack.h"
#include <x86intrin.h>

static const char *const ph_name[] = { "turn loop (the rest)", "  movement allotment (mcalcmove loop)",
    "hero command (rhack, domove)", "messages (vpline)", "monster movement (movemon)", "  one monster's turn (dochugw, dochug)",
    "  far fast path (dochug_fast)", "  monster move (m_move)", "  pet move (dog_move)", "  candidate squares (mfndpos)",
    "  attacks on the hero (mattacku)", "monster distress (mcalcdistress)", "timers (nh_timeout)", "regions (run_regions)",
    "sounds (dosounds)", "monster sight (see_monsters)", "vision (vision_recalc)", "  could-see scans (view_from)",
    "  update loop (in-sight bits, newsym)", "light sources (do_light_sources)",
    "searching (dosearch0)", "status line (bot, timebot)", "map flush (flush_screen)", "overview (recalc_mapseen)",
    "observation fill (fill_obs)", "game start (the rest)", "  options (initoptions)", "  dungeon layout (init_dungeons)",
    "  object shuffle (init_objects)", "  character (role_init, u_init)", "level change (goto_level)",
    "level creation (mklev)", "monster creation (makemon)", "game end (really_done, freedynamicdata)", "calibration" };
_Static_assert(sizeof ph_name / sizeof *ph_name == PH_N, "a name for each phase");
struct ph_game_state { const void *key; int sp, outside; unsigned char st[64]; };
static struct ph_game_state ph_g[4096], *ph_cur;
/* [table][phase]: table 0 outside the timed window, 1 inside, 2 the calibration */
static unsigned long long ph_cyc[3][PH_N], ph_calls[3][PH_N], ph_inner[3][PH_N], ph_draws[3][PH_N + 1], ph_t0, ph_keys[3];
static int ph_win;
unsigned long long *ph_draw_ptr = &ph_draws[0][PH_N];

static struct ph_game_state *
ph_find(const void *k)
{
    unsigned h = (unsigned) (((unsigned long) k >> 6) * 2654435761u) & 4095;
    while (ph_g[h].key && ph_g[h].key != k)
        h = (h + 1) & 4095;
    ph_g[h].key = k;
    return &ph_g[h];
}
static inline void
ph_top(void)
{
    ph_draw_ptr = ph_cur ? &ph_draws[ph_win][ph_cur->st[ph_cur->sp]] : &ph_draws[ph_win][PH_N];
}
static inline void
ph_charge(void)
{
    unsigned long long t = __rdtsc();
    if (ph_cur)
        ph_cyc[ph_win][ph_cur->st[ph_cur->sp]] += t - ph_t0;
    ph_t0 = t;
}
void ph_phases_window(int on) { ph_charge(), ph_win = on != 0, ph_top(); }
void ph_phase_resume(void) { ph_cur = ph_find(nh_cur), ph_t0 = __rdtsc(), ph_keys[ph_win]++, ph_top(); }
void ph_phase_pause(void) { ph_charge(), ph_cur = NULL, ph_top(); }
void
ph_phase_start_done(void)
{
    if (ph_cur && ph_cur->st[ph_cur->sp] == PH_START)
        ph_phase_end();
}
void ph_phase_forget(const void *k) { struct ph_game_state *g = ph_find(k); g->sp = 0, g->outside = 0; }
void ph_phase_start(void) { ph_cur = ph_find(nh_cur), ph_cur->sp = 0, ph_t0 = __rdtsc(); ph_phase_begin(PH_START); }
int
ph_phase_begin(int p)
{
    if (!ph_cur && nh_cur) /* a call from outside the game (an observation refresh, the teardown): charged to that game */
        ph_cur = ph_find(nh_cur), ph_t0 = __rdtsc(), ph_cur->outside = 1;
    ph_charge();
    ph_calls[ph_win][p]++;
    if (ph_cur && ph_cur->sp < 63)
        ph_inner[ph_win][ph_cur->st[ph_cur->sp]]++, ph_cur->st[++ph_cur->sp] = (unsigned char) p;
    ph_top();
    return 0;
}
void
ph_phase_end(void)
{
    ph_charge();
    if (ph_cur && ph_cur->sp > 0)
        ph_cur->sp--;
    if (ph_cur && ph_cur->outside && ph_cur->sp == 0)
        ph_cur->outside = 0, ph_cur = NULL;
    ph_top();
}
void ph_phase_scope_end(int *unused) { (void) unused, ph_phase_end(); }

/* the timer's own cost: X cycles per call charged to the timed phase, Y to its caller */
static void
ph_calibrate(double *x, double *y)
{
    struct ph_game_state *keep = ph_cur, g = { 0 };
    int win = ph_win;
    ph_cur = &g, ph_win = 2, g.st[0] = PH_LOOP;
    for (int r = 0; r < 2; r++) { /* the first round warms up */
        memset(ph_cyc[2], 0, sizeof ph_cyc[2]), memset(ph_calls[2], 0, sizeof ph_calls[2]);
        ph_t0 = __rdtsc();
        for (int i = 0; i < 200000; i++) {
            ph_phase_begin(PH_CAL);
            ph_phase_end();
        }
        ph_charge();
    }
    *x = (double) ph_cyc[2][PH_CAL] / ph_calls[2][PH_CAL], *y = (double) ph_cyc[2][PH_LOOP] / ph_calls[2][PH_CAL];
    ph_cur = keep, ph_win = win, ph_top();
}

static void
ph_table(int w, double x, double y, const char *title)
{
    double net[PH_N], tot = 0, dr = 0;
    unsigned long long n = ph_keys[w], starts = ph_calls[w][PH_START];
    for (int p = 0; p < PH_CAL; p++)
        net[p] = ph_cyc[w][p] - x * ph_calls[w][p] - y * ph_inner[w][p], tot += net[p], dr += ph_draws[w][p];
    if (!n && !starts)
        return;
    n += !n;
    fprintf(stderr, "PH_PHASES %s: %llu keys, %llu game starts, %.0f cycles and %.1f core draws per key (net of the timer)\n",
            title, n, starts, tot / n, dr / n);
    fprintf(stderr, "PH_PHASES %-42s %7s %10s %10s %10s %8s %10s\n", "phase (exclusive)", "share", "cyc/key", "calls/key",
            "cyc/call",
            "draws/key", "cyc/start");
    for (int p = 0; p < PH_CAL; p++)
        if (ph_calls[w][p] || ph_cyc[w][p])
            fprintf(stderr, "PH_PHASES %-42s %6.1f%% %10.0f %10.2f %10.0f %8.1f %10.0f\n", ph_name[p], 100.0 * net[p] / tot,
                    net[p] / n, (double) ph_calls[w][p] / n, ph_calls[w][p] ? net[p] / ph_calls[w][p] : 0.0,
                    (double) ph_draws[w][p] / n, starts ? net[p] / starts : 0.0);
}

void
ph_phases_report(void)
{
    double x, y;
    ph_calibrate(&x, &y);
    fprintf(stderr, "PH_PHASES the timer costs %.0f cycles per call in the phase and %.0f in its caller (subtracted below)\n", x,
            y);
    ph_table(1, x, y, "timed window");
    ph_table(0, x, y, "outside the window (starts, ends, untimed replay)");
}
#endif /* PH_PHASES */
