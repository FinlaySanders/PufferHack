/* ph_shadow.c: the check build's cache audit (make shadow: -DPH_SHADOW, build/shadow/). After every key nle_step calls
   ph_shadow_audit(), which recomputes each cache the engine keeps beside stock's state from that state alone. A mismatch
   aborts with the cache, the cell and both values, so a verifier run fails at the key where a cache stopped telling the truth,
   whether or not the game has used the wrong value yet. Nothing here writes game state or draws a random number. */
#ifdef PH_SHADOW
#include "hack.h"
#include <fcntl.h>
#include <unistd.h>

extern unsigned int ph_shadow_pile_bits(int);
extern unsigned char ph_shadow_objcat(const struct obj *, unsigned char *);
extern struct engr *ph_shadow_engr_walk(int, int);
extern int ph_shadow_track_count(int, int);
extern struct trap *nh_trap_walk_ext(int, int);

/* the verifier sees exit status 86 at the key; the message goes to stderr (compare keeps it with COMPARE_STDERR=1) and, with
   PH_SHADOW_LOG=FILE, to FILE */
static void __attribute__((noreturn, cold))
ph_shadow_fail(const char *cache, int x, int y, long have, long want)
{
    char m[512];
    const char *log = getenv("PH_SHADOW_LOG");
    int n = snprintf(m, sizeof m, "PH_SHADOW %s at %d,%d: cached %ld, stock state says %ld (turn %ld)\n", cache, x, y, have, want,
                     moves);

    if (n > 0 && write(2, m, (size_t) n) < 0)
        n = n;
    if (log) {
        int fd = open(log, O_WRONLY | O_CREAT | O_APPEND, 0644);

        if (fd >= 0) {
            if (write(fd, m, (size_t) n) < 0)
                n = n;
            close(fd);
        }
    }
    _exit(86);
}
#define CHECK(c, x, y, have, want) \
    do { \
        long h_ = (long) (have), w_ = (long) (want); \
        if (h_ != w_) \
            ph_shadow_fail(c, x, y, h_, w_); \
    } while (0)

/* movement: the per-cell summaries, the column bitmaps, the object categories and the terrain plane (mon.c, hack.h, track.c,
   region.c, engrave.c), all derived from the level's terrain, objects, traps, regions, engravings, monsters and the track */
static void
ph_shadow_movement(void)
{
    int x, y;

    for (x = 0; x < COLNO; x++) {
        const struct nh_move_column *c = &level.move_columns[x + 1];

        CHECK("move_columns.bad", x, -1, c->bad, (c->special & ~c->door) | c->pile | c->trap | c->gas);
        for (y = 0; y < ROWNO; y++) {
            schar typ = NH_TILE(x, y).typ;
            unsigned int f = 0, cat = 0, bit = 1U << y;
            struct obj *o;
            struct trap *t = nh_trap_walk_ext(x, y);
            NhRegion *reg = visible_region_at((xchar) x, (xchar) y);
            int gas = reg && reg->glyph == cmap_to_glyph(S_poisoncloud);
            int rno = NH_TILE(x, y).roomno, near = ph_shadow_track_count(x, y);

            for (o = level.objs[x][y]; o; o = o->nexthere) {
                unsigned char ref, fast = ph_shadow_objcat(o, &ref);

                CHECK("nh_objcat (table vs reference)", x, y, fast, ref);
                f |= ph_shadow_pile_bits(o->otyp);
                cat |= ref;
            }
            CHECK("nh_typ_plane", x, y, nh_typ_plane[x][y], typ);
            CHECK("move_columns.nonrock", x, y, !!(c->nonrock & bit), x && !IS_ROCK(typ));
            CHECK("move_columns.special", x, y, !!(c->special & bit), nh_typ_special(typ));
            CHECK("move_columns.door", x, y, !!(c->door & bit), typ == DOOR);
            CHECK("move_columns.occupied", x, y, !!(c->occupied & bit), NH_MON_CELL(x, y) != 0);
            CHECK("move_columns.pile", x, y, !!(c->pile & bit), f != 0);
            CHECK("move_columns.obj", x, y, !!(c->obj & bit), OBJ_AT(x, y));
            CHECK("move_columns.trap", x, y, !!(c->trap & bit), t != 0);
            CHECK("move_columns.gas", x, y, !!(c->gas & bit), gas);
            CHECK("move_columns.engr", x, y, !!(c->engr & bit), ph_shadow_engr_walk(x, y) != 0);
            CHECK("nh_move_objcat", x, y, nh_move_objcat[x][y], cat);
            CHECK("msum.move_pile", x, y, NH_SUMMARY(x, y).move_pile, f >> 13);
            CHECK("msum.move_obj_present", x, y, NH_SUMMARY(x, y).move_obj_present, OBJ_AT(x, y));
            CHECK("msum.move_trap", x, y, NH_SUMMARY(x, y).move_trap, t ? t->ttyp : 0);
            CHECK("msum.move_trap_present", x, y, NH_SUMMARY(x, y).move_trap_present, t != 0);
            CHECK("msum.move_gas", x, y, NH_SUMMARY(x, y).move_gas, gas);
            CHECK("nh_track_near", x, y, nh_track_near[x + 1][y + 1], near);
            CHECK("msum.move_track", x, y, NH_SUMMARY(x, y).move_track, near != 0);
            CHECK("msum.move_shop", x, y, NH_SUMMARY(x, y).move_shop,
                  rno >= ROOMOFFSET && rooms[rno - ROOMOFFSET].rtype >= SHOPBASE);
        }
    }
}

