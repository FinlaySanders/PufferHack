#!/usr/bin/env python3
"""scenario.py LIBDIR OUTDIR [--games N] [--only NAME,...]: wizard-mode scenarios aimed at changed code no corpus game reaches.

Each scenario sets a game up through wizard-mode wishes (items, and terrain: altars, fountains), commands and prompt answers,
finding item letters from the inventory text, then lets a random policy play on for a while. Every game is written as a key
log in verify/'s format (OUTDIR/NAME_NNN.keys), so certify.sh replays it on stock and tools/mutate.py --extra on mutants.
Seeds and roles vary per game. Python's standard library only (ctypes over the engine's public API)."""
import argparse, ctypes as C, os, random, sys, tempfile, zlib

ROWS, COLS, MSG, BL, PS, INT, MISC, INV, INVSTR, INVST = 21, 79, 256, 27, 6, 11, 3, 55, 80, 8
ESC, CR = 27, 13


class Obs(C.Structure):
    _fields_ = [('action', C.c_int), ('done', C.c_int), ('in_normal_game', C.c_char), ('how_done', C.c_int),
                ('glyphs', C.c_void_p), ('chars', C.c_void_p), ('colors', C.c_void_p), ('specials', C.c_void_p),
                ('blstats', C.c_void_p), ('message', C.c_void_p), ('prog_state', C.c_void_p), ('internal', C.c_void_p),
                ('inv_glyphs', C.c_void_p), ('inv_strs', C.c_void_p), ('inv_letters', C.c_void_p),
                ('inv_oclasses', C.c_void_p), ('screen_descriptions', C.c_void_p), ('tty_chars', C.c_void_p),
                ('tty_colors', C.c_void_p), ('tty_cursor', C.c_void_p), ('misc', C.c_void_p), ('inv_state', C.c_void_p),
                ('inv_true_glyphs', C.c_void_p), ('partial', C.c_char)]


class Cfg(C.Structure):
    _fields_ = [('data_dir', C.c_char_p), ('var_dir', C.c_char_p), ('options', C.c_char_p), ('options_file', C.c_char_p),
                ('wizkit', C.c_char_p), ('seeded', C.c_int), ('seed_core', C.c_ulong), ('seed_disp', C.c_ulong),
                ('reseed', C.c_int), ('seeded_clock', C.c_int), ('clock_seed', C.c_ulong), ('spawn_monsters', C.c_int),
                ('underfoot_glyphs', C.c_int), ('true_glyphs', C.c_int), ('skip_gamelogs', C.c_int)]


# the buffers bound: glyphs, blstats, message, internal, inventory glyphs, strings, letters and classes, misc
BIND = '1000110111110000100'
OPTIONS = ('OPTIONS=name:Agent,role:{role},race:random,gender:random,align:random,autopickup,color,'
           'disclose:-i -a -v -g -c -o,!tombstone,mention_walls,{bones},nocmdassist,nolegacy,nosparkle,'
           'pickup_burden:unencumbered,pickup_types:$?!/,runmode:teleport,showexp,showscore,time,playmode:debug')
ROLES = 'Arc Bar Cav Hea Kni Mon Pri Ran Rog Sam Tou Val Wiz'.split()


def merge_options(base, extra):
    """BASE's OPTIONS line with EXTRA's options in place of the same names (NetHack warns about a repeated option, with a
    --More-- before the hero exists)"""
    if not extra:
        return base
    head, opts = base.split('=', 1)
    def key(t):
        n = t.split(':', 1)[0].lstrip('!')
        return n[2:] if n.startswith('no') and n[2:] in ('bones', 'cmdassist', 'legacy', 'sparkle', 'autopickup') else n
    out = {key(t): t for t in opts.split(',')}
    for t in extra.split(','):
        out[key(t)] = t
    return head + '=' + ','.join(out.values())


