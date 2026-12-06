/* ph_build.c: start states. ph_build (pufferhack.h) hands a spec to a game waiting for a command; the window port runs
 * ph_build_run() inside the game (win/rl/winrl.cc getch_method), so whatever the construction prints or asks is answered
 * like any key (nle_build sends ESC until it is done), and the hero is then rebuilt with the game's own functions: the
 * wish parser for items, the wear/wield functions, pluslvl for experience levels, goto_level for the level.
 *
 * Spec: one command per line, '#' starts a comment. Lines run in this order whatever their order in the spec: pet,
 * clear/keep, attributes and levels, items, the rest, the level.
 *   pet none|keep|SPECIES [name=NAME]  the starting pet (default none); SPECIES: a tame one of that species (the name as in
 *                            monst.c) made beside the hero, christened NAME, in place of the starting pet
 *   lycanthropy SPECIES      werejackal, wererat or werewolf: the hero carries it (set_ulycn, the beast form's innate
 *                            intrinsics follow); dumped as 'lycn SPECIES'
 *   clear | keep             the starting inventory (default clear)
 *   xl N                     experience level (gained one at a time: HP, Pw and level intrinsics as in play)
 *   hp CUR [MAX], pw CUR [MAX]
 *   attr St|Dx|Co|In|Wi|Ch V  the status line's value (St: 3..18, 18/xx, 18/**, 19..25); a Weak hero's St and a
 *                            wounded-legged one's Dx are set one above it, as the game shows them one below the base
 *   intrinsic NAME           fire_res cold_res sleep_res disint_res shock_res poison_res acid_res stone_res drain_res
 *   status NAME N           a timed condition with N turns left: blinded confusion stunned halluc vomiting deaf foodpois
 *                            ill slimed stoned wounded_legs levitation see_invis fast invis strangled glib sleepy fumbling
 *                            sick_res see_invis telepat warning searching infravision stealth teleport teleport_control
 *                            polymorph_control regeneration energy_regeneration protection slow_digestion fast
 *                            free_action reflecting antimagic halluc_res jumping invis displaced aggravate_monster
 *   luck N, align N (alignment record), prayer N (prayer timeout), anger N (the god's anger), protection N (divine
 *                            AC), nutrition N [fainted] (u.uhunger; the hunger state follows it without the faint roll,
 *                            'fainted' puts the hero mid-faint), turn N, exp N (experience points, kept within the level's range), conduct
 *                            NAME N (u.uconduct counters: food unvegan unvegetarian gnostic weaphit killer literate
 *                            polypiles polyselfs wishes wisharti). luck is the hero's own: the +1 of a full moon and the -1 of a
 *                            Friday the 13th on the day the game runs are added to it, as the game does at its start
 *   skill NAME LEVEL         restricted|unskilled|basic|skilled|expert|master|grand master (NAME as #enhance shows it),
 *                            or +N: N advances above the role's starting level. Each step up uses skill slots as #enhance
 *                            does, so put xl first; a step below the rolled kit's level gives its slots back
 *   nospells                 forget the role's starting spells (they differ from game to game)
 *   spellage N               every spell known so far has N fewer turns of retention (a hero N turns into the game)
 *   spell NAME [RETENTION]   a known spell (book name without "spellbook of"), retention in turns (default 20000)
 *   know TEXT                discover the object type TEXT names
 *   event NAME [V]           u.uevent field (minor_oracle major_oracle read_tribute qcalled qexpelled qcompleted
 *                            uheard_tune uopened_dbridge invoked gehennom_entered uhand_of_elbereth udemigod uvibrated)
 *   achieve NAME             u.uachieve field (amulet bell book menorah enter_gehennom mines_luckstone finish_sokoban
 *                            killed_medusa)
 *   levelseed N              the level is made from this RNG seed whatever the kit before it (same N, same level)
 *   kitkeep F SEED           kit dropout (with keep): each carried item stays with probability F, an item in a container
 *                            like any other and a container while anything in it stays; the Amulet, Bell, Candelabrum and
 *                            Book always stay. The draws come from SEED in a fixed order, not from the game's RNG, so one
 *                            SEED gives kits nested across F and the game's own random stream is the same for every F
 *   killed NAME              a unique monster the hero has already killed (born, died, extinct: a special level made
 *                            later leaves it out, as for the Medusa a hero below her level has passed); Medusa also
 *                            sets killed_medusa
 *   genocide NAME            a species the hero has wiped out (the name as in monst.c; never the hero's role or race)
 *   quest NAME [V]           quest_status field (met_leader got_quest first_locate met_intermed got_final made_goal
 *                            met_nemesis killed_nemesis touched_artifact offered_artifact got_thanks leader_is_dead
 *                            not_ready pissed_off)
 *   item [FLAG ...] TEXT     TEXT as for a wish (blessed +2 gray dragon scale mail, 3 uncursed potions of healing,
 *                            the Excalibur, the Amulet of Yendor; "partly eaten" before a food's name: half its
 *                            nutrition eaten, or the FLAG left=N: N nutrition left on it, the weight to match).
 *                            FLAGs: worn wield swap twoweap quiver lring rring
 *                            unid (type not discovered) nobuc (BUC not known) noench (enchantment/charges not known)
 *                            rknown (proofing known though none is named: a kit or identified item) known (enchantment,
 *                            charges or contents known though the text shows none: an identified item)
 *                            let=C (inventory letter), in=C (inside the container with letter C, which comes first
 *                            in the spec; a container made with in= and let= keeps that letter for the items inside
 *                            it). Worn items go on in spec order.
 *   floor [unid] [nobuc] TEXT  an object (TEXT as for a wish) on the floor of the level the hero arrives on, at a random
 *                            square 2..12 steps' walk from the hero (doors and floor, no water or lava); after the level
 *   skipbad                  items the wish parser cannot make are skipped and listed in err (the build succeeds)
 *   level WHERE [at up|down|random|X,Y]   WHERE: a special level (castle medusa valley sanctum oracle bigrm minetn
 *                            minend soko1..soko4 wizard1..3 fakewiz1/2 juiblex orcus asmodeus baalz tower1..3 knox
 *                            earth air fire water astral rogue), DUNGEON:N (doom, mines, sokoban, quest, ludios,
 *                            gehennom, vlad, planes, or a dungeon's full name; N its level, or last: its bottom level,
 *                            e.g. gehennom:last for the vibrating square), DUNGEON depth N (the level
 *                            of that dungeon at depth N), or depth N (main dungeon)
 * On an error the game is left part-built: end it. */

#include <ctype.h>
#include <string.h>

#include "hack.h"
#include "qtext.h"
#include "nletypes.h"
#include "nle.h"

#define KEEN 20000 /* spell.c */
#define BERR(...) (snprintf(current_nle_ctx->build_err, sizeof current_nle_ctx->build_err, __VA_ARGS__), -1)

/* status NAME N: a timed condition with N turns left, set as the game sets it (make_blinded and company keep the display
   and the flags right); the generic ones take the timeout on the property */
static const struct { const char *name; int prop, kind; } bstatus[] = {
    { "blinded", BLINDED, 1 }, { "confusion", CONFUSION, 2 }, { "stunned", STUNNED, 3 }, { "halluc", HALLUC, 4 },
    { "vomiting", VOMITING, 5 }, { "deaf", DEAF, 6 }, { "foodpois", SICK, 7 }, { "ill", SICK, 8 }, { "slimed", SLIMED, 9 },
    { "stoned", STONED, 10 }, { "wounded_legs", WOUNDED_LEGS, 11 }, { "levitation", LEVITATION, 12 },
    { "see_invis", SEE_INVIS, 13 }, { "fast", FAST, 0 }, { "invis", INVIS, 0 }, { "strangled", STRANGLED, 0 },
    { "glib", GLIB, 0 }, { "sleepy", SLEEPY, 0 }, { "fumbling", FUMBLING, 0 },
};

