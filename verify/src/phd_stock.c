/* phd_stock.c -> phd_stock.so: the stock side of the digest. Compiles the engine's own src/ph_digest.c (PHD_SRC, the one
   definition) against stock NLE 0.9.0's headers and links against the stock library (soname libnethack.so), so every game
   global binds to the stock copy the driver loaded. Adds the stock driver's observation emulation of the fork's deliberate
   glyph behaviours (stock-diff src/state_dump.c sd_obs_emulate, with the gem-twin fix): the emulated copies are digested, never
   written back into stock's buffers. */
#define PHD_STOCK 1
static int nle_name_tag(int otyp); /* the digest's inv_state byte 7, from stock's state (below) */
#include "appearance_canon.h" /* ahead of the digest: its probe section prices unidentified objects by appearance */
#include PHD_SRC

/* inv_state byte 7 from stock's state, as the fork's engrave.c nle_name_tag: a named unidentified type is 4, a wand named with
   one of the engrave-test tags (engrave.c engr_tags; X-engraveid) 1..3 */
static const char *const sd_engr_tags[] = { "sleep or death", "teleportation, cancellation or make invisible",
                                            "teleportation, cancellation, make invisible or cold" };

static int
nle_name_tag(int otyp)
{
    int t;

    if (!objects[otyp].oc_uname)
        return 0;
    if (objects[otyp].oc_class == WAND_CLASS)
        for (t = 0; t < 3; t++)
            if (!strcmp(objects[otyp].oc_uname, sd_engr_tags[t]))
                return 1 + t;
    return 4;
}

static int sd_shuffled(int glyph, int true_glyphs)
{
    if (glyph_is_normal_object(glyph)) {
        int o = glyph_to_obj(glyph), nk = objects[o].oc_name_known, d = objects[o].oc_descr_idx;
        if (true_glyphs && nk)
            return glyph;
        return GLYPH_OBJ_OFF + (nk ? d : nle_appearance_canon[d]);
    }
    return glyph;
}

static void sd_obs_emulate(short *glyphs, short *inv_glyphs, int ninv, int true_glyphs, int underfoot)
{
    static short slot_obj[NUM_OBJECTS];
    int i;
    for (i = 0; i < NUM_OBJECTS; i++)
        slot_obj[objects[i].oc_descr_idx] = (short) i;
#define SD_TRUE(g) (glyph_is_normal_object(g) ? GLYPH_OBJ_OFF + slot_obj[(g) - GLYPH_OBJ_OFF] : (g))
    if (inv_glyphs) {
        static short shadow[64];
        static int shadow_init;
        struct obj *io = invent;
        if (!shadow_init)
            for (i = 0; i < 64; i++)
                shadow[i] = -1;
        shadow_init = 1;
        for (i = 0; i < ninv; i++, io = io ? io->nobj : io) {
            int g = inv_glyphs[i];
            if (!glyph_is_normal_object(g))
                g = SD_TRUE(g);
            else if (io && g - GLYPH_OBJ_OFF == objects[io->otyp].oc_descr_idx)
                shadow[i] = io->otyp, g = GLYPH_OBJ_OFF + io->otyp;
            else if (i < 64 && shadow[i] >= 0 && g - GLYPH_OBJ_OFF == objects[shadow[i]].oc_descr_idx)
                g = GLYPH_OBJ_OFF + shadow[i];
            else
                g = SD_TRUE(g);
            inv_glyphs[i] = (short) sd_shuffled(g, 0);
        }
    }
    if (!glyphs)
        return;
    for (i = 0; i < ROWNO * (COLNO - 1); i++) {
        if ((i & 15) == 0 && i + 16 <= ROWNO * (COLNO - 1)) { /* no object glyph among the next 16: each maps to itself */
#ifdef __AVX2__
            __m256i v = _mm256_loadu_si256((const __m256i *) (glyphs + i));
            __m256i in = _mm256_and_si256(_mm256_cmpgt_epi16(v, _mm256_set1_epi16(GLYPH_OBJ_OFF - 1)),
                                          _mm256_cmpgt_epi16(_mm256_set1_epi16(GLYPH_OBJ_OFF + NUM_OBJECTS), v));
            int any = !_mm256_testz_si256(in, in);
#else
            int any = 0;
            for (int j = 0; j < 16; j++)
                any |= (unsigned) (glyphs[i + j] - GLYPH_OBJ_OFF) < (unsigned) NUM_OBJECTS;
#endif
            if (!any) {
                i += 15;
                continue;
            }
        }
        if (!glyph_is_normal_object(glyphs[i]))
            continue;
        int g = glyphs[i], lg = levl[i % (COLNO - 1) + 1][i / (COLNO - 1)].glyph;
        if (glyph_is_normal_object(g) && glyph_is_normal_object(lg) && g - GLYPH_OBJ_OFF == objects[glyph_to_obj(lg)].oc_descr_idx)
            g = lg;
        else
            g = SD_TRUE(g);
        glyphs[i] = (short) sd_shuffled(g, true_glyphs);
    }
    if ((!program_state.something_worth_saving && !program_state.in_moveloop) || !iflags.window_inited)
        return;
    if (underfoot && u.ux >= 1 && u.ux < COLNO && u.uy >= 0 && u.uy < ROWNO) {
        if (!(u.uswallow || Blind || Hallucination)) {
            struct obj *under = vobj_at(u.ux, u.uy);
            int g = under ? obj_to_glyph(under, rn2_on_display_rng) : back_to_glyph(u.ux, u.uy);
            glyphs[u.uy * (COLNO - 1) + (u.ux - 1)] = (short) sd_shuffled(g, true_glyphs);
        }
    }
}