/* inventory and dungeon memos: each valid entry against the walk it stands for (vault.c, apply.c, dungeon.c, hack.c, o_init.c) */
extern unsigned short *nle_ocg(void);
static void
ph_shadow_memos(void)
{
    struct obj *o;
    long gold = 0, nb = 0, b = 0, g = 0;
    int leashes = 0, gf = 0, i, slot;

    for (o = invent; o; o = o->nobj) {
        if (Has_contents(o))
            gold += contained_gold(o);
        if (o->otyp == LEASH)
            leashes++;
        if (o->oclass == COIN_CLASS) {
            nb += (o->quan + 50L) / 100L;
            g = gf ? g : o->quan;
            gf = 1;
        } else if (o->otyp == BOULDER)
            b += o->owt;
        else
            nb += o->owt;
    }
    if (nh_hgold_valid && nh_hgold_gen == nh_invgen)
        CHECK("hidden_gold memo", -1, -1, nh_hgold_val, gold);
    if (nh_leash_valid && nh_leash_gen == nh_invgen)
        CHECK("leash count memo", -1, -1, nh_leash_cnt, leashes > 255 ? 255 : leashes);
    if (nh_invwt_valid) {
        CHECK("inventory weight memo (non-boulder)", -1, -1, nh_invwt_nb, nb);
        CHECK("inventory weight memo (boulders)", -1, -1, nh_invwt_boulder, b);
        CHECK("inventory gold memo", -1, -1, nh_invgold, g);
    }
    for (slot = 0; slot < 2; slot++)
        if (nh_deepest_valid & (1 << slot)) {
            schar ret = 0;
            d_level tmp;

            for (i = 0; i < nh_cur->g_dungeon_c_n_dgns; i++) {
                if (slot && i == quest_dnum)
                    continue;
                tmp.dlevel = dungeons[i].dunlev_ureached;
                if (tmp.dlevel == 0)
                    continue;
                tmp.dnum = i;
                if (depth(&tmp) > ret)
                    ret = depth(&tmp);
            }
            CHECK(slot ? "deepest level memo (no quest)" : "deepest level memo", slot, -1, nh_deepest_val[slot], ret);
        }
    {
        unsigned short *gl = nle_ocg();

        for (i = 0; i <= NUM_OBJECTS; i++) {
            CHECK("object glyph class (descr_idx, name_known)", i, -1, gl[i],
                  objects[i].oc_descr_idx << 1 | objects[i].oc_name_known);
            CHECK("name-known bitset", i, -1, (nh_cur->g_nh_ocg_nk[i >> 6] >> (i & 63)) & 1, objects[i].oc_name_known);
        }
    }
}

/* stock's acurr() (attrib.c), the reference for the engine's acurr_hot() and the status export acurr_status() */
static schar
ph_shadow_acurr_stock(int x)
{
    int tmp = (u.abon.a[x] + u.atemp.a[x] + u.acurr.a[x]);

    if (x == A_STR) {
        if (tmp >= 125 || (uarmg && uarmg->otyp == GAUNTLETS_OF_POWER))
            return (schar) 125;
        return (schar) ((tmp <= 3) ? 3 : tmp);
    } else if (x == A_CHA) {
        if (tmp < 18 && (youmonst.data->mlet == S_NYMPH || u.umonnum == PM_SUCCUBUS || u.umonnum == PM_INCUBUS))
            return (schar) 18;
    } else if (x == A_CON) {
        if (uwep && uwep->oartifact == ART_OGRESMASHER)
            return (schar) 25;
    } else if (x == A_INT || x == A_WIS) {
        if (uarmh && uarmh->otyp == DUNCE_CAP)
            return (schar) 6;
    }
    return (schar) ((tmp >= 25) ? 25 : (tmp <= 3) ? 3 : tmp);
}

/* the hero's attributes and the floor-object index (attrib.c, monmove.c) */
static void
ph_shadow_hero_objects(void)
{
    static const int status_order[6] = { A_STR, A_DEX, A_CON, A_INT, A_WIS, A_CHA };
    long st[6];
    int i, n;
    struct obj *o;

    acurr_status(st);
    for (i = 0; i < 6; i++) {
        CHECK("acurr (acurr_hot)", status_order[i], -1, ACURR(status_order[i]), ph_shadow_acurr_stock(status_order[i]));
        CHECK("acurr_status (status order)", i, -1, st[i], ph_shadow_acurr_stock(status_order[i]));
    }
    if (nh_fobj_valid && nh_fobj_count >= 0) {
        for (o = fobj, n = 0; o; o = o->nobj, n++) {
            int k = nh_fobj_lo + n;

            if (n >= nh_fobj_count)
                ph_shadow_fail("floor-object index (entries)", n, -1, nh_fobj_count, n + 1);
            CHECK("floor-object index (order)", n, -1, (long) (nh_fobj_ptr[k] == o), 1);
            CHECK("floor-object index (x)", o->ox, o->oy, nh_fobj_x[k], o->ox);
            CHECK("floor-object index (y)", o->ox, o->oy, nh_fobj_y[k], o->oy);
            CHECK("floor-object index (nh_fidx)", o->ox, o->oy, o->nh_fidx, k);
        }
        CHECK("floor-object index (entries)", -1, -1, nh_fobj_count, n);
    }
}

void
ph_shadow_audit(void)
{
    if (!program_state.in_moveloop || program_state.gameover)
        return;
    ph_shadow_movement();
    ph_shadow_memos();
    ph_shadow_hero_objects();
}
#endif /* PH_SHADOW */