static void
bstatus_set(int i, long n)
{
    switch (bstatus[i].kind) {
    case 1: make_blinded(n, FALSE); break;
    case 2: make_confused(n, FALSE); break;
    case 3: make_stunned(n, FALSE); break;
    case 4: (void) make_hallucinated(n, FALSE, 0L); break;
    case 5: make_vomiting(n, FALSE); break;
    case 6: make_deaf(n, FALSE); break;
    case 7: make_sick(n, "tainted meat", FALSE, SICK_VOMITABLE); break;
    case 8: make_sick(n, "illness", FALSE, SICK_NONVOMITABLE); break;
    case 9: make_slimed(n, (char *) 0); break;
    case 10: make_stoned(n, (char *) 0, KILLED_BY_AN, "cockatrice"); break;
    case 11: set_wounded_legs(RIGHT_SIDE, n); break;
    case 12: incr_itimeout(&HLevitation, n); float_up(); break;
    case 13: incr_itimeout(&HSee_invisible, n); set_mimic_blocking(); see_monsters(); break;
    default: set_itimeout(&u.uprops[bstatus[i].prop].intrinsic, n); break;
    }
}

static const struct { const char *name; int prop; } bprops[] = {
    { "fire_res", FIRE_RES }, { "cold_res", COLD_RES }, { "sleep_res", SLEEP_RES }, { "disint_res", DISINT_RES },
    { "shock_res", SHOCK_RES }, { "poison_res", POISON_RES }, { "acid_res", ACID_RES }, { "stone_res", STONE_RES },
    { "drain_res", DRAIN_RES }, { "sick_res", SICK_RES }, { "see_invis", SEE_INVIS }, { "telepat", TELEPAT },
    { "warning", WARNING }, { "searching", SEARCHING }, { "infravision", INFRAVISION }, { "stealth", STEALTH },
    { "teleport", TELEPORT }, { "teleport_control", TELEPORT_CONTROL }, { "polymorph_control", POLYMORPH_CONTROL },
    { "regeneration", REGENERATION }, { "energy_regeneration", ENERGY_REGENERATION }, { "protection", PROTECTION },
    { "slow_digestion", SLOW_DIGESTION }, { "fast", FAST }, { "free_action", FREE_ACTION }, { "reflecting", REFLECTING },
    { "antimagic", ANTIMAGIC }, { "halluc_res", HALLUC_RES }, { "jumping", JUMPING }, { "invis", INVIS },
    { "displaced", DISPLACED }, { "aggravate_monster", AGGRAVATE_MONSTER },
};

/* kitkeep: splitmix64 draws in [0,1); the state is the caller's (games build concurrently, on whichever thread resumes them) */
static double
kk_draw(st)
unsigned long *st;
{
    unsigned long z = (*st += 0x9E3779B97F4A7C15UL);

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9UL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBUL;
    return (double) ((z ^ (z >> 31)) >> 11) / 9007199254740992.0;
}

static boolean
kk_always(obj)
struct obj *obj;
{
    return obj->otyp == AMULET_OF_YENDOR || obj->otyp == BELL_OF_OPENING || obj->otyp == CANDELABRUM_OF_INVOCATION
           || obj->otyp == SPE_BOOK_OF_THE_DEAD;
}

/* the contents of a container: each draws in turn (a container before what it holds); the ones that go are freed;
   returns whether anything inside stays */
static boolean
kk_contents(box, keep, st)
struct obj *box;
double keep;
unsigned long *st;
{
    struct obj *obj, *next;
    boolean any = FALSE, gone = FALSE;

    for (obj = box->cobj; obj; obj = next) {
        boolean stays = kk_draw(st) < keep || kk_always(obj);

        next = obj->nobj;
        if (Has_contents(obj) && kk_contents(obj, keep, st))
            stays = TRUE;
        if (stays) {
            any = TRUE;
        } else {
            obj_extract_self(obj);
            obfree(obj, (struct obj *) 0);
            gone = TRUE;
        }
    }
    if (gone)
        box->owt = weight(box);
    return any;
}

static void
kk_kit(keep, seed)
double keep;
unsigned long seed;
{
    struct obj *obj, *next;
    unsigned long st = seed;

    for (obj = invent; obj; obj = next) {
        boolean stays = kk_draw(&st) < keep || kk_always(obj);

        next = obj->nobj;
        if (Has_contents(obj) && kk_contents(obj, keep, &st))
            stays = TRUE;
        if (!stays) {
            if (obj->owornmask)
                remove_worn_item(obj, FALSE);
            useupall(obj);
        }
    }
}

static const struct { const char *alias, *name; } bdungeons[] = {
    { "doom", "The Dungeons of Doom" }, { "main", "The Dungeons of Doom" }, { "mines", "The Gnomish Mines" },
    { "sokoban", "Sokoban" }, { "quest", "The Quest" }, { "ludios", "Fort Ludios" }, { "gehennom", "Gehennom" },
    { "vlad", "Vlad's Tower" }, { "planes", "The Elemental Planes" },
};

static char *
bnext(char **s)
{
    char *p = *s, *w;

    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p)
        return NULL;
    w = p;
    while (*p && *p != ' ' && *p != '\t')
        p++;
    if (*p)
        *p++ = 0;
    *s = p;
    return w;
}

static int
bint(const char *w, long *v)
{
    char *e;

    if (!w)
        return 0;
    *v = strtol(w, &e, 10);
    return *e == 0;
}

static int
bstr(const char *w, int *v)
{
    long n;

    if (!w)
        return 0;
    if (!strcmp(w, "18/**")) {
        *v = STR18(100);
        return 1;
    }
    if (!strncmp(w, "18/", 3) && bint(w + 3, &n) && n >= 1 && n <= 99) {
        *v = STR18(n);
        return 1;
    }
    if (bint(w, &n) && n >= 3 && n <= 25) {
        *v = n <= 18 ? (int) n : STR19(n);
        return 1;
    }
    return 0;
}

static int
bconduct(const char *f, long n)
{
#define F(x) if (!strcmp(f, #x)) { u.uconduct.x = n; return 1; }
    F(food) F(unvegan) F(unvegetarian) F(gnostic) F(weaphit) F(literate) F(polypiles) F(polyselfs) F(wishes) F(wisharti)
#undef F
    if (!strcmp(f, "killer")) { u.uconduct.killcount = n; return 1; }
    return 0;
}

static int
bevent(const char *f, int v)
{
#define F(x) if (!strcmp(f, #x)) { u.uevent.x = v; return 1; }
    F(minor_oracle) F(major_oracle) F(read_tribute) F(qcalled) F(qexpelled) F(qcompleted) F(uheard_tune)
    F(uopened_dbridge) F(invoked) F(gehennom_entered) F(uhand_of_elbereth) F(udemigod) F(uvibrated)
#undef F
    return 0;
}

static int
bachieve(const char *f)
{
#define F(x) if (!strcmp(f, #x)) { u.uachieve.x = 1; return 1; }
    F(amulet) F(bell) F(book) F(menorah) F(enter_gehennom) F(mines_luckstone) F(finish_sokoban) F(killed_medusa)
#undef F
    return 0;
}

static int
bkilled(const char *f)
{
    int m = name_to_mon(f);

    if (m < LOW_PM || !(mons[m].geno & G_UNIQ))
        return 0;
    if (mvitals[m].born < 1)
        mvitals[m].born = 1;
    if (mvitals[m].died < 1)
        mvitals[m].died = 1;
    mvitals[m].mvflags |= G_EXTINCT;
    if (m == PM_MEDUSA)
        u.uachieve.killed_medusa = 1;
    return 1;
}