/* one key's input from the driver: stock's raw buffers in canonical order (internal: stock's whole array) */
struct phs_in {
    const void *rng[2];
    void *st[7]; /* head_engr timer_base disco light_base regions n_regions artiexist */
    const void *obs[PHD_NOBS];
    const unsigned char *msg;
    int done, in_normal_game, true_glyphs, underfoot, no_emu;
    int inv_bind; /* the fork's inv_state (1) and inv_true_glyphs (2) bound: the probe section's inventory reference */
};

unsigned long long phs_id(void)
{
    return phd_id();
}

/* this adapter's own id: the sha256 of phd_stock.c and appearance_canon.h (PHS_ADAPTER_SHA, from build.sh; the verifier pins it) */
#ifndef PHS_ADAPTER_SHA
#define PHS_ADAPTER_SHA 0
#endif
unsigned long long phs_adapter_id(void)
{
    return (unsigned long long) PHS_ADAPTER_SHA;
}

const char *phs_name(int c)
{
    return c >= 0 && c < PHD_NCOMP ? phd_names[c] : NULL;
}

static void phs_prepare(const struct phs_in *in, struct phd_statics *st, const void **b)
{
    static short emu_gl[21 * 79], emu_ig[55]; /* emu_ig: outside normal play neither port refills the inventory */
    static int in9[9];
    st->head_engr = (struct engr **) in->st[0];
    st->timer_base = (timer_element **) in->st[1];
    st->disco = (short *) in->st[2];
    st->light_base = (light_source **) in->st[3];
    st->regions = (NhRegion ***) in->st[4];
    st->n_regions = (int *) in->st[5];
    st->artiexist = (boolean *) in->st[6];
    st->rng[0] = (const struct isaac64_ctx *) in->rng[0];
    st->rng[1] = (const struct isaac64_ctx *) in->rng[1];
    st->nle = NULL, st->nobs = NULL;
    st->inv_bind = in->inv_bind, st->in_normal = in->in_normal_game;
    for (int i = 0; i < PHD_NOBS; i++)
        b[i] = in->obs[i];
    if (in->obs[7]) {
        memcpy(in9, in->obs[7], sizeof in9);
        in9[6] = 0;
        b[7] = in9;
    }
    if (in->obs[0]) {
        memcpy(emu_gl, in->obs[0], sizeof emu_gl);
        b[0] = emu_gl;
    }
    if (in->obs[8]) {
        if (in->in_normal_game)
            memcpy(emu_ig, in->obs[8], sizeof emu_ig);
        b[8] = emu_ig;
    }
    if (!in->no_emu)
        sd_obs_emulate(in->obs[0] ? emu_gl : NULL, in->obs[8] && in->in_normal_game ? emu_ig : NULL, 55, in->true_glyphs,
                       in->underfoot);
}