class Game:
    def __init__(self, lib, seed, role, bones=False, strs=True, extra=''):
        """strs=False leaves inv_strs unbound, as the trainer does: the scripts then find items by letter only; extra: more
        options after the defaults (later settings win)"""
        self.lib, self.seed, self.keys = lib, seed, []
        self.bind = BIND if strs else BIND[:9] + '0' + BIND[10:]
        self.rc = merge_options(OPTIONS.format(role=role, bones='!nobones' if bones else 'nobones'), extra)
        fd, self.rcpath = tempfile.mkstemp(suffix='.nhrc')
        os.write(fd, (self.rc + '\n').encode()), os.close(fd)
        self.b = {n: (C.c_char * sz)() for n, sz in (('glyphs', ROWS * COLS * 2), ('blstats', BL * 8), ('message', MSG),
                                                     ('internal', INT * 4), ('inv_glyphs', INV * 2), ('inv_strs', INV * INVSTR),
                                                     ('inv_letters', INV), ('inv_oclasses', INV), ('misc', MISC * 4))}
        self.o = Obs()
        if not strs:
            del self.b['inv_strs']
        for n, buf in self.b.items():
            setattr(self.o, n, C.addressof(buf))
        cfg = Cfg()
        lib.ph_config_default(C.byref(cfg))
        cfg.options_file = self.rcpath.encode()
        cfg.seeded, cfg.seed_core, cfg.seed_disp, cfg.reseed = 1, seed, seed ^ 0x9E3779B97F4A7C15, 0
        cfg.seeded_clock, cfg.clock_seed = 1, seed
        cfg.spawn_monsters, cfg.underfoot_glyphs, cfg.true_glyphs, cfg.skip_gamelogs = 1, 1, 1, 1
        self.g = lib.ph_start(C.byref(self.o), C.byref(cfg))
        if not self.g:
            raise RuntimeError('ph_start refused the configuration')
        self.dismiss()

    @property
    def done(self):
        return bool(self.o.done)

    def misc(self, i):
        return C.cast(self.o.misc, C.POINTER(C.c_int))[i]

    def msg(self):
        return bytes(self.b['message']).split(b'\0')[0].decode(errors='replace')

    def key(self, k):
        if self.done:
            return
        k = ord(k) if isinstance(k, str) else k
        self.keys.append(k)
        self.o.action = k
        self.g = self.lib.ph_step(self.g, C.byref(self.o))

    def type(self, s):
        for ch in s:
            self.key(ch)

    def dismiss(self, n=30):
        """--More-- and menus left open: Enter until the game waits at its command prompt or asks something else"""
        while not self.done and n and self.misc(2):
            self.key(CR)
            n -= 1

    def at_prompt(self):
        return not (self.misc(0) or self.misc(1) or self.misc(2))

    def inv(self):
        strs = bytes(self.b['inv_strs'])
        out = []
        for i in range(INV):
            c = self.b['inv_letters'][i][0] if isinstance(self.b['inv_letters'][i], bytes) else self.b['inv_letters'][i]
            if not c:
                break
            out.append((chr(c), strs[i * INVSTR:(i + 1) * INVSTR].split(b'\0')[0].decode(errors='replace')))
        return out

    def letters(self):
        return {c for c in bytes(self.b['inv_letters']) if c}

    def letter(self, *words):
        for c, s in self.inv():
            if all(w.lower() in s.lower() for w in words):  # the Bell of Opening
                return c
        return None

    def text(self, s):
        """answer a text prompt (wish, level, monster, name, engrave)"""
        if self.misc(1):
            self.type(s)
            self.key(CR)
        self.dismiss()

    def wish(self, what):
        """wizard-mode wish; then ^I identifies the inventory, so the scripts can find items by their names"""
        self.dismiss()
        self.key(23)  # ^W
        self.text(what)
        self.answer_rest()
        self.identify()

    def identify(self):
        """^I lists the inventory; ^I again in that menu identifies all of it (wizard mode)"""
        self.dismiss()
        self.key(9)
        self.key(9)
        self.dismiss()

    def create(self, monster, n=1):
        for _ in range(n):
            self.dismiss()
            self.key(7)  # ^G
            self.text(monster)
            self.answer_rest()

    def levelport(self, level):
        self.dismiss()
        self.key(22)  # ^V
        if self.misc(1):
            self.text(str(level))
        self.answer_rest()

    def answer_rest(self, n=12):
        """prompts after a command: decline, keep going, take the default"""
        while not self.done and n and not self.at_prompt():
            n -= 1
            if self.misc(2):
                self.key(CR)
            elif self.misc(1):
                self.key(ESC)
            elif self.misc(0):
                m = self.msg()
                if 'ring-finger' in m:
                    self.key('r')
                elif any(w in m for w in ('Really', 'sure', 'Continue', 'sacrifice', 'Dip', 'Die?', 'bones', 'Save', 'drink', 'Drink')):
                    self.key('y')
                else:
                    self.key(ESC)

    def use(self, cmd, *words, then=()):
        """a command on the item whose inventory text holds every word, then the answers THEN (letters by words, or keys)"""
        self.dismiss()
        c = self.letter(*words) if words else None
        if words and not c:
            return False
        self.type(cmd)
        if c and self.misc(0):
            self.key(c)
        for t in then:
            if self.done:
                break
            self.dismiss()
            if isinstance(t, tuple):
                l = self.letter(*t)
                self.key(l if l else ESC)
            elif self.misc(1) and len(t) > 1:
                self.text(t)
            else:
                self.type(t)
        self.answer_rest()
        return True

    def wander(self, n, rng):
        moves = 'hjklyubn'
        cmds = moves * 6 + 's' * 4 + ',<>:.' + 'FZzarqtwW'
        for _ in range(n):
            if self.done:
                break
            if self.misc(2):
                self.key(CR)
            elif self.misc(1):
                self.key(ESC if rng.random() < 0.5 else CR)
            elif self.misc(0):
                m = self.msg()
                if 'direction' in m:
                    self.key(rng.choice('hjklyubn<>.'))
                elif '[' in m:
                    opts = [c for c in m[m.rfind('[') + 1:m.rfind(']')] if c.isalnum() or c in '$*?-']
                    self.key(rng.choice(opts) if opts and rng.random() < 0.85 else ESC)
                else:
                    self.key(rng.choice('yn'))
            else:
                self.key(rng.choice(cmds))

    def save(self, path):
        with open(path, 'w') as f:
            f.write(f'S {self.seed:x} {self.seed ^ 0x9E3779B97F4A7C15:x} 0 1 0 0\nT 1 {self.seed:x} 1\nM 1 1\nB {self.bind}\nG 1\nO @rc\n')
            f.write(f'R {self.rc}\nK\n')
            for k in self.keys:
                f.write(f'{k}\n')
            f.write('E end\n')
        os.remove(self.rcpath)
        self.lib.ph_end(self.g)