/* a tame SPECIES beside the hero, named NAME (NULL: none); 0 when no species has that name */
static int
bpet(const char *f, const char *name)
{
    int m = name_to_mon(f);
    struct monst *mtmp;

    if (m < LOW_PM || strcmpi(mons[m].mname, f))
        return 0;
    mtmp = makemon(&mons[m], u.ux, u.uy, MM_EDOG);
    if (!mtmp)
        return 0;
    initedog(mtmp);
    if (name && *name)
        christen_monst(mtmp, name);
    return 1;
}

static int
blycn(const char *f)
{
    static const int beasts[] = { PM_WEREJACKAL, PM_WERERAT, PM_WEREWOLF };
    int i;

    for (i = 0; i < SIZE(beasts); i++)
        if (!strcmpi(mons[beasts[i]].mname, f)) {
            set_ulycn(beasts[i]);
            return 1;
        }
    return 0;
}

static int
bgenocide(const char *f)
{
    int m = name_to_mon(f);

    if (m < LOW_PM || strcmpi(mons[m].mname, f) || !(mons[m].geno & G_GENO) || m == urole.malenum || m == urole.femalenum
        || m == urace.malenum || m == urace.femalenum)
        return 0;
    mvitals[m].mvflags |= G_GENOD | G_NOCORPSE;
    reset_rndmonst(m);
    return 1;
}

static int
bquest(const char *f, int v)
{
#define F(x) if (!strcmp(f, #x)) { quest_status.x = v; return 1; }
    F(met_leader) F(got_quest) F(first_locate) F(met_intermed) F(got_final) F(made_goal) F(met_nemesis)
    F(killed_nemesis) F(touched_artifact) F(offered_artifact) F(got_thanks) F(leader_is_dead) F(not_ready) F(pissed_off)
#undef F
    return 0;
}

static int
bskill_level(const char *w)
{
    static const char *const names[] = { "restricted", "unskilled", "basic", "skilled", "expert", "master", "grand master" };
    int i;

    if (w[0] == '+' && w[1] >= '0' && w[1] <= '9' && !w[2])
        return 100 + (w[1] - '0'); /* that many levels above the role's starting level */
    for (i = 0; i < SIZE(names); i++)
        if (!strcmpi(w, names[i]))
            return i;
    return -1;
}

/* the object type TEXT names: an object's name, or a class word and its name ("wand of digging"); 0 when none or several do */
static int
know_type(const char *text)
{
    static const struct {
        char cls;
        const char *pre;
    } pres[] = { { WAND_CLASS, "wand of " }, { RING_CLASS, "ring of " }, { POTION_CLASS, "potion of " },
                 { SCROLL_CLASS, "scroll of " }, { SPBOOK_CLASS, "spellbook of " } };
    int i, k, found = 0;

    for (i = 1; i < NUM_OBJECTS; i++) {
        const char *nm = OBJ_NAME(objects[i]);

        if (!nm)
            continue;
        if (!strcmpi(text, nm)) {
            if (found)
                return 0;
            found = i;
            continue;
        }
        for (k = 0; k < SIZE(pres); k++)
            if (objects[i].oc_class == pres[k].cls && !strncmpi(text, pres[k].pre, strlen(pres[k].pre))
                && !strcmpi(text + strlen(pres[k].pre), nm)) {
                if (found)
                    return 0;
                found = i;
            }
    }
    return found;
}

/* the wish parser picks at random among the objects whose name or appearance matches ("Amulet of Yendor" is also the
   imitation's appearance): when TEXT names an object type, parse again until it makes that type */
static struct obj *
bwish(char *text)
{
    struct obj *otmp = 0;
    boolean wiz = wizard;
    char copy[BUFSZ];
    int i, tries, named = 0;

    /* only a name that is also the appearance of another object of its class is ambiguous (the Amulet of Yendor) */
    for (i = 1; i < NUM_OBJECTS && !named; i++) {
        const char *nm = OBJ_NAME(objects[i]);
        int j;

        if (!nm || !strstri(text, nm))
            continue;
        for (j = 1; j < NUM_OBJECTS; j++)
            if (j != i && objects[j].oc_class == objects[i].oc_class && OBJ_DESCR(objects[j])
                && !strcmpi(OBJ_DESCR(objects[j]), nm)) {
                named = i;
                break;
            }
    }
    wizard = TRUE; /* the real Amulet, the invocation items and quest artifacts */
    for (tries = 0; tries < 50; tries++) {
        Strcpy(copy, text);
        otmp = readobjnam(copy, (struct obj *) 0);
        if (!otmp || otmp == &zeroobj) {
            otmp = 0;
            break;
        }
        if (!named || otmp->otyp == named)
            break;
        if (otmp->oartifact)
            artifact_exists(otmp, safe_oname(otmp), FALSE);
        dealloc_obj(otmp);
        otmp = 0;
    }
    wizard = wiz;
    return otmp;
}

static int
blevel(char *where, d_level *out)
{
    s_level *sl;
    char *colon = strchr(where, ':');
    int i;

    if (colon) {
        const char *dn = where;
        long n;

        *colon = 0;
        for (i = 0; i < SIZE(bdungeons); i++)
            if (!strcmpi(where, bdungeons[i].alias))
                dn = bdungeons[i].name;
        for (i = 0; i < MAXDUNGEON && dungeons[i].dname[0]; i++)
            if (!strcmpi(dungeons[i].dname, dn))
                break;
        if (i < MAXDUNGEON && dungeons[i].dname[0] && !strcmp(colon + 1, "last"))
            n = dungeons[i].num_dunlevs;
        else if (i == MAXDUNGEON || !dungeons[i].dname[0] || !bint(colon + 1, &n) || n < 1 || n > dungeons[i].num_dunlevs)
            return BERR("level %s:%s: no such dungeon level", where, colon + 1);
        out->dnum = i;
        out->dlevel = (xchar) n;
        return 0;
    }
    if ((sl = find_level(where)) != 0) {
        *out = sl->dlevel;
        return 0;
    }
    return BERR("level %s: no such special level", where);
}

/* the container with letter LET: a carried one, or one inside a carried one (it keeps the letter it was given) */
static struct obj *
bcontainer(struct obj *list, int let, int top)
{
    struct obj *o, *f;

    for (o = list; o; o = o->nobj)
        if (o->invlet == let && (top || Is_container(o)))
            return o;
    for (o = list; o; o = o->nobj)
        if (Has_contents(o) && (f = bcontainer(o->cobj, let, 0)) != 0)
            return f;
    return (struct obj *) 0;
}

/* what destroys a bag of holding it is put in, at any depth (pickup.c mbag_explodes without its odds) */
static int
bblows(struct obj *obj)
{
    struct obj *o;

    if (obj->otyp == BAG_OF_HOLDING || ((obj->otyp == WAN_CANCELLATION || obj->otyp == BAG_OF_TRICKS) && obj->spe > 0))
        return 1;
    for (o = Has_contents(obj) ? obj->cobj : 0; o; o = o->nobj)
        if (bblows(o))
            return 1;
    return 0;
}

/* item flags: the wear masks they ask for */
enum { BW_WORN = 1, BW_WIELD = 2, BW_SWAP = 4, BW_QUIVER = 8, BW_LRING = 16, BW_RRING = 32, BW_TWOWEAP = 64,
       BW_UNID = 128, BW_NOBUC = 256, BW_NOENCH = 512, BW_EATEN = 1024, BW_RKNOWN = 2048, BW_KNOWN = 4096 };

/* an enchantment (+N, -N) or charges ((N:M)) in an item's text */
static int
btext_shows_known(const char *text)
{
    const char *p;

    for (p = text; *p; p++)
        if (((*p == '+' || *p == '-') && p[1] >= '0' && p[1] <= '9' && (p == text || p[-1] == ' '))
            || (*p == '(' && p[1] >= '0' && p[1] <= '9'))
            return 1;
    return 0;
}