/* out[PHD_NCOMP]; mode PHD_STATE: also the state line (the emulation runs only then, as in the old driver) */
static struct phd_ws phs_ws; /* this process's one game */
static int phs_nows = -1;
int phs_digest(const struct phs_in *in, unsigned mode, unsigned long long *out)
{
    struct phd_statics st;
    const void *b[PHD_NOBS];
    uint64_t o[PHD_NCOMP];
    if (mode & PHD_STATE)
        phs_prepare(in, &st, b);
    else {
        st.rng[0] = (const struct isaac64_ctx *) in->rng[0];
        st.rng[1] = (const struct isaac64_ctx *) in->rng[1];
    }
    if (phs_nows < 0)
        phs_nows = getenv("PHV_NO_WS") != NULL;
    phd_compute(&st, b, in->msg, in->done, mode, phs_nows ? NULL : &phs_ws, o);
    for (int i = 0; i < PHD_NCOMP; i++)
        out[i] = o[i];
    out[PHD_KEY] = 0;
    return PHD_NCOMP;
}

/* the text snapshot; call it only where the digest's state line was computed (it re-runs the emulation on the same buffers) */
int phs_text(const struct phs_in *in, FILE *f)
{
    struct phd_statics st;
    const void *b[PHD_NOBS];
    phs_prepare(in, &st, b);
    phd_text(&st, b, f);
    return 0;
}

/* --status-ref: the status values stock shows when its status line is on, kept from stock's own state while it plays the log's
   !status_updates game. The driver sends stock's bot() and timebot() here first. A bot() round flushes (update_blstats: every
   value read anew) when a field the line shows changed since the last round, on a full redraw (botlx) or on the game's first
   round; timebot() flushes with the time; a fill refreshes x, y and the time unless the hero is between levels. Carrying
   capacity is read without weight_cap()'s float_vs_flight() refresh, which only the status line would run (README, D5). */
#if __has_include("nleobs.h")
#include "nleobs.h" /* NLE 0.9.0 */
#else
#include "nletypes.h" /* NLE 1.x */
#endif
struct sr_line {
    char title[80], lev[80];
    long v[24];
};
static struct sr_line sr_prev;
static long sr_bl[NLE_BLSTATS_SIZE], sr_cond;
static int sr_first = 1, sr_rnd;

void phs_status_reset(void)
{
    memset(sr_bl, 0, sizeof sr_bl);
    memset(&sr_prev, 0, sizeof sr_prev);
    sr_cond = 0, sr_first = 1, sr_rnd = 0;
}

static int sr_capacity(void)
{
    long bl = BLevitation, bf = BFlying;
    boolean botl = context.botl;
    int cap = near_capacity();
    BLevitation = bl, BFlying = bf, context.botl = botl;
    return cap;
}

static long sr_condition(void)
{
    long c = 0;
    c |= Stoned ? BL_MASK_STONE : 0, c |= Slimed ? BL_MASK_SLIME : 0, c |= Strangled ? BL_MASK_STRNGL : 0;
    c |= Sick && (u.usick_type & SICK_VOMITABLE) ? BL_MASK_FOODPOIS : 0;
    c |= Sick && (u.usick_type & SICK_NONVOMITABLE) ? BL_MASK_TERMILL : 0;
    c |= Blind ? BL_MASK_BLIND : 0, c |= Deaf ? BL_MASK_DEAF : 0, c |= Stunned ? BL_MASK_STUN : 0;
    c |= Confusion ? BL_MASK_CONF : 0, c |= Hallucination ? BL_MASK_HALLU : 0;
    c |= Levitation ? BL_MASK_LEV : 0, c |= Flying ? BL_MASK_FLY : 0, c |= u.usteed ? BL_MASK_RIDE : 0;
    return c;
}