# ---------------------------------------------------------------- scenarios: each plays one game G with randomness R
def charging(g, r):
    for w in r.sample(['wand of digging', 'wand of striking', 'wand of wishing', 'wand of create monster', 'ring of adornment',
                       'ring of increase damage', 'magic marker', 'bag of tricks', 'oil lamp', 'magic lamp', 'tinning kit',
                       'expensive camera', 'horn of plenty', 'crystal ball', 'drum of earthquake', 'frost horn'], 4):
        g.wish(w)
    for buc in r.sample(['blessed', 'uncursed', 'cursed'], 3):
        g.wish(f'{buc} scroll of charging')
        target = r.choice([('wand',), ('ring',), ('marker',), ('lamp',), ('horn',), ('bag',), ('camera',), ('kit',), ('ball',)])
        g.use('r', 'scroll', 'charging', then=[target])
    g.wish('cursed potion of confusion')
    g.use('q', 'potion', 'confusion')
    g.wish('scroll of charging')
    g.use('r', 'scroll', 'charging')


def enchant(g, r):
    g.wish(r.choice(['long sword', 'blessed +5 dagger', 'cursed -3 elven dagger', 'Excalibur', 'silver saber', '2 arrows',
                     'crysknife', 'worm tooth', 'cursed +7 katana']))
    if r.random() < 0.8:
        g.use('w', r.choice(['sword', 'dagger', 'saber', 'arrow', 'crysknife', 'tooth', 'katana']))
    for _ in range(r.randint(1, 4)):
        g.wish(f'{r.choice(["blessed", "uncursed", "cursed"])} scroll of enchant weapon')
        if r.random() < 0.3:
            g.wish('cursed potion of confusion')
            g.use('q', 'potion', 'confusion')
        g.use('r', 'scroll', 'enchant weapon')
    for _ in range(r.randint(0, 3)):
        g.wish(f'{r.choice(["blessed", "uncursed", "cursed"])} scroll of {r.choice(["enchant armor", "remove curse", "destroy armor", "fire", "amnesia", "gold detection", "food detection", "light", "teleportation"])}')
        g.use('r', 'scroll')


def polymorph(g, r):
    for w in r.sample(['5 daggers', 'long sword', 'leather armor', 'ring of conflict', 'amulet of strangulation',
                       'potion of healing', 'scroll of identify', 'spellbook of force bolt', 'wand of light', 'pick-axe',
                       'boulder', 'statue of a newt', 'figurine of a dog', '3 gray stones', 'tin', 'egg', 'magic marker',
                       'Mjollnir', 'gold piece', 'credit card'], r.randint(3, 8)):
        g.wish(w)
        if r.random() < 0.7:
            g.use('d', w.split()[-1].rstrip('s'))
    if r.random() < 0.5:
        g.wish('wand of polymorph')
        g.use('z', 'wand', 'polymorph', then=[r.choice('>.hjkl')])
    else:
        g.wish('potion of polymorph')
        g.wish(r.choice(['long sword', '3 rings of protection', 'small shield', 'scroll of light']))
        for item in ('long sword', 'ring', 'shield', 'scroll'):
            if g.use('#dip\r', item, then=[('potion', 'polymorph')]):
                break