static int
bitem(char *rest)
{
    int fl = 0, let = 0, in = 0, left = 0;
    char *p = rest, text[BUFSZ];
    struct obj *otmp, *o2;

    for (;;) {
        char *q = p, *e;
        size_t len;

        while (*q == ' ' || *q == '\t')
            q++;
        for (e = q; *e && *e != ' ' && *e != '\t'; e++)
            ;
        len = (size_t) (e - q);
        if (!len)
            return BERR("item: no text");
#define IS(s) (len == sizeof s - 1 && !strncmp(q, s, len))
        if (IS("worn")) fl |= BW_WORN;
        else if (IS("wield")) fl |= BW_WIELD;
        else if (IS("swap")) fl |= BW_SWAP;
        else if (IS("twoweap")) fl |= BW_SWAP | BW_TWOWEAP;
        else if (IS("quiver")) fl |= BW_QUIVER;
        else if (IS("lring")) fl |= BW_LRING;
        else if (IS("rring")) fl |= BW_RRING;
        else if (IS("unid")) fl |= BW_UNID;
        else if (IS("nobuc")) fl |= BW_NOBUC;
        else if (IS("noench")) fl |= BW_NOENCH;
        else if (IS("rknown")) fl |= BW_RKNOWN;
        else if (IS("known")) fl |= BW_KNOWN;
        else if (len == 5 && !strncmp(q, "let=", 4) && letter(q[4])) let = q[4];
        else if (len == 4 && !strncmp(q, "in=", 3) && letter(q[3])) in = q[3];
        else if (len > 5 && !strncmp(q, "left=", 5) && digit(q[5])) left = atoi(q + 5), fl |= BW_EATEN;
        else {
            p = q;
            break;
        }
#undef IS
        p = e;
    }
    Strcpy(text, p);
    {
        char *pe = strstri(text, "partly eaten ");

        if (pe) /* the wish parser does not know the words: the object, then half its nutrition eaten */
            memmove(pe, pe + 13, strlen(pe + 13) + 1), fl |= BW_EATEN;
    }
    if (!(otmp = bwish(text)))
        return BERR("item %s: the wish parser made nothing", p);
    if (otmp->otyp == EGG) { /* a carried egg that had a species hatched within 200 turns (mkobj.c, timeout.c) */
        kill_egg(otmp);
        otmp->corpsenm = NON_PM;
    }
    if (!digit(*p) && otmp->quan > 1 && otmp->oclass != COIN_CLASS) { /* no count: one (mksobj stacks some food and ammo) */
        otmp->quan = 1;
        otmp->owt = weight(otmp);
    }
    if ((fl & BW_EATEN) && otmp->oclass == FOOD_CLASS && otmp->otyp != TIN) {
        int full = otmp->otyp == CORPSE ? mons[otmp->corpsenm].cnutrit : objects[otmp->otyp].oc_nutrition;

        if (otmp->otyp == LEMBAS_WAFER && Race_if(PM_ELF)) /* eat.c obj_nutrition: the races' lembas and cram */
            full += full / 4;
        else if (otmp->otyp == LEMBAS_WAFER && Race_if(PM_ORC))
            full -= full / 4;
        else if (otmp->otyp == CRAM_RATION && Race_if(PM_DWARF))
            full += full / 6;
        otmp->oeaten = left > 0 ? (left < full ? left : full) : full / 2 > 0 ? full / 2 : 1; /* left=N, else half */
        otmp->owt = weight(otmp);
    }
    if (Is_container(otmp) && Has_contents(otmp)) {
        delete_contents(otmp); /* a wished-for box or bag comes with random contents; the spec says what is inside */
        otmp->owt = weight(otmp);
    }
    otmp->dknown = 1;
    otmp->bknown = !(fl & BW_NOBUC);
    /* the hero knows the enchantment, charges or contents when the text shows them (+N, (N:M), a tin's "of"); objects
       whose type has no such field count as known, as mksobj makes them */
    otmp->known = !objects[otmp->otyp].oc_uses_known || (fl & BW_KNOWN) != 0
                  || (!(fl & BW_NOENCH) && (btext_shows_known(text) || (otmp->otyp == TIN && strstri(text, " of "))));
    /* the hero knows the proofing it names, or that of a kit or identified item (u_init.c, fully_identify_obj) */
    otmp->rknown = (fl & BW_RKNOWN) != 0 || strstri(text, "proof ") != 0 || strstri(text, "fixed ") != 0;
    if (!(fl & BW_UNID) && OBJ_DESCR(objects[otmp->otyp])) /* a type with no appearance is never "discovered" */
        discover_object(otmp->otyp, TRUE, FALSE);
    if (in) {
        struct obj *box = bcontainer(invent, in, 1), *up;
        int holding = 0;

        for (up = box; up; up = up->where == OBJ_CONTAINED ? up->ocontainer : 0)
            holding |= up->otyp == BAG_OF_HOLDING;
        if (!box || !Is_container(box) || box->otyp == BAG_OF_TRICKS || (holding && bblows(otmp))
            /* as pickup.c in_container: these "cannot be confined in such trappings" (a buried container rotting
               away would bury its contents forever: rot_organic loops on the one that resists) */
            || otmp->otyp == AMULET_OF_YENDOR || otmp->otyp == CANDELABRUM_OF_INVOCATION
            || otmp->otyp == BELL_OF_OPENING || otmp->otyp == SPE_BOOK_OF_THE_DEAD
            || (fl & ~(BW_UNID | BW_NOBUC | BW_NOENCH | BW_EATEN | BW_RKNOWN | BW_KNOWN))) {
            obfree(otmp, (struct obj *) 0);
            return BERR("item in=%c %s: no such container, or it cannot hold that", in, p);
        }
        otmp->nomerge = 1; /* the stacks inside stay as the human had them */
        otmp = add_to_container(box, otmp);
        otmp->nomerge = 0;
        otmp->invlet = let; /* the letter it had when last carried; in= finds a container inside by it */
        box->cknown = 1;    /* the hero has seen inside */
        for (up = box; up; up = up->where == OBJ_CONTAINED ? up->ocontainer : 0)
            up->owt = weight(up);
        return 0;
    }
    otmp->nomerge = 1; /* the human's separate stacks stay separate (they differ in what was known about them) */
    otmp = addinv(otmp);
    otmp->nomerge = 0;
    if (let && otmp->invlet != let) {
        for (o2 = invent; o2; o2 = o2->nobj)
            if (o2 != otmp && o2->invlet == let)
                o2->invlet = otmp->invlet;
        otmp->invlet = let;
    }
    if (fl & BW_WIELD)
        setuwep(otmp);
    if (fl & BW_SWAP)
        setuswapwep(otmp);
    if (fl & BW_TWOWEAP)
        u.twoweap = 1;
    if (fl & BW_QUIVER)
        setuqwep(otmp);
    if (fl & (BW_WORN | BW_LRING | BW_RRING)) {
        long mask = 0L;

        if (otmp->oclass == ARMOR_CLASS) {
            static const long armcat[] = { W_ARM, W_ARMS, W_ARMH, W_ARMG, W_ARMF, W_ARMC, W_ARMU };
            mask = armcat[objects[otmp->otyp].oc_armcat];
        } else if (otmp->oclass == AMULET_CLASS) {
            mask = W_AMUL;
        } else if (otmp->oclass == RING_CLASS) {
            mask = (fl & BW_RRING) ? RIGHT_RING : (fl & BW_LRING) ? LEFT_RING : !uleft ? LEFT_RING : RIGHT_RING;
        } else if (otmp->otyp == BLINDFOLD || otmp->otyp == TOWEL || otmp->otyp == LENSES) {
            Blindf_on(otmp);
            return 0;
        } else {
            return BERR("item %s: cannot be worn", p);
        }
        if (uarm && mask == W_ARMU)
            return BERR("item %s: a shirt goes on before body armor", p);
        ph_wear_now(otmp, mask);
    }
    return 0;
}

