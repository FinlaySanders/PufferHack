# libpufferhack.so and its game data without cmake, bison, flex or network: make [lib|data|install|clean|test|verify|bench]
# The parsers (util/*_yacc.c, util/*_lex.c, include/*_comp.h), fcontext and libtmt are checked in.
MAKEFLAGS += -r
ifeq ($(origin CC),default)
CC = gcc
endif
ifeq ($(origin CXX),default)
CXX = g++
endif
ifeq ($(origin AR),default)
AR = gcc-ar
endif
HOSTCC ?= $(CC)
HOSTCFLAGS ?= -O2
CFLAGS ?= -fno-semantic-interposition -march=x86-64-v3 -fno-stack-protector -fcf-protection=none -U_FORTIFY_SOURCE \
  -D_FORTIFY_SOURCE=0 -fno-stack-clash-protection -O3 -DNDEBUG
CXXFLAGS ?= $(CFLAGS)
BUILD ?= build
PREFIX ?= /usr/local
DATA_DIR ?= $(abspath $(BUILD))/dat
HACKDIR ?= $(DATA_DIR)
NLE_BUILD_EPOCH ?= 1788913779

# LTO is required: mon.c always-inlines functions defined in other files
LTOFLAGS = -flto=auto -fno-fat-lto-objects
WARN = -Wno-deprecated-non-prototype -Wno-unused-variable
DEFS = -DDEFAULT_WINDOW_SYS='"rl"' -DDLB -DGCC_WARN -DHACKDIR='"$(HACKDIR)"' -DNOCLIPPING -DNOCWD_ASSUMPTIONS -DNOMAIL \
  -DNOTPARMDECL $(XDEFS)
INCS = -Iinclude -I$(BUILD)/include -Isrc/third_party/libtmt -Isrc/third_party/fcontext/include
O = $(BUILD)/obj
U = $(BUILD)/util
GEN = $(BUILD)/include/gen.stamp