def altar(g, r):
    g.wish(r.choice(['altar', 'lawful altar', 'neutral altar', 'chaotic altar', 'unaligned altar']))
    g.wish(r.choice(['blessed luckstone', 'luckstone', 'cursed luckstone']))
    for _ in range(r.randint(2, 6)):
        g.create(r.choice(['jackal', 'newt', 'gnome lord', 'kobold', 'hill orc', 'human zombie', 'cockatrice', 'dog', 'kitten',
                           'soldier ant', 'elf', 'unicorn', 'white unicorn', 'black unicorn', 'gray unicorn']))
        for d in r.sample('hjklyubn', 8):
            g.key('F'), g.key(d), g.answer_rest()
    g.wander(r.randint(20, 80), r)
    g.key(','), g.answer_rest()
    for _ in range(r.randint(1, 4)):
        g.use('#offer\r') or None
        g.answer_rest()
    for _ in range(r.randint(1, 3)):
        g.type('#pray\r')
        g.answer_rest(20)
        g.wander(r.randint(5, 30), r)


def fountain(g, r):
    g.wish(r.choice(['fountain', 'sink']))
    for w in r.sample(['long sword', 'potion of water', '3 potions of healing', 'ring of teleportation', 'amulet of ESP',
                       'cursed scroll of light', 'Excalibur', 'dagger', 'oil lamp'], 3):
        g.wish(w)
    for _ in range(r.randint(2, 8)):
        if r.random() < 0.6:
            g.type('#dip\r')
            if g.misc(0):
                g.key(r.choice([c for c, t in g.inv()] or ['a']))
            g.answer_rest()
        else:
            g.type('q'), g.answer_rest()
        g.wander(r.randint(0, 10), r)


def monsters(g, r):
    if r.random() < 0.5:
        g.levelport(r.randint(2, 30))
    for _ in range(r.randint(3, 10)):
        g.create(r.choice(['soldier', 'sergeant', 'lieutenant', 'gnome lord', 'gnome king', 'dwarf', 'hill orc', 'Mordor orc',
                           'orc shaman', 'kobold shaman', 'elf', 'Woodland-elf', 'Grey-elf', 'ninja', 'samurai', 'Keystone Kop',
                           'watchman', 'giant mummy', 'lich', 'master lich', 'vampire lord', 'nymph', 'leprechaun', 'xorn',
                           'umber hulk', 'purple worm', 'long worm', 'giant eel', 'shark', 'black dragon', 'titan',
                           'minotaur', 'mind flayer', 'cockatrice', 'gelatinous cube', 'quantum mechanic', 'ettin']))
    g.wish(r.choice(['wand of digging', 'wand of sleep', 'blessed scroll of genocide', 'wand of create monster']))
    g.wander(r.randint(100, 600), r)


def bones(g, r):
    g.levelport(r.randint(2, 20))
    g.wish(r.choice(['Excalibur', 'blessed +2 silver dragon scale mail', 'wand of wishing', 'magic lamp', 'bag of holding']))
    g.wander(r.randint(10, 60), r)
    g.create('master mind flayer', 3)
    g.wander(r.randint(50, 400), r)
    for _ in range(40):
        if g.done:
            break
        m = g.msg()
        if g.misc(0) and ('Die?' in m or 'bones' in m or 'Save' in m):
            g.key('y')
        else:
            g.wander(5, r)


def vision(g, r):
    if r.random() < 0.6:
        g.levelport(r.randint(1, 40))
    for _ in range(r.randint(3, 12)):
        a = r.random()
        if a < 0.3:
            g.key(20), g.answer_rest()  # ^T teleport
        elif a < 0.45:
            g.wish(r.choice(['blindfold', 'cursed potion of blindness', 'potion of see invisible', 'ring of see invisible',
                             'wand of light', 'scroll of light', 'cursed scroll of light', 'helm of telepathy',
                             'amulet of ESP', 'wand of digging', 'scroll of magic mapping']))
            g.use(r.choice('qrPWaz'), r.choice(['blindfold', 'potion', 'ring', 'light', 'helm', 'amulet', 'wand', 'scroll']),
                  then=[r.choice('hjklyubn<>.')])
        elif a < 0.6:
            g.type('#polyself\r')
            g.text(r.choice(['xorn', 'earth elemental', 'bat', 'giant eel', 'purple worm', 'umber hulk', 'vampire bat', 'raven']))
        elif a < 0.7:
            g.wish(r.choice(['boulder', 'tree', 'iron bars', 'pool', 'moat', 'lava', 'cloud', 'air']))
        g.wander(r.randint(10, 60), r)