/* an object's true fields after its inv or in line: what the game holds, whatever the hero knows of it */
STATIC_OVL int
bdump_obj(struct obj *o, char *buf, int cap, int n)
{
    return n + snprintf(buf + (n < cap ? n : cap), n < cap ? cap - n : 0,
                        "obj otyp=%d quan=%ld buc=%d spe=%d recharged=%d eroded=%d eroded2=%d proof=%d greased=%d bknown=%d "
                        "known=%d dknown=%d rknown=%d worn=%lx owt=%u\n",
                        o->otyp, o->quan, o->blessed ? 1 : o->cursed ? -1 : 0, o->spe, o->recharged, o->oeroded,
                        o->oeroded2, o->oerodeproof, o->greased, o->bknown, o->known, o->dknown, o->rknown,
                        (unsigned long) o->owornmask, o->owt);
}

/* ph_hero_dump (pufferhack.h): what a start state holds that no observation shows, one line each: 'slots N' (free skill
   slots), 'skill NAME LEVEL' (0 restricted .. 6 grand master, the skills the role can train), 'spell NAME RETENTION',
   'inv C TEXT<tab>OTYP' (each carried object as the hero sees it, and the object type number it really is) and
   'in C TEXT<tab>OTYP' (inside the container with letter C; a container inside another is followed by its own lines), each
   followed by its 'obj' line of true fields; then the rest of the hero's truth for checking a tracker: 'hero ROLE RACE
   GENDER ALIGN0 ALIGN', turn, xl, exp, moon, friday13, enc, speed,
   nutrition, hunger, moreluck, protection, spellprot, hp, pw, gold, 'attr I base max cur', 'prop I intrinsic= extrinsic=
   blocked= timeout=', 'event NAME V', 'achieve NAME', conduct, 'killed NAME' (uniques), 'lycn SPECIES' (u.ulycn), 'pet NAME
   tame= name=', 'disco OTYP NAME' (the discoveries list) and 'called OTYP TEXT' */
static int
bdump_in(struct obj *box, int let, char *buf, int cap, int n)
{
    struct obj *o;

    for (o = box->cobj; o; o = o->nobj) {
        n += snprintf(buf + (n < cap ? n : cap), n < cap ? cap - n : 0, "in %c %s\t%d\n", let, doname(o), o->otyp);
        n = bdump_obj(o, buf, cap, n);
        if (Has_contents(o))
            n = bdump_in(o, o->invlet ? o->invlet : '?', buf, cap, n);
    }
    return n;
}

extern int FDECL(ph_dump_disco, (char *, int, int));

int
ph_build_dump(buf, cap)
char *buf;
int cap;
{
    struct obj *o;
    int i, n = 0;

#define BD(...) (n += snprintf(buf + (n < cap ? n : cap), n < cap ? cap - n : 0, __VA_ARGS__))
    BD("slots %d\n", u.weapon_slots);
    for (i = P_FIRST_WEAPON; i < P_NUM_SKILLS; i++)
        if (P_SKILL(i) != P_ISRESTRICTED)
            BD("skill %s %d\n", ph_skill_name(i), P_SKILL(i));
    for (i = 0; i < MAXSPELL && spl_book[i].sp_id != NO_SPELL; i++)
        BD("spell %s %d\n", OBJ_NAME(objects[spl_book[i].sp_id]), spl_book[i].sp_know);
    BD("luck %d\nalign %d\nprayer %d\nanger %d\n", u.uluck, u.ualign.record, u.ublesscnt, u.ugangr);
    for (i = LOW_PM; i < NUMMONS; i++)
        if (mvitals[i].mvflags & G_GENOD)
            BD("genocided %s\n", mons[i].mname);
    for (o = invent; o; o = o->nobj) {
        BD("inv %c %s\t%d\n", o->invlet, doname(o), o->otyp);
        n = bdump_obj(o, buf, cap, n);
    }
    /* the rest of the hero's truth, for checking what a tracker made of a game (PufferHack-Data scoreboard.py) */
    BD("hero %s %s %s %s %s\n", urole.filecode, urace.filecode, genders[flags.female].filecode,
       aligns[1 - u.ualignbase[A_ORIGINAL]].filecode, aligns[1 - u.ualign.type].filecode);
    BD("turn %ld\nxl %d\nexp %ld\nnutrition %d\nhunger %d\nmoreluck %d\nprotection %d\nspellprot %d\n", moves, u.ulevel,
       u.uexp, u.uhunger, u.uhs, u.moreluck, u.ublessed, u.uspellprot);
    BD("moon %d\nfriday13 %d\n", flags.moonphase, flags.friday13); /* the day's base Luck: +1 full moon, -1 Friday the 13th */
    BD("enc %d\nspeed %d\n", near_capacity(), youmonst.data->mmove); /* encumbrance 0..5; the form's base speed */
    BD("hp %d %d\npw %d %d\ngold %ld\n", Upolyd ? u.mh : u.uhp, Upolyd ? u.mhmax : u.uhpmax, u.uen, u.uenmax, money_cnt(invent));
    for (i = 0; i < A_MAX; i++)
        BD("attr %d base %d max %d cur %d\n", i, ABASE(i), AMAX(i), ACURR(i));
    for (i = 1; i <= LAST_PROP; i++)
        if (u.uprops[i].intrinsic || u.uprops[i].extrinsic || u.uprops[i].blocked)
            BD("prop %d intrinsic=%lx extrinsic=%lx blocked=%lx timeout=%ld\n", i, (unsigned long) u.uprops[i].intrinsic,
               (unsigned long) u.uprops[i].extrinsic, (unsigned long) u.uprops[i].blocked,
               (long) (u.uprops[i].intrinsic & TIMEOUT));
#define EV(f) if (u.uevent.f) BD("event %s %d\n", #f, (int) u.uevent.f)
    EV(minor_oracle); EV(major_oracle); EV(read_tribute); EV(qcalled); EV(qexpelled); EV(qcompleted); EV(uheard_tune);
    EV(uopened_dbridge); EV(invoked); EV(gehennom_entered); EV(uhand_of_elbereth); EV(udemigod); EV(uvibrated);
    EV(ascended);
#undef EV
#define AC(f) if (u.uachieve.f) BD("achieve %s\n", #f)
    AC(amulet); AC(bell); AC(book); AC(menorah); AC(enter_gehennom); AC(ascended); AC(mines_luckstone); AC(finish_sokoban);
    AC(killed_medusa);
#undef AC
    BD("conduct food %ld vegan %ld vegetarian %ld gnostic %ld weaphit %ld killer %ld literate %ld polypiles %ld polyselfs %ld "
       "wishes %ld wisharti %ld\n", u.uconduct.food, u.uconduct.unvegan, u.uconduct.unvegetarian, u.uconduct.gnostic,
       u.uconduct.weaphit, u.uconduct.killcount, u.uconduct.literate, u.uconduct.polypiles, u.uconduct.polyselfs,
       u.uconduct.wishes, u.uconduct.wisharti);
    for (i = LOW_PM; i < NUMMONS; i++)
        if ((mons[i].geno & G_UNIQ) && mvitals[i].died)
            BD("killed %s\n", mons[i].mname);
    if (u.ulycn >= LOW_PM)
        BD("lycn %s\n", mons[u.ulycn].mname);
    {
        struct monst *m;

        for (m = fmon; m; m = m->nmon)
            if (!DEADMONSTER(m) && m->mtame)
                BD("pet %s tame=%d name=%s\n", m->data->mname, m->mtame, has_mname(m) ? MNAME(m) : "");
    }
    n = ph_dump_disco(buf, cap, n);
#undef BD
    for (o = invent; o; o = o->nobj)
        if (Has_contents(o))
            n = bdump_in(o, o->invlet, buf, cap, n);
    return n;
}