LIBSRC = $(sort $(wildcard src/*.c) $(wildcard win/tty/*.c) win/rl/winrl.cc)
OBJS = $(patsubst %,$(O)/%.o,$(basename $(LIBSRC)))
FCOBJS = $(addprefix $(O)/src/third_party/fcontext/,source/stack.o asm/make_x86_64_sysv_elf_gas.o asm/jump_x86_64_sysv_elf_gas.o)
TPLIBS = $(O)/libfcontext.a $(O)/libtmt.a

SPECIAL = $(addsuffix .des,bigroom castle endgame gehennom knox medusa mines oracle sokoban tower yendor)
QUEST = $(addsuffix .des,Arch Barb Caveman Healer Knight Monk Priest Ranger Rogue Samurai Tourist Valkyrie Wizard)
DATHELP = help hh cmdhelp keyhelp history opthelp wizhelp hh367 history367
DATIN = $(DATHELP) $(SPECIAL) $(QUEST) bogusmon.txt data.base dungeon.def engrave.txt epitaph.txt oracles.txt quest.txt \
  rumors.fal rumors.tru tribute license symbols
DATDLB = $(DATHELP) dungeon tribute bogusmon data engrave epitaph oracles options options367 quest.dat rumors
TOOLS = $(addprefix $(U)/,makedefs dgn_comp lev_comp dlb mkcanon)
HDRS = $(wildcard include/*.h)

.PHONY: all lib data install clean test verify bench shadow phases pgo
all: lib data
lib: $(BUILD)/libpufferhack.so
data: $(BUILD)/dat/nhdat

# '+' hands make's jobserver to the LTO link (else -flto=auto runs one job per hardware thread)
$(BUILD)/libpufferhack.so: $(OBJS) $(TPLIBS) src/pufferhack.map
	+$(CXX) -fPIC $(CXXFLAGS) $(LTOFLAGS) -Wl,-Bsymbolic-functions -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc \
	  -Wl,--wrap=realloc -shared -Wl,-soname,libpufferhack.so -Wl,--version-script=src/pufferhack.map -o $@ $(OBJS) \
	  -lm $(TPLIBS)

# three archives in CMake's order: the same members and link as its build
$(O)/libfcontext.a: $(FCOBJS)
$(O)/libtmt.a: $(O)/src/third_party/libtmt/tmt.o
$(TPLIBS):
	rm -f $@ && $(AR) qc $@ $^

# the digest's definition id covers its own source
PHD_SHA_C := $(shell sha256sum src/ph_digest.c | cut -c1-16)
PHD_SHA_H := $(shell sha256sum include/ph_digest.h | cut -c1-16)
$(O)/src/ph_digest.o: CPPFLAGS += -DPHD_SRC_SHA_C=0x$(PHD_SHA_C)ULL -DPHD_SRC_SHA_H=0x$(PHD_SHA_H)ULL
$(O)/src/pufferhack.o: CPPFLAGS += -DPH_DATA_DIR='"$(DATA_DIR)"'

$(O)/%.o: %.c | $(GEN)
	@mkdir -p $(@D)
	$(CC) $(DEFS) -DNH_POOL_ALLOC -DNH_TLS_INITIAL_EXEC $(INCS) $(CPPFLAGS) $(CFLAGS) $(LTOFLAGS) -fPIC $(WARN) -MMD -MP \
	  -c $< -o $@

$(O)/%.o: %.cc | $(GEN)
	@mkdir -p $(@D)
	$(CXX) $(DEFS) -DNH_POOL_ALLOC -DNH_TLS_INITIAL_EXEC $(INCS) $(CPPFLAGS) $(CXXFLAGS) -std=gnu++14 $(LTOFLAGS) -fPIC \
	  $(WARN) -MMD -MP -c $< -o $@

$(O)/src/third_party/%.o: src/third_party/%.c
	@mkdir -p $(@D)
	$(CC) $(TPDEFS) $(CFLAGS) $(TPSTD) $(LTOFLAGS) -fPIC $(WARN) -c $< -o $@

$(O)/src/third_party/%.o: src/third_party/%.S
	@mkdir -p $(@D)
	$(CC) $(TPDEFS) -O3 -DNDEBUG -fPIC $(WARN) -c $< -o $@

$(O)/src/third_party/libtmt/%.o: TPDEFS = $(DEFS)
$(O)/src/third_party/libtmt/%.o: TPSTD = -std=gnu11
$(O)/src/third_party/fcontext/%.o: TPDEFS = -DBOOST_CONTEXT_EXPORT= -Isrc/third_party/fcontext/include/fcontext

# host tools; gc-sections drops nh_ctx_gen.c's unused reference into mon.c (CMake needs LTO for that)
TOOLCC = $(HOSTCC) $(HOSTCFLAGS) $(DEFS) -Iinclude -I$(BUILD)/include $(WARN) -ffunction-sections -Wl,--gc-sections
$(U)/makedefs: util/makedefs.c src/monst.c src/objects.c $(HDRS)
	@mkdir -p $(@D)
	$(TOOLCC) -DNLE_OBJECTS_GLOBAL -DNLE_BUILD_EPOCH=$(NLE_BUILD_EPOCH) -o $@ $(filter %.c,$^)
$(U)/mkcanon: util/mkcanon.c src/objects.c $(HDRS)
	@mkdir -p $(@D)
	$(TOOLCC) -o $@ $<
$(U)/dgn_comp: util/dgn_main.c util/panic.c src/alloc.c util/dgn_yacc.c util/dgn_lex.c $(HDRS) $(GEN)
	$(TOOLCC) -o $@ $(filter %.c,$^)
$(U)/lev_comp: util/lev_main.c util/panic.c src/decl.c src/nh_ctx_gen.c src/nh_ctx_fixup.c src/monst.c src/objects.c \
  src/alloc.c src/drawing.c util/lev_yacc.c util/lev_lex.c $(HDRS) $(GEN)
	$(TOOLCC) -DNLE_OBJECTS_GLOBAL -DNLE_LEVEL_COMPILER -o $@ $(filter %.c,$^)
$(U)/dlb: util/dlb_main.c src/dlb.c util/panic.c src/alloc.c $(HDRS) $(GEN)
	$(TOOLCC) -DNLE_OBJECTS_GLOBAL -o $@ $(filter %.c,$^)

# makedefs -v writes ../include/date.h and ../dat/options, so it runs here only
$(GEN): $(U)/makedefs $(U)/mkcanon
	@mkdir -p $(BUILD)/include $(BUILD)/dat
	cd $(U) && ./makedefs -v && ./makedefs -o && ./makedefs -p && ./mkcanon ../include/appearance_canon.h
	@touch $@

$(BUILD)/dat/nhdat: $(addprefix dat/,$(DATIN)) $(TOOLS) $(GEN)
	cp $(addprefix dat/,$(DATIN)) $(BUILD)/dat/
	# license and symbols go where NLE installs them (its dat/CMakeLists.txt), in dat/: NetHack, which looks for them in the
	# data directory itself, does not find them there, so ? -> license says "Cannot open" as stock does
	mkdir -p $(BUILD)/dat/dat && mv $(BUILD)/dat/license $(BUILD)/dat/symbols $(BUILD)/dat/dat/
	sed -e 's/NetHack version 3\.6\.6 \[post-release\]/NetHack version 3.6.7/' -e 's/through 3\.6\.6,/through 3.6.7,/' \
	  $(BUILD)/dat/options > $(BUILD)/dat/options367
	cd $(BUILD)/dat && for o in s d r q h e; do ../util/makedefs -$$o || exit 1; done && ../util/dgn_comp dungeon.pdf && \
	  ../util/lev_comp $(SPECIAL) && ../util/lev_comp $(QUEST) && touch perm record logfile xlogfile && \
	  LC_ALL=C ../util/dlb cf nhdat $(DATDLB) $$(LC_ALL=C ls *.lev)

install: all
	install -d $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/share/nethackdir
	install -m 755 $(BUILD)/libpufferhack.so $(DESTDIR)$(PREFIX)/lib/
	install -m 644 include/pufferhack.h $(DESTDIR)$(PREFIX)/include/
	cp -rp $(BUILD)/dat/* $(DESTDIR)$(PREFIX)/share/nethackdir/

clean:
	rm -rf $(BUILD)

# the verifier (verify/README.md): compare, the stock references (verify/run.sh stock: NLE 0.9.0 for NetHack 3.6.6, NLE 1.3.0
# for 3.6.7, from their sdists with cmake) and the stock side of the fingerprint for each, src/ph_digest.c built against that
# reference's headers and linked to it
V = verify/build
VFLAGS = -O2 -g -march=x86-64-v3 -Wall -Wno-unused-function -Wno-format-truncation -Iinclude -Isrc/third_party/fcontext/include
STOCKDEFS = -DDEFAULT_WINDOW_SYS='"rl"' -DDLB -DGCC_WARN -DHACKDIR='"/nonexistent"' -DNOCLIPPING -DNOCWD_ASSUMPTIONS -DNOMAIL \
  -DNOTPARMDECL -DNLE_ALLOW_SEEDING -DNLE_USE_TILES -DPHD_STOCK -DPHD_SRC_SHA_C=0x$(PHD_SHA_C)ULL -DPHD_SRC_SHA_H=0x$(PHD_SHA_H)ULL
verify: all $(V)/compare $(V)/stock366.so $(V)/stock367.so
$(V)/compare: verify/compare.c verify/keys.h include/ph_digest.h include/nletypes.h
	@mkdir -p $(V)
	$(CC) $(VFLAGS) -rdynamic -o $@ $< -ldl
$(V)/stock366.so: src/ph_digest.c include/ph_digest.h $(GEN) $(V)/stock/ref/libnethack.so
	$(CC) -O2 -g -march=x86-64-v3 -fPIC -shared $(STOCKDEFS) -I$(V)/stock/src/nle-0.9.0/include -I$(V)/stock/cmake/include \
	  -I$(BUILD)/include -Iinclude -Wno-deprecated-declarations -o $@ src/ph_digest.c -L$(V)/stock/ref -l:libnethack.so
$(V)/stock367.so: src/ph_digest.c include/ph_digest.h $(GEN) $(V)/stock367/ref/libnethack.so
	$(CC) -O2 -g -march=x86-64-v3 -fPIC -shared $(STOCKDEFS) -I$(V)/stock367/src/nle-1.3.0/include \
	  -I$(V)/stock367/cmake/include -Isrc/third_party/fcontext/include -I$(BUILD)/include -Iinclude -Wno-deprecated-declarations \
	  -o $@ src/ph_digest.c -L$(V)/stock367/ref -l:libnethack.so
$(V)/stock/ref/libnethack.so:
	verify/run.sh stock 366
$(V)/stock367/ref/libnethack.so:
	verify/run.sh stock 367

# the check build: every cache audited against stock's state after every key (src/ph_shadow.c), in build/shadow/
shadow:
	$(MAKE) BUILD=build/shadow XDEFS=-DPH_SHADOW all

# the phase-timing build: cycles and RNG draws per phase of a turn (src/ph_phases.c), in build/phases/
phases:
	$(MAKE) BUILD=build/phases XDEFS=-DPH_PHASES all

# the throughput benchmark: bench/README.md
bench: all bench/phbench
# a profile-guided library in build/pgo/, trained on the recorded games in bench/pgo-train.tar.gz (bench/pgo.sh)
pgo: bench/phbench
	bash bench/pgo.sh
bench/phbench: bench/phbench.c include/pufferhack.h verify/keys.h
	$(CC) -O2 -march=x86-64-v3 -Wall -Wno-unused-function -Wno-format-truncation -Iinclude -o $@ $< -ldl -lpthread

-include $(OBJS:.o=.d)

# make test: every test in tests/ (tests/README.md), built against the library and run by tests/run.sh
TESTS = smoke build kitkeep movesused kprops floor route badoptions teardown caches latebind ckptopts ckpt_save \
  ckpt_history ckpt_diff config keylog stopped seedapi
TFLAGS = -O1 -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Iinclude -Isrc/third_party/fcontext/include -Iverify \
  -Itests

$(BUILD)/test/%: tests/%.c $(BUILD)/libpufferhack.so $(HDRS) tests/engine.h verify/keys.h
	@mkdir -p $(@D)
	$(CC) $(TFLAGS) -o $@ $< -L$(BUILD) -lpufferhack -Wl,-rpath,$(abspath $(BUILD))

# rndargs builds the engine's own rnd.c, not the library
$(BUILD)/test/rndargs: tests/rndargs.c src/rnd.c src/isaac64.c $(HDRS)
	@mkdir -p $(@D)
	$(CC) $(DEFS) $(INCS) -O1 $(WARN) -o $@ tests/rndargs.c src/rnd.c src/isaac64.c

# heldzap sets the hero's trap state directly, so it reads the engine's headers as the library's objects do
$(BUILD)/test/heldzap: tests/heldzap.c $(BUILD)/libpufferhack.so $(HDRS) | $(GEN)
	@mkdir -p $(@D)
	$(CC) $(DEFS) -DNH_POOL_ALLOC -DNH_TLS_INITIAL_EXEC $(INCS) -O1 $(WARN) -o $@ tests/heldzap.c -L$(BUILD) -lpufferhack \
	  -Wl,-rpath,$(abspath $(BUILD))

test: all $(addprefix $(BUILD)/test/,$(TESTS) rndargs heldzap)
	sh tests/run.sh $(BUILD)