SCENARIOS = {'charging': charging, 'enchant': enchant, 'polymorph': polymorph, 'altar': altar, 'fountain': fountain,
             'monsters': monsters, 'bones': bones, 'vision': vision}


# ---------------------------------------------------------------- targeted: one rare branch each (verify/README: unreached code)
def gain_levels(g, n):
    for _ in range(n):
        g.wish('blessed potion of gain level')
        g.use('q', 'potion', 'gain level')


def trapdoor(g, r):
    """striking shatters a trapdoor under the hero into a hole; locking turns a hole into a trapdoor"""
    if r.random() < 0.4:
        g.levelport(r.randint(2, 20))
    for d in r.sample('hjklyubn', 3):  # off the stairs: no trap is made there
        g.key(d), g.answer_rest()
    if r.random() < 0.5:
        g.wish('trap door')
        g.wish('wand of striking')
        g.use('z', 'wand', 'striking', then=['>'])
    else:
        g.wish('hole')
        g.wish('wand of locking')
        g.use('z', 'wand', 'locking', then=['>'])
    g.wander(r.randint(5, 40), r)


def excalibur(g, r):
    """dipping a long sword into a fountain at experience level 5 or more: Excalibur for the lawful, a curse otherwise"""
    gain_levels(g, r.randint(4, 8))
    g.wish('long sword')
    g.wish('fountain')
    for _ in range(r.randint(5, 25)):
        if not g.use('#dip\r', 'long sword'):
            break
        g.wander(r.randint(0, 2), r)


def fountain_dry(g, r):
    g.wish('fountain')
    for _ in range(r.randint(10, 60)):
        g.type('q')
        g.answer_rest()
        g.wander(r.randint(0, 2), r)


def holy_water(g, r):
    """potions of water dropped on an altar become holy or unholy water when a prayer succeeds there"""
    g.wish(r.choice(['lawful altar', 'neutral altar', 'chaotic altar', 'altar']))
    g.wish(f'{r.randint(2, 7)} potions of water')
    g.use('d', 'potion', 'water')
    g.answer_rest()
    g.type(f'{r.choice([300, 600, 1000])}s')
    g.answer_rest()
    g.type('#pray\r')
    g.answer_rest(20)
    g.wander(r.randint(5, 30), r)


def hider(g, r):
    """a hero hiding under an object who zaps upward hits that object"""
    item = r.choice(['10 daggers', 'large box', 'chest', 'long sword', 'leather armor'])
    g.wish(item)
    g.use('d', item.split()[-1].rstrip('s'))  # on the floor first: polymorphing into a hider hides under it
    g.type('#polyself\r')
    g.text(r.choice(['garter snake', 'snake', 'water moccasin', 'python', 'cobra', 'trapper', 'lurker above']))
    g.wander(r.randint(1, 6), r)
    g.wish(r.choice(['wand of striking', 'wand of digging', 'wand of fire', 'wand of light', 'wand of opening', 'wand of locking']))
    g.use('z', 'wand', then=['<'])
    g.wander(r.randint(5, 20), r)


def eggs(g, r):
    """an egg-laying polymorphed hero sits to lay an egg; polymorphing eggs, boots and spellbooks on the floor"""
    if r.random() < 0.5:
        g.type('#polyself\r')
        g.text(r.choice(['cockatrice', 'chickatrice', 'giant beetle', 'crocodile', 'red naga', 'black dragon', 'killer bee']))
        for _ in range(r.randint(1, 4)):
            g.type('#sit\r')
            g.answer_rest()
    for w in r.sample(['egg', '3 eggs', 'cockatrice egg', 'low boots', 'speed boots', 'levitation boots', 'spellbook of dig',
                       'spellbook of sleep', 'blank spellbook', 'Book of the Dead', 'figurine of a dog', 'tin'], r.randint(2, 5)):
        g.wish(w)
        g.use('d', w.split()[-1].rstrip('s'))
    g.wish('wand of polymorph')
    g.use('z', 'wand', 'polymorph', then=['>'])
    g.wander(r.randint(5, 30), r)


SCENARIOS.update({'trapdoor': trapdoor, 'excalibur': excalibur, 'fountain_dry': fountain_dry, 'holy_water': holy_water,
                  'hider': hider, 'eggs': eggs})