/* floor TEXT: the object on a random square 2..12 steps' walk (8 directions over doors, floor and ice) from the hero */
STATIC_OVL int
bfloor(char *rest)
{
    unsigned char dist[COLNO][ROWNO]; /* per call: games build concurrently on other threads */
    xchar qx[COLNO * ROWNO], qy[COLNO * ROWNO];
    int unid = 0, nobuc = 0, head = 0, tail = 0, ncand = 0, k, x, y;
    char *p = rest, text[BUFSZ];
    struct obj *otmp;

    for (;;) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!strncmp(p, "unid ", 5)) unid = 1, p += 5;
        else if (!strncmp(p, "nobuc ", 6)) nobuc = 1, p += 6;
        else break;
    }
    Strcpy(text, p);
    memset(dist, 0xff, sizeof dist);
    dist[u.ux][u.uy] = 0, qx[tail] = u.ux, qy[tail++] = u.uy;
    while (head < tail) {
        int cx = qx[head], cy = qy[head++];
        for (k = 0; k < 8; k++) {
            x = cx + xdir[k], y = cy + ydir[k];
            if (!isok(x, y) || dist[x][y] != 0xff || !ACCESSIBLE(TYP_AT(x, y)) || is_pool(x, y) || is_lava(x, y))
                continue;
            dist[x][y] = (unsigned char) (dist[cx][cy] + 1);
            if (dist[x][y] < 12)
                qx[tail] = x, qy[tail++] = y;
            if (dist[x][y] >= 2 && !sobj_at(BOULDER, x, y))
                ncand++;
        }
    }
    if (!ncand)
        return BERR("floor %s: no square 2..12 steps from the hero", text);
    k = rn2(ncand);
    for (x = 1; x < COLNO; x++)
        for (y = 0; y < ROWNO; y++)
            if (dist[x][y] != 0xff && dist[x][y] >= 2 && !sobj_at(BOULDER, x, y) && !k--)
                goto found;
    return BERR("floor %s: lost the square", text);
found:
    if (!(otmp = bwish(text)))
        return BERR("floor %s: the wish parser made nothing", text);
    otmp->bknown = !nobuc;
    otmp->known = 1;
    otmp->rknown = 1;
    if (!unid)
        discover_object(otmp->otyp, TRUE, FALSE);
    place_object(otmp, x, y);
    newsym(x, y);
    return 0;
}