static void sr_flush(void)
{
    int hp = Upolyd ? u.mh : u.uhp, hpmax = Upolyd ? u.mhmax : u.uhpmax;
    long *b = sr_bl;
    b[NLE_BL_X] = u.ux - 1, b[NLE_BL_Y] = u.uy, b[NLE_BL_STR25] = ACURRSTR, b[NLE_BL_STR125] = ACURR(A_STR);
    b[NLE_BL_DEX] = ACURR(A_DEX), b[NLE_BL_CON] = ACURR(A_CON), b[NLE_BL_INT] = ACURR(A_INT), b[NLE_BL_WIS] = ACURR(A_WIS);
    b[NLE_BL_CHA] = ACURR(A_CHA), b[NLE_BL_SCORE] = botl_score(), b[NLE_BL_HP] = min(max(hp, 0), 9999);
    b[NLE_BL_HPMAX] = min(hpmax, 9999), b[NLE_BL_DEPTH] = depth(&u.uz), b[NLE_BL_GOLD] = money_cnt(invent);
    b[NLE_BL_ENE] = min(u.uen, 9999), b[NLE_BL_ENEMAX] = min(u.uenmax, 9999), b[NLE_BL_AC] = u.uac;
    b[NLE_BL_HD] = Upolyd ? (int) mons[u.umonnum].mlevel : 0, b[NLE_BL_XP] = u.ulevel, b[NLE_BL_EXP] = u.uexp;
    b[NLE_BL_TIME] = moves, b[NLE_BL_HUNGER] = u.uhs, b[NLE_BL_CAP] = sr_capacity(), b[NLE_BL_DNUM] = u.uz.dnum;
    b[NLE_BL_DLEVEL] = u.uz.dlevel, b[NLE_BL_CONDITION] = sr_cond, b[NLE_BL_ALIGN] = u.ualign.type;
}

/* stock's bot() (round 0) or timebot() (round 1) is about to run */
void phs_status_round(int timebot)
{
    if (timebot) {
        if (flags.time)
            sr_prev.v[17] = moves, sr_flush();
        return;
    }
    if (u.uhp == -1 || !youmonst.data)
        return;
    struct sr_line l;
    long money = money_cnt(invent);
    memset(&l, 0, sizeof l);
    snprintf(l.title, sizeof l.title, "%s|%s", plname,
             Upolyd ? mons[u.umonnum].mname : rank_of(u.ulevel, Role_switch, flags.female));
    (void) describe_level(l.lev);
    long *v = l.v;
    v[0] = ACURR(A_STR), v[1] = ACURR(A_DEX), v[2] = ACURR(A_CON), v[3] = ACURR(A_INT), v[4] = ACURR(A_WIS);
    v[5] = ACURR(A_CHA), v[6] = u.ualign.type, v[7] = flags.showscore ? botl_score() : 0;
    v[8] = min(max(Upolyd ? u.mh : u.uhp, 0), 9999), v[9] = min(Upolyd ? u.mhmax : u.uhpmax, 9999);
    v[10] = min(max(money, 0L), 999999L), v[11] = min(u.uen, 9999), v[12] = min(u.uenmax, 9999), v[13] = u.uac;
    v[14] = Upolyd ? (int) mons[u.umonnum].mlevel : 0, v[15] = !Upolyd ? u.ulevel : 0;
    v[16] = flags.showexp && !Upolyd ? u.uexp : 0, v[17] = flags.time ? moves : 0, v[18] = u.uhs;
    v[19] = sr_capacity(), v[20] = sr_condition();
    int all = sr_first || context.rndencode != sr_rnd;
    sr_rnd = context.rndencode;
    if (all || context.botlx || memcmp(&l, &sr_prev, sizeof l)) {
        sr_cond = v[20];
        sr_flush();
    }
    sr_prev = l, sr_first = 0;
}

/* the status values a fill shows now; in_normal_game 0: stock's zeros stand */
void phs_status_fill(long *bl, int in_normal_game)
{
    if (!in_normal_game)
        return;
    if (!u.dz)
        sr_bl[NLE_BL_X] = u.ux - 1, sr_bl[NLE_BL_Y] = u.uy, sr_bl[NLE_BL_TIME] = moves;
    memcpy(bl, sr_bl, sizeof sr_bl);
}