def sacrifice(g, r):
    """#offer of fresh corpses at an altar: own race, unicorns of each colour, the undead, pets' kin, cross-aligned altars"""
    g.wish(r.choice(['lawful altar', 'neutral altar', 'chaotic altar', 'unaligned altar', 'altar']))
    if r.random() < 0.5:
        g.wish(r.choice(['blessed luckstone', 'cursed luckstone']))
    for _ in range(r.randint(2, 6)):
        c = r.choice(['human corpse', 'elf corpse', 'dwarf corpse', 'gnome corpse', 'orc corpse', 'white unicorn corpse',
                      'gray unicorn corpse', 'black unicorn corpse', 'newt corpse', 'jackal corpse', 'human zombie corpse',
                      'kobold mummy corpse', 'little dog corpse', 'kitten corpse', 'acid blob corpse', 'lichen corpse',
                      'Medusa corpse', 'priest corpse', 'cockatrice corpse', 'wraith corpse'])
        g.wish(c)
        g.type('#offer\r')
        g.answer_rest(1)
        if g.misc(0):
            l = g.letter('corpse')
            g.key(l if l else ESC)
        g.answer_rest()
        g.wander(r.randint(0, 3), r)


def scrolls(g, r):
    """every scroll, blessed, uncursed or cursed, sometimes read while confused"""
    names = ['identify', 'light', 'enchant weapon', 'enchant armor', 'remove curse', 'teleportation', 'destroy armor',
             'create monster', 'punishment', 'confuse monster', 'scare monster', 'gold detection', 'food detection',
             'magic mapping', 'fire', 'earth', 'amnesia', 'genocide', 'charging', 'taming', 'sleep', 'stinking cloud', 'blank paper']
    if r.random() < 0.5:
        g.wish(r.choice(['leather armor', 'elven mithril-coat', 'cursed -1 plate mail', 'small shield']))
        g.use('W', r.choice(['armor', 'mithril', 'plate', 'shield']))
    for n in r.sample(names, r.randint(3, 7)):
        buc = r.choice(['blessed', 'uncursed', 'cursed'])
        g.wish(f'{buc} scroll of {n}')
        if r.random() < 0.3:
            g.wish('potion of confusion')
            g.use('q', 'potion', 'confusion')
        g.use('r', 'scroll', n, then=[r.choice(['a', 'b', 'jackal', 'newt', '\r', '.'])])
        g.answer_rest()
        g.wander(r.randint(0, 5), r)


def engulfed(g, r):
    """monsters with offensive items while the hero is engulfed or polymorphed; globs that merge on the floor"""
    if r.random() < 0.5:
        g.type('#polyself\r')
        g.text(r.choice(['jackal', 'dwarf', 'gnome lord', 'soldier ant', 'wolf', 'hill giant', 'vampire bat']))
    for m in r.sample(['soldier', 'gnome lord', 'kobold shaman', 'orc shaman', 'dwarf lord', 'watch captain',
                       'Grey-elf', 'ninja', 'lieutenant'], r.randint(2, 5)):
        g.create(m)
    g.create(r.choice(['purple worm', 'trapper', 'fog cloud', 'dust vortex', 'ochre jelly', 'lurker above', 'air elemental']))
    if r.random() < 0.5:
        g.wish(r.choice(['2 globs of gray ooze', '2 globs of brown pudding', '2 globs of black pudding', 'glob of green slime']))
        g.use('d', 'glob')
        g.wish('glob of gray ooze')
        g.use('d', 'glob')
    g.wander(r.randint(100, 400), r)


SCENARIOS.update({'sacrifice': sacrifice, 'scrolls': scrolls, 'engulfed': engulfed})


def fumbling(g, r):
    """objects that slip from a fumbling hero's grasp: with a full pack, stock's inventory export cycles the twelve name
    buffers between naming the dropped object and printing it (winrl.cc rl_replay_export_ring)"""
    for w in r.sample(['dagger', 'arrow', 'apple', 'carrot', 'tin', 'lock pick', 'towel', 'blindfold', 'whistle', 'flute',
                       'scroll of light', 'potion of water', 'ring of adornment', 'wand of light', 'amulet of ESP', 'skeleton key',
                       'tin opener', 'mirror', 'candle', 'egg', 'banana', 'orange', 'lump of royal jelly', 'fortune cookie'],
                      r.randint(3, 18)):
        g.wish(w)
    before = g.letters()
    g.wish(r.choice(['cursed gauntlets of fumbling', 'gauntlets of fumbling', 'blessed gauntlets of fumbling']))
    new = g.letters() - before
    if not new:
        return
    g.dismiss()
    g.type('W')
    if g.misc(0):
        g.key(chr(min(new)))
    g.answer_rest()
    for _ in range(r.randint(3, 8)):
        g.wish(r.choice(['dagger', '2 daggers', 'elven mithril-coat', 'boulder', 'loadstone', 'cream pie', '30 gold pieces',
                         'potion of healing', 'scroll of identify', 'magic marker', 'Mjollnir', 'unicorn horn']))


fumbling.strs = False  # the replayed export skips doname's names only when inv_strs is unbound
SCENARIOS['fumbling'] = fumbling