void
ph_build_run()
{
    nle_ctx_t *nle = current_nle_ctx;
    char *buf, *line, *next, *w;
    int pass, keep_inv = 0, keep_pet = 0, err = 0, skipbad = 0, geno = 0;
    char skipped[256]; /* per call: games build concurrently on other threads */
    long n, m;
    d_level target;
    int have_target = 0, at = 0, atx = 0, aty = 0; /* at: 0 random, 1 up stairs, 2 down stairs, 3 X,Y */
    int have_lseed = 0, nfloor = 0, i, attrv[A_MAX] = { 0 };
    boolean pick;
    unsigned long lseed = 0;
    char floors[8][BUFSZ];

    nle->build_err[0] = 0;
    skipped[0] = 0;
    buf = dupstr(nle->build_spec ? nle->build_spec : "");
    /* pass 0: pet and inventory; 1: attributes, levels, intrinsics, skills, spells; 2: items; 3: the rest; then the level */
    for (pass = 0; pass < 4 && !err; pass++) {
        char *copy = dupstr(buf);

        if (pass == 1) {
            struct monst *mtmp;
            struct obj *obj, *nobj;

            if (!keep_pet)
                for (mtmp = fmon; mtmp; mtmp = mtmp->nmon)
                    if (!DEADMONSTER(mtmp) && mtmp->mtame)
                        mongone(mtmp);
            if (!keep_inv) {
                extern unsigned char ph_disco_src[NUM_OBJECTS];
                int i;

                for (obj = invent; obj; obj = nobj) {
                    nobj = obj->nobj;
                    if (obj->owornmask)
                        remove_worn_item(obj, FALSE);
                    useupall(obj);
                }
                /* the kit's own types go with it (u_init.c ini_inv discovers them); the role's and race's stay */
                for (i = 1; i < NUM_OBJECTS; i++)
                    if (ph_disco_src[i] == 1 && objects[i].oc_name_known) {
                        objects[i].oc_name_known = 0;
                        objects[i].oc_pre_discovered = 0;
                        undiscover_object(i);
                    }
            }
        }
        for (line = copy; line && !err; line = next) {
            char *p;

            next = strchr(line, '\n');
            if (next)
                *next++ = 0;
            p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '#')
                continue;
            if (!(w = bnext(&p)))
                continue;
            if (!strcmp(w, "pet")) {
                char *nm = strstr(p, " name="), *e;

                if (nm) {
                    *nm = 0;
                    nm += 6;
                }
                while (*p == ' ')
                    p++;
                for (e = p + strlen(p); e > p && e[-1] == ' ';)
                    *--e = 0;
                if (!*p)
                    err = BERR("pet: none, keep or SPECIES [name=NAME]");
                else if (!strcmp(p, "none") || !strcmp(p, "keep")) {
                    if (pass == 0)
                        keep_pet = !strcmp(p, "keep");
                } else if (pass == 0 && (name_to_mon(p) < LOW_PM || strcmpi(mons[name_to_mon(p)].mname, p)))
                    err = BERR("pet %s: not a species", p);
                else if (pass == 3 && !bpet(p, nm))
                    err = BERR("pet %s: could not be made", p);
            } else if (!strcmp(w, "clear") || !strcmp(w, "keep")) {
                if (pass == 0)
                    keep_inv = !strcmp(w, "keep");
            } else if (!strcmp(w, "xl")) {
                if (!bint(bnext(&p), &n) || n < 1 || n > MAXULEV)
                    err = BERR("xl: 1..%d", MAXULEV);
                else if (pass == 1)
                    while (u.ulevel < n)
                        pluslvl(FALSE);
            } else if (!strcmp(w, "exp")) {
                /* experience points, within the current level's range (xl comes first) */
                if (!bint(bnext(&p), &n) || n < 0)
                    err = BERR("exp N");
                else if (pass == 3) {
                    long lo = u.ulevel > 1 ? newuexp(u.ulevel - 1) : 0, hi = newuexp(u.ulevel) - 1;

                    u.uexp = n < lo ? lo : n > hi ? hi : n;
                }
            } else if (!strcmp(w, "conduct")) {
                char *f = bnext(&p);

                if (!f || !bint(bnext(&p), &n) || n < 0)
                    err = BERR("conduct NAME N");
                else if (pass == 3 && !bconduct(f, n))
                    err = BERR("conduct %s: unknown (food unvegan unvegetarian gnostic weaphit killer literate polypiles polyselfs wishes wisharti)", f);
            } else if (!strcmp(w, "hp") || !strcmp(w, "pw")) {
                int hp = (w[0] == 'h');
                if (!bint(bnext(&p), &n) || n < (hp ? 1 : 0))
                    err = BERR("%s: CUR [MAX]", w);
                else {
                    char *mw = bnext(&p);
                    m = n;
                    if (mw && (!bint(mw, &m) || m < n))
                        err = BERR("%s: MAX below CUR", w);
                    else if (pass == 3) {
                        if (hp)
                            u.uhpmax = (int) m, u.uhp = (int) n;
                        else
                            u.uenmax = (int) m, u.uen = (int) n;
                    }
                }
            } else if (!strcmp(w, "attr")) {
                static const char *const an[] = { "St", "In", "Wi", "Dx", "Co", "Ch" }; /* A_STR..A_CHA */
                char *a = bnext(&p), *v = bnext(&p);
                int i, val;
                long l;

                for (i = 0; i < A_MAX && a && strcmp(a, an[i]); i++)
                    ;
                if (i == A_MAX || !a || !v)
                    err = BERR("attr: St|Dx|Co|In|Wi|Ch VALUE");
                else if (i == A_STR ? !bstr(v, &val) : !(bint(v, &l) && l >= 3 && l <= 25 && ((val = (int) l), 1)))
                    err = BERR("attr %s %s: out of range", a, v);
                else if (pass == 1)
                    ABASE(i) = AMAX(i) = (schar) val, attrv[i] = val;
            } else if (!strcmp(w, "intrinsic")) {
                char *v = bnext(&p);
                int i;

                for (i = 0; i < SIZE(bprops) && v && strcmp(v, bprops[i].name); i++)
                    ;
                if (!v || i == SIZE(bprops))
                    err = BERR("intrinsic %s: unknown", v ? v : "");
                else if (pass == 1)
                    u.uprops[bprops[i].prop].intrinsic |= FROMOUTSIDE;
            } else if (!strcmp(w, "status")) {
                char *v = bnext(&p);
                int i;

                for (i = 0; i < SIZE(bstatus) && v && strcmp(v, bstatus[i].name); i++)
                    ;
                if (!v || i == SIZE(bstatus))
                    err = BERR("status %s: unknown", v ? v : "");
                else if (!bint(bnext(&p), &n) || n < 1)
                    err = BERR("status %s: turns left, 1 or more", v);
                else if (pass == 3) /* after the items: a blindfold's or a ring's effect is theirs */
                    bstatus_set(i, (long) n);
            } else if (!strcmp(w, "nutrition")) {
                const char *f;

                if (!bint(bnext(&p), &n))
                    err = BERR("nutrition: a number");
                else if ((f = bnext(&p)) != 0 && strcmp(f, "fainted"))
                    err = BERR("nutrition N [fainted]");
                else if (pass == 3) {
                    /* the state follows the count: newuhs's faint roll is skipped (multi < 0) unless the spec says the
                     * hero is mid-faint, when newuhs faints a hero who was not yet Weak for sure (eat.c) */
                    u.uhunger = (int) n;
                    if (f)
                        newuhs(FALSE);
                    else
                        multi = -1, newuhs(FALSE), multi = 0;
                }
            } else if (!strcmp(w, "luck") || !strcmp(w, "align") || !strcmp(w, "prayer") || !strcmp(w, "anger")
                       || !strcmp(w, "protection") || !strcmp(w, "turn")) {
                if (!bint(bnext(&p), &n))
                    err = BERR("%s: a number", w);
                else if (!strcmp(w, "luck") && (n < LUCKMIN || n > LUCKMAX))
                    err = BERR("luck: -10..10");
                else if (!strcmp(w, "turn") && n < 1)
                    err = BERR("turn: >= 1");
                else if (!strcmp(w, "anger") && n < 0)
                    err = BERR("anger: >= 0");
                else if (pass == 3) {
                    if (!strcmp(w, "luck")) {
                        n += (flags.moonphase == FULL_MOON) - (flags.friday13 != 0);
                        u.uluck = (schar) (n > LUCKMAX ? LUCKMAX : n < LUCKMIN ? LUCKMIN : n);
                    } else if (!strcmp(w, "align"))
                        u.ualign.record = n;
                    else if (!strcmp(w, "prayer"))
                        u.ublesscnt = (int) n;
                    else if (!strcmp(w, "anger"))
                        u.ugangr = (int) n;
                    else if (!strcmp(w, "protection")) {
                        u.ublessed = (int) n;
                        if (n > 0)
                            HProtection |= FROMOUTSIDE;
                    } else
                        moves = monstermoves = n;
                }
            } else if (!strcmp(w, "skill")) {
                /* the level is the last word; the name is everything before it ("grand master" is two) */
                char *s = p, *end;
                int lev, sk;

                while (*s == ' ')
                    s++;
                end = s + strlen(s);
                while (end > s && end[-1] == ' ')
                    *--end = 0;
                lev = -1;
                {
                    char *gm = strstr(s, " grand master");
                    char *sp = gm && !gm[13] ? gm : strrchr(s, ' ');
                    if (sp) {
                        *sp = 0;
                        lev = bskill_level(sp + 1);
                    }
                }
                sk = ph_skill_index(s);
                if (lev < 0 || sk < 0)
                    err = BERR("skill %s: unknown skill or level", s);
                else if (pass == 1)
                    ph_skill_set(sk, lev >= 100 ? min(P_SKILL(sk) + lev - 100, P_GRAND_MASTER) : lev);
            } else if (!strcmp(w, "nospells")) {
                if (pass == 1) {
                    int i;

                    for (i = 0; i < MAXSPELL; i++)
                        spl_book[i].sp_id = NO_SPELL, spl_book[i].sp_lev = 0, spl_book[i].sp_know = 0;
                }
            } else if (!strcmp(w, "spellage")) {
                if (!bint(bnext(&p), &n) || n < 0)
                    err = BERR("spellage: turns");
                else if (pass == 1) {
                    int i;

                    for (i = 0; i < MAXSPELL && spl_book[i].sp_id != NO_SPELL; i++)
                        spl_book[i].sp_know = spl_book[i].sp_know > n ? spl_book[i].sp_know - (int) n : 0;
                }
            } else if (!strcmp(w, "spell")) {
                char *s = p, *last, name[BUFSZ];
                long keen = KEEN;
                int i, typ = -1;

                while (*s == ' ')
                    s++;
                if ((last = strrchr(s, ' ')) != 0 && bint(last + 1, &keen))
                    *last = 0;
                for (i = bases[SPBOOK_CLASS]; i < NUM_OBJECTS && objects[i].oc_class == SPBOOK_CLASS; i++)
                    if (OBJ_NAME(objects[i]) && !strcmpi(OBJ_NAME(objects[i]), s))
                        typ = i;
                Strcpy(name, s);
                if (typ < 0 || typ == SPE_BLANK_PAPER || typ == SPE_BOOK_OF_THE_DEAD || typ == SPE_NOVEL)
                    err = BERR("spell %s: unknown", name);
                else if (pass == 1) {
                    for (i = 0; i < MAXSPELL && spl_book[i].sp_id != NO_SPELL && spl_book[i].sp_id != typ; i++)
                        ;
                    if (i == MAXSPELL)
                        err = BERR("spell %s: no room", name);
                    else {
                        spl_book[i].sp_id = typ;
                        spl_book[i].sp_lev = objects[typ].oc_level;
                        spl_book[i].sp_know = (int) keen;
                    }
                }
            } else if (!strcmp(w, "know")) {
                if (pass == 2) {
                    char text[BUFSZ];
                    struct obj *o;
                    int t = know_type(p);

                    /* by name, making nothing; else what the wish parser makes, freed with what it holds (a wished bag
                       comes with random contents) */
                    Strcpy(text, p);
                    if (t)
                        discover_object(t, TRUE, FALSE);
                    else if (!(o = bwish(text)))
                        err = BERR("know %s: the wish parser made nothing", p);
                    else {
                        discover_object(o->otyp, TRUE, FALSE);
                        obfree(o, (struct obj *) 0);
                    }
                }
            } else if (!strcmp(w, "event") || !strcmp(w, "quest")) {
                char *f = bnext(&p), *v = bnext(&p);
                long val = 1;
                int ok;

                if (!f || (v && !bint(v, &val)))
                    err = BERR("%s NAME [VALUE]", w);
                else if (pass == 3) {
                    ok = w[0] == 'e' ? bevent(f, (int) val) : bquest(f, (int) val);
                    if (!ok)
                        err = BERR("%s %s: unknown", w, f);
                }
            } else if (!strcmp(w, "achieve")) {
                char *f = bnext(&p);
                if (!f)
                    err = BERR("achieve NAME");
                else if (pass == 3 && !bachieve(f))
                    err = BERR("achieve %s: unknown", f);
            } else if (!strcmp(w, "levelseed")) {
                char *v = bnext(&p);

                if (!v || sscanf(v, "%lu", &lseed) != 1)
                    err = BERR("levelseed N");
                else if (nh_cur->g_nlernd_c_lgen_initialised)
                    err = BERR("levelseed: the game has its own level-generation seed");
                else
                    have_lseed = 1;
            } else if (!strcmp(w, "kitkeep")) {
                char *fv = bnext(&p), *sv = bnext(&p);
                double keep;
                unsigned long seed;

                if (!fv || !sv || sscanf(fv, "%lf", &keep) != 1 || keep < 0 || keep > 1 || sscanf(sv, "%lu", &seed) != 1)
                    err = BERR("kitkeep F SEED (F in 0..1)");
                else if (!keep_inv)
                    err = BERR("kitkeep needs keep (the inventory is cleared otherwise)");
                else if (pass == 3)
                    kk_kit(keep, seed);
            } else if (!strcmp(w, "killed")) {
                while (*p == ' ' || *p == '\t')
                    p++;
                if (!*p)
                    err = BERR("killed NAME");
                else if (pass == 3 && !bkilled(p))
                    err = BERR("killed %s: not a unique monster", p);
            } else if (!strcmp(w, "lycanthropy")) {
                char *v = bnext(&p);

                if (!v)
                    err = BERR("lycanthropy SPECIES");
                else if (pass == 1 && !blycn(v))
                    err = BERR("lycanthropy %s: werejackal, wererat or werewolf", v);
            } else if (!strcmp(w, "genocide")) {
                while (*p == ' ' || *p == '\t')
                    p++;
                if (!*p)
                    err = BERR("genocide NAME");
                else if (pass == 3 && !bgenocide(p))
                    err = BERR("genocide %s: not a species the hero can wipe out", p);
                else
                    geno = 1;
            } else if (!strcmp(w, "skipbad")) {
                skipbad = 1;
            } else if (!strcmp(w, "floor")) {
                if (pass == 2) {
                    if (nfloor < 8)
                        Strcpy(floors[nfloor++], p);
                    else
                        err = BERR("floor: at most 8");
                }
            } else if (!strcmp(w, "item")) {
                if (pass == 2) {
                    char save[BUFSZ];

                    Strcpy(save, p);
                    err = bitem(p);
                    if (err && skipbad) {
                        size_t k = strlen(skipped);
                        if (k + strlen(save) + 3 < sizeof skipped)
                            Sprintf(skipped + k, "%s%s", k ? "; " : "skipped: ", save);
                        err = 0;
                    }
                }
            } else if (!strcmp(w, "level")) {
                char *where = bnext(&p), *a = bnext(&p), *v = bnext(&p);

                if (!where)
                    err = BERR("level WHERE [at up|down|random|X,Y]");
                else if (!strcmp(where, "depth")) {
                    if (!bint(a, &n) || n < 1 || n > dungeons[0].num_dunlevs)
                        err = BERR("level depth N: 1..%d", dungeons[0].num_dunlevs);
                    else {
                        target.dnum = 0, target.dlevel = (xchar) n;
                        a = v, v = bnext(&p);
                    }
                } else if (a && !strcmp(a, "depth")) {
                    /* DUNGEON depth N: the level of that dungeon at depth N (the Mines start where this game put them) */
                    char *dv = v;
                    int i, d;

                    for (i = 0; i < SIZE(bdungeons); i++)
                        if (!strcmpi(where, bdungeons[i].alias))
                            where = (char *) bdungeons[i].name;
                    for (d = 0; d < MAXDUNGEON && dungeons[d].dname[0] && strcmpi(dungeons[d].dname, where); d++)
                        ;
                    if (d == MAXDUNGEON || !dungeons[d].dname[0] || !bint(dv, &n))
                        err = BERR("level %s depth %s: not in that dungeon", where, dv ? dv : "");
                    else {
                        /* a depth this game's dungeon does not reach: its nearest level (where a branch starts differs
                           from game to game) */
                        if (n < dungeons[d].depth_start)
                            n = dungeons[d].depth_start;
                        if (n >= dungeons[d].depth_start + dungeons[d].num_dunlevs)
                            n = dungeons[d].depth_start + dungeons[d].num_dunlevs - 1;
                        target.dnum = d, target.dlevel = (xchar) (n - dungeons[d].depth_start + 1);
                        a = bnext(&p), v = bnext(&p);
                    }
                } else if (blevel(where, &target) < 0)
                    err = -1;
                if (!err && a) {
                    if (strcmp(a, "at") || !v)
                        err = BERR("level: at up|down|random|X,Y");
                    else if (!strcmp(v, "up"))
                        at = 1;
                    else if (!strcmp(v, "down"))
                        at = 2;
                    else if (!strcmp(v, "random"))
                        at = 0;
                    else if (sscanf(v, "%d,%d", &atx, &aty) == 2 && isok(atx, aty))
                        at = 3;
                    else
                        err = BERR("level at %s: up, down, random or X,Y", v);
                }
                have_target = !err;
            } else {
                err = BERR("unknown command %s", w);
            }
        }
        free(copy);
    }
    free(buf);
    /* an attr is the status line's ACURR: Weak's -1 on St (eat.c newuhs) and wounded legs' on Dx sit on top of the base */
    for (i = 0; i < A_MAX; i++)
        if (attrv[i] && ATEMP(i))
            ABASE(i) = AMAX(i) = (schar) (attrv[i] - ATEMP(i));
    if (!err && geno)
        kill_genocided_monsters(); /* on the starting level, and the pet */
    pick = flags.pickup;
    flags.pickup = 0; /* goto_level and teleds autopickup the arrival square: the real hero's turn did not */
    if (!err && have_target && !on_level(&target, &u.uz)) {
        boolean wiz = wizard;

        if (In_endgame(&target) && !u.uhave.amulet)
            err = BERR("level: the planes need the Amulet of Yendor in the kit");
        else {
            wizard = wiz || In_endgame(&target); /* goto_level sends anyone else to the Plane of Earth first */
            if (have_lseed) {
                set_random(lseed, rn2);
                set_random(lseed ^ 0x9E3779B97F4A7C15UL, rn2_on_display_rng);
            }
            goto_level(&target, at == 1 || at == 2, FALSE, FALSE);
            wizard = wiz;
        }
    }
    if (!err && have_target) {
        struct monst *mon;

        if (at == 1 && xupstair)
            u_on_upstairs();
        else if (at == 2 && xdnstair)
            u_on_dnstairs();
        else if (at == 3) {
            if (!goodpos(atx, aty, &youmonst, 0))
                err = BERR("level at %d,%d: not a place to stand", atx, aty);
            else
                teleds(atx, aty, FALSE);
        }
        /* goto_level's arrival can move the hero off a monster instead of the monster (u_collide_m); put back on the
           stairs, the hero shares that monster's square unless it moves */
        if (!err && (mon = m_at(u.ux, u.uy)) != 0 && mon != u.usteed) {
            mnexto(mon);
            if (m_at(u.ux, u.uy) == mon)
                err = BERR("level: no room to move the monster on the arrival square");
        }
    }
    flags.pickup = pick;
    for (i = 0; !err && i < nfloor; i++)
        err = bfloor(floors[i]);
    set_moreluck();
    find_ac();
    (void) encumber_msg();
    context.botl = 1;
    update_inventory();
    vision_full_recalc = 1;
    docrt();
    if (!err && skipped[0])
        Strcpy(nle->build_err, skipped); /* a successful build reports what it skipped */
    nle->build_state = err ? 3 : 2;
}
