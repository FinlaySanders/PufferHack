/* the phase-timing build (make phases: -DPH_PHASES, src/ph_phases.c). PH_SCOPE(p) charges the rest of its block to phase p,
   exclusive of the phases it calls; in other builds it is nothing. */
#ifndef PH_PHASES_H
#define PH_PHASES_H
#ifdef PH_PHASES
enum ph_phase {
    PH_LOOP, PH_ALLOT, PH_HERO, PH_PLINE, PH_MON, PH_DOCHUG, PH_MFAST, PH_MMOVE, PH_PET, PH_MFNDPOS, PH_MATTACKU, PH_DISTRESS,
    PH_TIMEOUT, PH_REGIONS, PH_SOUNDS, PH_SEEMON, PH_VISION, PH_VIEW, PH_VISUPD, PH_LIGHT, PH_SEARCH, PH_BOT, PH_FLUSH,
    PH_MAPSEEN, PH_OBS,
    PH_START, PH_OPTIONS, PH_DUNGEON, PH_OBJECTS, PH_CHAR, PH_LEVEL, PH_MKLEV, PH_MAKEMON, PH_END, PH_CAL, PH_N
};
#ifdef __cplusplus
extern "C" {
#endif
int ph_phase_begin(int p);
void ph_phase_end(void);
void ph_phase_scope_end(int *unused);
void ph_phase_start_done(void);
void ph_phase_start(void), ph_phase_pause(void), ph_phase_resume(void), ph_phase_forget(const void *game);
extern unsigned long long *ph_draw_ptr; /* the current phase's draw counter (rnd.c's RND counts each core draw) */
#ifdef __cplusplus
}
struct ph_scope { ph_scope(int p) { ph_phase_begin(p); } ~ph_scope() { ph_phase_end(); } };
#define PH_SCOPE(p) ph_scope ph_scope_(p)
#else
#define PH_SCOPE(p) int ph_scope_ __attribute__((cleanup(ph_phase_scope_end), unused)) = ph_phase_begin(p)
#endif
#define PH_DRAW() (++*ph_draw_ptr)
#define PH_START_DONE() ph_phase_start_done() /* moveloop: the game start ends */
#define PH_GAME_START() ph_phase_start() /* nle.c: a game starts, waits for a key, resumes, ends */
#define PH_PAUSE() ph_phase_pause()
#define PH_RESUME() ph_phase_resume()
#define PH_FORGET(g) ph_phase_forget(g)
#else
#define PH_SCOPE(p) extern int ph_scope_none_
#define PH_DRAW() ((void) 0)
#define PH_START_DONE() ((void) 0)
#define PH_GAME_START() ((void) 0)
#define PH_PAUSE() ((void) 0)
#define PH_RESUME() ((void) 0)
#define PH_FORGET(g) ((void) 0)
#endif
#endif