BOOL_OPTS = ('acoustics autodescribe autodig autoopen autopickup autoquiver checkpoint cmdassist confirm dark_room extmenu fixinv '
             'force_invmenu help herecmd_menu hilite_pet hilite_pile implicit_uncursed lit_corridor lootabc mention_walls menucolors '
             'menu_objsyms pickup_thrown pushweapon rest_on_space safe_pet showexp showrace showscore silent sortpack sparkle '
             'standout time tombstone travel verbose whatis_menu whatis_moveskip').split()


def options_set(r):
    """a random option set: boolean toggles and compound values that change play or its interface"""
    o = [('!' if r.random() < 0.5 else '') + b for b in r.sample(BOOL_OPTS, r.randint(5, 20))]
    o += ['pickup_types:' + ''.join(r.sample('$?!/="+[%)(*`0_', r.randint(1, 7))),
          'pickup_burden:' + r.choice(['unencumbered', 'burdened', 'stressed', 'strained', 'overtaxed', 'overloaded']),
          'runmode:' + r.choice(['teleport', 'run', 'walk', 'crawl']), 'sortloot:' + r.choice(['full', 'loot', 'none']),
          'pile_limit:' + str(r.choice([0, 1, 2, 5, 10])), 'pettype:' + r.choice(['cat', 'dog', 'horse', 'none']),
          r.choice(['dogname', 'catname', 'horsename']) + ':' + r.choice(['Rex', 'Fido', 'Spot']),
          'fruit:' + r.choice(['kumquat', 'durian', 'mango']), 'number_pad:' + r.choice(['0', '1', '2', '3', '4', '-1']),
          'paranoid_confirmation:' + r.choice(['Confirm quit', 'pray', 'die attack', 'wand-break Remove', 'Were-change']),
          'menustyle:' + r.choice(['traditional', 'combination', 'partial', 'full'])]
    r.shuffle(o)
    return ','.join(o)


def options(g, r):
    """play under a random option set (options_set): option parsing, and each option's effect on play"""
    for w in r.sample(['dagger', '20 arrows', 'apple', 'potion of water', 'scroll of light', 'ring of adornment', 'wand of light',
                       '100 gold pieces', 'gem', 'tin'], r.randint(0, 4)):
        g.wish(w)
    g.wander(r.randint(300, 1000), r)


options.opts = options_set
SCENARIOS['options'] = options


def writing(g, r):
    """a magic marker on blank scrolls and spellbooks: known types, unknown ones, made-up names (dowrite)"""
    g.wish(r.choice(['magic marker', 'magic marker (0:99)', 'magic marker (0:15)', 'cursed magic marker']))
    for _ in range(r.randint(1, 4)):
        g.wish(r.choice(['3 scrolls of blank paper', 'scroll of blank paper', 'spellbook of blank paper', '2 blessed scrolls of blank paper']))
    for w in r.sample(['scroll of identify', 'scroll of enchant armor', 'spellbook of force bolt', 'scroll of mail'], r.randint(0, 2)):
        g.wish(w)  # known types: wishing names them
    for _ in range(r.randint(2, 6)):
        what = r.choice(['identify', 'enchant armor', 'remove curse', 'genocide', 'charging', 'mail', 'scare monster',
                         'blank paper', 'force bolt', 'magic missile', 'Book of the Dead', 'fireball', 'xyzzy', 'teleportation',
                         'amnesia', 'stinking cloud', 'light', 'gold detection', 'create monster', 'sleep', 'healing'])
        g.use('a', 'marker', then=[('blank',), what])


def polypile(g, r):
    """a varied pile underfoot zapped with polymorph (poly_obj on each object, polypiled together)"""
    pile = ['5 daggers', 'long sword', 'leather armor', 'ring of conflict', 'amulet of life saving', 'potion of healing',
            'scroll of identify', 'spellbook of sleep', 'wand of light', 'pick-axe', 'statue of a newt', 'figurine of a dog',
            '3 gray stones', 'tin of spinach', 'egg', 'magic marker', 'ruby', '5 worthless pieces of glass', 'flint stone',
            'candle', 'iron chain', 'credit card', 'crystal ball', 'unicorn horn', 'blindfold', 'saddle', 'leash', 'heavy iron ball',
            'cursed bag of holding', 'chest', 'tin opener', 'lump of royal jelly', 'cream pie', 'dwarvish mithril-coat',
            'Grayswandir', 'Orb of Detection', 'amulet of change', 'ring of polymorph', 'wand of wishing', 'magic lamp',
            'crocodile corpse', 'poisoned orcish arrow', 'lizard corpse']
    for w in r.sample(pile, r.randint(5, 14)):
        g.wish(w)
        g.use('d', w.split()[-1].rstrip('s'))
    for _ in range(r.randint(1, 3)):
        g.wish(r.choice(['wand of polymorph', 'blessed wand of polymorph']))
        g.use('z', 'wand', 'polymorph', then=['>'])


def charging2(g, r):
    """scrolls of charging on every kind of chargeable object, blessed, uncursed and cursed, some while confused"""
    items = ['crystal ball', 'bag of tricks', 'horn of plenty', 'magic flute', 'frost horn', 'fire horn', 'bell of opening',
             'expensive camera', 'tinning kit', 'oil lamp', 'magic lamp', 'brass lantern', 'can of grease', 'magic harp',
             'drum of earthquake', 'wand of wishing', 'wand of digging', 'wand of create monster', 'ring of protection',
             'ring of gain strength', 'ring of adornment', 'ring of increase accuracy', 'magic marker', 'wand of opening',
             'wand of secret door detection', 'wand of enlightenment', 'cursed wand of striking', 'blessed horn of plenty']
    held = r.sample(items, r.randint(3, 7))
    for w in held:
        g.wish(w)
    for _ in range(r.randint(2, 6)):
        g.wish(f'{r.choice(["blessed", "uncursed", "cursed"])} scroll of charging')
        if r.random() < 0.2:
            g.wish('cursed potion of confusion')
            g.use('q', 'potion', 'confusion')
        target = tuple(w for w in r.choice(held).split() if w not in ('blessed', 'cursed'))  # one of the items wished for
        g.use('r', 'scroll', 'charging', then=[target])


def longnames(g, r):
    """names of 50-90 characters for carried objects (C i) and their types (C o), then the inventory and the discoveries:
    NetHack 3.6.7's cut at 62 characters and the bounded name formatting (xcalled, xprname, the discoveries list)"""
    kinds = [('potion of healing', 'potion'), ('scroll of light', 'scroll'), ('ring of adornment', 'ring'),
             ('wand of light', 'wand'), ('amulet of ESP', 'amulet'), ('spellbook of sleep', 'spellbook'),
             ('2 potions of sickness', 'potion'), ('scroll of identify', 'scroll')]
    held = r.sample(kinds, r.randint(2, 5))
    for w, _ in held:  # no ^I ^I: a type can be called only while it is not identified
        g.dismiss()
        g.key(23)
        g.text(w)
        g.answer_rest()
    for _ in range(r.randint(2, 6)):
        name = ' '.join(''.join(r.choice('abcdefghijklmnopqrstuvwxyz') for _ in range(r.randint(3, 9)))
                        for _ in range(12))[:r.randint(50, 90)]
        word = r.choice(held)[1]
        g.dismiss()
        g.key('C')
        g.key(r.choice('oio'))
        l = g.letter(word)
        g.key(l if l else 27)
        g.text(name)
        g.answer_rest()
    for k in 'i\\':
        g.dismiss()
        g.key(k)
        g.dismiss()
        g.key(27)


SCENARIOS.update({'writing': writing, 'polypile': polypile, 'charging2': charging2, 'longnames': longnames})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('lib'), ap.add_argument('out')
    ap.add_argument('--games', type=int, default=40), ap.add_argument('--only', default=''), ap.add_argument('--seed', type=int, default=1)
    o = ap.parse_args()
    lib = C.CDLL(os.path.join(o.lib, 'libpufferhack.so'))
    lib.ph_start.restype = lib.ph_step.restype = C.c_void_p
    lib.ph_start.argtypes = [C.c_void_p, C.c_void_p]
    lib.ph_step.argtypes = [C.c_void_p, C.c_void_p]
    lib.ph_end.argtypes = [C.c_void_p]
    os.makedirs(o.out, exist_ok=True)
    names = o.only.split(',') if o.only else list(SCENARIOS)
    for name in names:
        n = 0
        for i in range(o.games):
            r = random.Random(o.seed * 1000003 + i * 7919 + zlib.crc32(name.encode()))
            seed = r.getrandbits(48)
            try:
                f = SCENARIOS[name]
                g = Game(lib, seed, r.choice(ROLES), bones=(name == 'bones'), strs=getattr(f, 'strs', True),
                         extra=f.opts(r) if hasattr(f, 'opts') else '')
                f(g, r)
                if not g.done:
                    g.wander(r.randint(50, 300), r)
                g.save(os.path.join(o.out, f'{name}_{o.seed:03d}_{i:03d}.keys'))
                n += 1
            except Exception as e:
                print(f'{name} {i}: {e}', file=sys.stderr)
        print(f'{name}: {n} games')


if __name__ == '__main__':
    main()
