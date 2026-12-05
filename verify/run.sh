#!/bin/bash
# run.sh: PufferHack against stock NLE (README.md).
#   run.sh check LIBDIR [--quick] [--out DIR] [--jobs N] [--unpinned]
#       every pass of PASSES below into OUT/NAME (--quick: without the reach and trained corpora); OUT/summary.txt has a line per
#       pass and the result
#   run.sh pass LIBDIR GAMES [compare's options] [--out DIR] [--jobs N] [--unpinned]
#       one pass. GAMES: ci (13 corpora), ci+excluded (+ keys_excluded), corpus names separated by commas (games.tsv and the
#       fetched manifests), a manifest (corpus, log relative to it, sha256, keys), or a list of key logs
#   run.sh stock 366|367    a stock reference built from its pinned sdist (NLE 0.9.0 for NetHack 3.6.6, NLE 1.3.0 for 3.6.7)
#   run.sh fetch [NAME...]  the release corpora of games.tsv into data/, from CORPORA_DIR (a directory holding the tarballs) or
#                           CORPORA_URL; every tarball, manifest and log checked against its pin
#   run.sh pack OUT.tar.gz NAME ROOT MANIFEST [CORPUS...]   a corpus release asset; prints its row for games.tsv
# A pass is PASS when the reference and the fingerprint definition equal their pins below, every log equals its pin, and
# compare passes: every game identical, a listed stock crash, or differing exactly as expected.tsv lists, and every planted
# control caught. With --unpinned any reference and any fingerprint definition both sides share is used, and a pass that would
# be PASS is UNPINNED. --controls 0 gives UNCONTROLLED.
set -o pipefail
V=$(cd "$(dirname "$0")" && pwd); B=$V/build; D=${CORPORA_DATA:-$V/data}

# the pins: stock NLE's sources and the reference built from each, and the reviewed fingerprint definition (a new one is
# pinned only after the coverage checks in README.md have passed on it)
declare -A PIN=(
  [366.sdist]=nle-0.9.0.tar.gz
  [366.url]=https://files.pythonhosted.org/packages/12/4f/af454188d1f16c7023c54dc0c89199c571ccfffe55f0a6a829ec96c62685/nle-0.9.0.tar.gz
  [366.sdist_sha256]=a98644bdd547017cdde9fdf589b245da98ff8753327285e949d506d9006f10d4
  [366.date_h_sha256]=dd4a1b804e135038ce4ab33b469b06a5a10a632b45f854c2679ff8b6bbbc7737
  [366.library_sha256]=f0b4a412a8a3aa2f3cfb80cf198deac0a3d201c398a3266abfaa7b1808fd5390
  [366.nhdat_sha256]=cc8e7a7b3db370b503b2bd605bdea4bdfa875cc735906c855137242aee30e5c8
  [367.sdist]=nle-1.3.0.tar.gz
  [367.url]=https://files.pythonhosted.org/packages/2a/36/b8d5e7e394640a1d7aed2110b7911b3574f902158dadf04f1042f5f13ee5/nle-1.3.0.tar.gz
  [367.sdist_sha256]=598871072652861541a1c1e56caf51851f311b062d7830d9ebf452119e53205d
  [367.date_h_sha256]=77aea49e173f93b441b5478faae78e140685b2831dbe5a98c3dcadbd0a4ab407
  [367.library_sha256]=c5133ce509b8c68af8e1668a0f066404680fa696203f4248cf47eecf7ac4c5fc
  [367.nhdat_sha256]=3647741836ad48e3348017eb359c4403255a8ba41100700d07c5cadf9500200c
  # NLE 1.3.0's CMake fetches these at configure time (pybind11 configures only)
  [367.deps]="deboost_context=https://github.com/septag/deboost.context.git@259fc4103bad6bb484d5ff426ace56ac557107a4
              bzip2=https://sourceware.org/git/bzip2.git@fbc4b11da543753b3b803e5546f56e26ec90c2a7
              pybind11=https://github.com/pybind/pybind11.git@f5fbe867d2d26e4a0a9177a51f6e568868ad3dc8"
  # both: CMake Release (-O3 -DNDEBUG) with this gcc, as pip builds NLE; the __FILE__ prefix and build stamp the certified
  # references were built with (strings in the binary, not paths on this machine)
  [compiler]="gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0"
  [file_prefix]=/puffertank/nle-stock
  [build_epoch]=1788913779
  [digest]=fda31b2dab6fcf81
)
# the passes of check: name | games | compare's options (--version 367: the engine plays NetHack 3.6.7 against NLE 1.3.0;
# --ckpt 97 --probes: a checkpoint transplant every 97 keys and every probe after every key; --partial: the trainer's fills;
# --fork-jobs 1: every engine game in one process, so state leaking from one game into the next shows)
PASSES="
regress              | regress,regress_setseed                     | --fork-jobs 1
regress_bindall      | regress,regress_bindall,regress_setseed     | --bind-all --fork-jobs 1
regress_ckpt         | regress_ckpt,regress_probe                  | --ckpt 97 --probes --fork-jobs 1 --controls 1
regress_ckpt_bindall | regress_ckpt                                | --ckpt 97 --probes --bind-all --fork-jobs 1 --controls 1
urandom              | regress_urandom                             | --urandom-fixed --controls 1
urandom_bindall      | regress_urandom                             | --urandom-fixed --controls 1 --bind-all
badoptions           | regress_pre                                 | --fork-jobs 1 --fresh 0 --controls 0
badoptions_bindall   | regress_pre                                 | --fork-jobs 1 --fresh 0 --controls 0 --bind-all
ci                   | ci+excluded                                 |
ci_bindall           | ci+excluded                                 | --bind-all
ci_ckpt              | ci+excluded                                 | --ckpt 97 --probes
ci_ckpt_bindall      | ci+excluded                                 | --ckpt 97 --probes --bind-all
ci_partial           | ci+excluded                                 | --partial
regress367           | regress                                     | --fork-jobs 1 --version 367
ci367                | ci+excluded                                 | --version 367
ci367_bindall        | ci+excluded                                 | --bind-all --status-ref --version 367
ci367_ckpt           | ci+excluded                                 | --ckpt 97 --probes --version 367
ci367_partial        | ci+excluded                                 | --partial --version 367
reach                | keys_reach,keys_reach_r1                    |
reach_bindall        | keys_reach,keys_reach_r1                    | --bind-all
trained              | keys_trained                                |
reach367             | keys_reach,keys_reach_r1                    | --version 367
trained367           | keys_trained                                | --version 367
"
CI="keys_both keys_champ keys_fz2wiz keys_fz2plain keys_scen keys_cov keys_cov2 keys_cov3 keys_cov4 keys_cov5 keys_cov6 keys_fz3 keys_wiz"
sha() { sha256sum < "$1" | cut -d' ' -f1; }
die() { echo "$*" >&2; exit 1; }

# ---------------------------------------------------------------- stock: a reference from pinned inputs, with NetHack 3.7's
# attknum = 0 in hitum_cleave (3.6.6 reads it uninitialised), CMake Release with gcc (target nethack), and the certified
# references' __FILE__ prefix and build stamp. The sdist comes from $NLE_SDIST, else build/dl/, else its URL; NLE 1.3.0's
# dependencies from $STOCK_DEPS/NAME, else their pinned commits. Needs gcc, g++, cmake, make, patch, python3 (and git for 367).
stock() {
  local VER=${1:-366} J=${JOBS:-8} DL=$B/dl O S T G PY PL PI H L N
  case $VER in 366) O=$B/stock;; 367) O=$B/stock367;; *) die "usage: run.sh stock 366|367";; esac
  for t in gcc g++ cmake make patch python3; do command -v $t > /dev/null || die "STOCK_FAIL $t not found"; done
  mkdir -p $O $DL; T=${NLE_SDIST:-$DL/${PIN[$VER.sdist]}}
  if [ ! -s "$T" ]; then
    echo "fetching ${PIN[$VER.url]}"
    curl -fsSL -o "$T.part" "${PIN[$VER.url]}" || die "STOCK_FAIL download ${PIN[$VER.url]}"; mv "$T.part" "$T"
  fi
  [ "$(sha "$T")" = "${PIN[$VER.sdist_sha256]}" ] || die "STOCK_FAIL $T has sha256 $(sha "$T"), pinned ${PIN[$VER.sdist_sha256]}"
  G=$(gcc --version | head -1)
  [ "$G" = "${PIN[compiler]}" ] || echo "note: gcc here is '$G', the reference was built with '${PIN[compiler]}': the library will differ in bytes (run.sh --unpinned)"
  rm -rf $O/src $O/cmake $O/ref $O/date.mtime; mkdir -p $O/src
  tar -xzf "$T" -C $O/src; S=$(cd $O/src/${PIN[$VER.sdist]%.tar.gz} && pwd -P)
  patch -s -p1 -d $S <<'PATCH'
--- a/src/uhitm.c
+++ b/src/uhitm.c
@@ -559,7 +559,7 @@
      */
     for (count = 3; count > 0; --count) {
         struct monst *mtmp;
-        int tx, ty, tmp, dieroll, mhit, attknum, armorpenalty;
+        int tx, ty, tmp, dieroll, mhit, attknum = 0, armorpenalty;

         /* ++i, wrap 8 to i=0 /or/ --i, wrap -1 to i=7 */
         i = (i + (clockwise ? 1 : 7)) % 8;
PATCH
  # pybind11 looks Python up as pip would hand it over (no Python target is built, the headers need not exist)
  PY=$(command -v python3); read PL PI < <($PY -I -c 'import sysconfig; print(sysconfig.get_config_var("LIBDIR"), sysconfig.get_paths()["include"])')
  local DEPS=() d u c W
  for x in ${PIN[$VER.deps]}; do  # each from its pinned commit, the configure-time fetch disconnected
    d=${x%%=*}; u=${x#*=}; c=${u##*@}; u=${u%@*}; W=$DL/$d-$c
    if [ ! -d $W ]; then
      git clone -q "${STOCK_DEPS:+$STOCK_DEPS/$d}${STOCK_DEPS:-$u}" $W.part || die "STOCK_FAIL clone $d"
      git -C $W.part checkout -q $c || die "STOCK_FAIL $d has no commit $c"; mv $W.part $W
    fi
    [ "$(git -C $W rev-parse HEAD)" = "$c" ] || die "STOCK_FAIL $W is not at $c"
    DEPS+=("-DFETCHCONTENT_SOURCE_DIR_$(echo $d | tr a-z A-Z)=$W")
  done
  [ ${#DEPS[@]} -gt 0 ] && DEPS+=(-DFETCHCONTENT_FULLY_DISCONNECTED=ON "-DPython_EXECUTABLE=$PY")
  CC=gcc CXX=g++ cmake -S $S -B $O/cmake -DCMAKE_BUILD_TYPE=Release -DUSE_SEEDING=ON -DPYTHON_EXECUTABLE=$PY -DPYTHON_LIBRARY=$PL \
    -DPYTHON_INCLUDE_DIR=$PI "${DEPS[@]}" "-DCMAKE_C_FLAGS=-fmacro-prefix-map=$S=${PIN[file_prefix]}" \
    "-DCMAKE_CXX_FLAGS=-fmacro-prefix-map=$S=${PIN[file_prefix]}" > $O/cmake.log 2>&1 || die "STOCK_FAIL cmake configure ($O/cmake.log)"
  cmake --build $O/cmake --target nethack -j$J > $O/build.log 2>&1 || die "STOCK_FAIL build ($O/build.log)"
  # the build stamp: makedefs wrote the current time; version.c alone includes date.h and is rebuilt with the pinned one
  H=$O/cmake/include/date.h
  touch -r $H $O/date.mtime
  python3 -I - $H ${PIN[build_epoch]} <<'PY'
import re, sys, time
p, ep = sys.argv[1], int(sys.argv[2])
s = open(p).read()
od = re.search(r'#define BUILD_DATE "([^"]*)"', s).group(1); rd = time.asctime(time.gmtime(ep))
ot = re.search(r'#define BUILD_TIME \((\d+)UL\)', s).group(1)
open(p, 'w').write(s.replace(od, rd).replace(f'({ot}UL)', f'({ep}UL)').replace(od[4:], rd[4:]))
PY
  touch -r $O/date.mtime $H
  [ "$(sha $H)" = "${PIN[$VER.date_h_sha256]}" ] || die "STOCK_FAIL $H has sha256 $(sha $H), pinned ${PIN[$VER.date_h_sha256]}"
  rm -f $O/cmake/CMakeFiles/nethack.dir/src/version.c.o
  cmake --build $O/cmake --target nethack -j$J >> $O/build.log 2>&1 || die "STOCK_FAIL relink ($O/build.log)"
  mkdir -p $O/ref/nethackdir; cp $O/cmake/libnethack.so $O/ref/
  for f in $O/cmake/dat/*; do case ${f##*/} in CMakeFiles | Makefile | cmake_install.cmake) ;; *) cp -p "$f" $O/ref/nethackdir/ ;; esac; done
  L=$(sha $O/ref/libnethack.so); N=$(sha $O/ref/nethackdir/nhdat)
  [ "$N" = "${PIN[$VER.nhdat_sha256]}" ] || die "STOCK_FAIL nhdat has sha256 $N, pinned ${PIN[$VER.nhdat_sha256]}"
  if [ "$L" = "${PIN[$VER.library_sha256]}" ]; then echo "STOCK_OK $O/ref/libnethack.so $L (the pinned reference, byte for byte)"
  else echo "STOCK_DIFFERS $O/ref/libnethack.so $L, pinned ${PIN[$VER.library_sha256]} (compiler '$G')"; fi
}

# ---------------------------------------------------------------- fetch: each tarball whole, its manifest and every log in it
# checked against their pins before anything is kept
fetch() {
  local URL=${CORPORA_URL:-https://github.com/OWNER/PufferHack/releases/download/TAG}  # placeholder until the assets are published
  mkdir -p "$D"
  grep '^tarball' "$V/games.tsv" | while IFS=$'\t' read -r _ A ASHA BYTES MAN MSHA CORPORA; do
    local N=${MAN%.tsv} T
    [ $# -gt 0 ] && ! printf '%s\n' "$@" | grep -qx "$N" && continue
    if [ -s "$D/$MAN" ] && [ "$(cat "$D/.$N.ok" 2> /dev/null)" = "$ASHA" ] && [ "$(sha "$D/$MAN")" = "$MSHA" ]; then
      echo "FETCH_OK $N (already in $D)"; continue; fi
    T=$(mktemp -d "$D/.fetch.XXXXXX")
    if [ -n "$CORPORA_DIR" ]; then cp "$CORPORA_DIR/$A" "$T/$A" || { rm -rf "$T"; die "FETCH_FAIL $N: $CORPORA_DIR/$A"; }
    else
      case $URL in *OWNER*) rm -rf "$T"; die "FETCH_FAIL $N: set CORPORA_URL to the release's download base, or CORPORA_DIR to a directory with $A";; esac
      curl -fsSL -o "$T/$A" "$URL/$A" || { rm -rf "$T"; die "FETCH_FAIL $N: download $URL/$A"; }
    fi
    [ "$(sha "$T/$A")" = "$ASHA" ] || { rm -rf "$T"; die "FETCH_FAIL $N: $A has sha256 $(sha "$T/$A"), pinned $ASHA"; }
    mkdir "$T/x"; tar -xzf "$T/$A" -C "$T/x"
    [ "$(sha "$T/x/$MAN")" = "$MSHA" ] || { rm -rf "$T"; die "FETCH_FAIL $N: $MAN differs from its pin"; }
    (cd "$T/x" && grep -v '^#' "$MAN" | awk -F'\t' '{print $3 "  " $2}' | sha256sum -c --quiet --strict) \
      || { rm -rf "$T"; die "FETCH_FAIL $N: logs differ from $MAN"; }
    for c in $CORPORA; do rm -rf "${D:?}/$c"; mv "$T/x/$c" "$D/$c"; done
    mv "$T/x/$MAN" "$D/$MAN"; echo "$ASHA" > "$D/.$N.ok"; rm -rf "$T"
    echo "FETCH_OK $N: $(grep -vc '^#' "$D/$MAN") logs ($CORPORA) in $D"
  done
}

# ---------------------------------------------------------------- pack: MANIFEST's rows (of the CORPUS names; all without
# any) checked against their sha256 and packed with NAME.tsv, their manifest, into a reproducible tar.gz (sorted, mtime 0,
# root-owned, gzip -n)
pack() {
  local OUT=$1 NAME=$2 R=$3 MAN=$4 T; shift 4
  T=$(mktemp -d); trap 'rm -rf "$T"' RETURN
  python3 -I - "$R" "$MAN" "$T/$NAME.tsv" "$T/list" "$NAME" "$@" <<'PY' || return 1
import hashlib, os, sys
root, man, out, lst, name, sel = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], set(sys.argv[6:])
rows = [l.rstrip('\n').split('\t') for l in open(man) if not l.startswith('#') and l.strip()]
rows = [r for r in rows if not sel or r[0] in sel]
bad = [r[1] for r in rows if hashlib.sha256(open(os.path.join(root, r[1]), 'rb').read()).hexdigest() != r[2]]
if bad or not rows:
    sys.exit(f'pack: {len(bad)} logs differ from their sha256 ({bad[:3]}), {len(rows)} rows')
with open(out, 'w') as o:
    o.write('# corpus\tlog\tsha256\tkeys\n')
    for r in rows: o.write('\t'.join(r[:4]) + '\n')
with open(lst, 'w') as o:
    for r in sorted(rows, key=lambda r: r[1]): o.write(r[1] + '\n')
print(f'{name}: {len(rows)} logs, {sum(int(r[3]) for r in rows)} keys, corpora {" ".join(sorted({r[0] for r in rows}))}')
PY
  local TF="--sort=name --format=gnu --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=u=rw,go=r"
  tar -C "$T" $TF -cf "$T/a.tar" "$NAME.tsv"
  tar -C "$R" $TF -h --no-recursion -rf "$T/a.tar" -T "$T/list"
  gzip -n -9 < "$T/a.tar" > "$OUT"
  printf 'tarball\t%s\t%s\t%s\t%s\t%s\t(the corpora)\n' "$(basename "$OUT")" "$(sha "$OUT")" "$(stat -c %s "$OUT")" "$NAME.tsv" "$(sha "$T/$NAME.tsv")"
}

# ---------------------------------------------------------------- pass: one compare run, with its provenance and pins
pass() {
  local LIB=$1 SPEC=$2; shift 2
  local OUT= JOBS=$(nproc) UNPIN=0 NHV=366 A=() T0 SFX REF SDAT SDIG RSHA IDS FID SID RES RC
  while [ $# -gt 0 ]; do case $1 in
    --out) OUT=$2; shift 2;; --jobs) JOBS=$2; shift 2;; --unpinned) UNPIN=1; shift;;
    --version) NHV=$2; A+=(--version "$2"); shift 2;;
    *) A+=("$1"); shift;; esac; done
  [ -n "$SPEC" ] && [ -f "$LIB/libpufferhack.so" ] || die "usage: run.sh pass LIBDIR GAMES [compare's options] [--out DIR] (see the header)"
  case $NHV in 366) SFX=stock;; 367) SFX=stock367;; *) die "run.sh: --version 366 or 367";; esac
  LIB=$(cd "$LIB" && pwd); REF=$B/$SFX/ref/libnethack.so; SDAT=$B/$SFX/ref/nethackdir; SDIG=$B/stock$NHV.so
  for f in "$B/compare" "$SDIG" "$REF"; do [ -e "$f" ] || die "run.sh: $f missing (make verify)"; done
  OUT=${OUT:-$V/runs/$(basename "${SPEC%%.*}" | tr ',/+' '__p')_$(date -u +%m%d_%H%M%S)}; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
  : > "$OUT/summary.txt"; T0=$(date +%s.%N)
  say() { echo "$*" | tee -a "$OUT/summary.txt"; }
  fail() { say "$1"; say "result  FAIL ($OUT)"; return 1; }
  # the game list: every log against its pin, every fetched manifest against its pin in games.tsv
  python3 -I - "$SPEC" "$V" "$D" "$OUT/games.tsv" "$JOBS" "$CI" > "$OUT/corpus.txt" <<'PY'
import hashlib, os, sys
from concurrent.futures import ProcessPoolExecutor
spec, v, d, out, jobs, ci = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), sys.argv[6].split()
def h(p):
    try: return hashlib.sha256(open(p, 'rb').read()).hexdigest()
    except OSError: return 'MISSING'
def table(m):  # corpus, log (relative to the manifest), sha256, keys
    b = os.path.dirname(os.path.abspath(m))
    return [(r[0], os.path.join(b, r[1]), r[2], int(r[3])) for r in (l.rstrip('\n').split('\t') for l in open(m))
            if r[0] and not r[0].startswith('#')]
rows, src, bad = [], '', []
if spec in ('ci', 'ci+excluded') or (not spec.endswith('.tsv') and not os.path.isfile(spec)):
    sel = ci + (['keys_excluded'] if spec == 'ci+excluded' else []) if spec in ('ci', 'ci+excluded') else spec.split(',')
    g = [l.rstrip('\n').split('\t') for l in open(os.path.join(v, 'games.tsv')) if l.strip() and not l.startswith('#')]
    known = [(r[1], os.path.join(v, r[2]), r[3], int(r[4]), 'games.tsv') for r in g if r[0] == 'log']
    for r in g:
        if r[0] != 'tarball': continue
        p = os.path.join(d, r[4])
        if not os.path.exists(p): continue
        if h(p) != r[5]: bad.append(f'{p}: sha256 {h(p)[:16]}, games.tsv pins {r[5][:16]}'); continue
        known += [x + (p,) for x in table(p)]
    used = []
    for c in sel:
        cr = [r for r in known if r[0] == c]
        if not cr: bad.append(f'no corpus {c} in games.tsv or {d} (run.sh fetch fetches the release corpora)'); continue
        rows += [r[1:4] for r in cr]; used += sorted({r[4] for r in cr} - set(used))
    src = ' '.join(used)
elif spec.endswith('.tsv'):
    src = spec; rows = [r[1:] for r in table(spec)]
else:
    src = spec; rows = [(l.strip(), '', 0) for l in open(spec) if l.strip()]
with ProcessPoolExecutor(max(1, jobs)) as ex:
    for (p, want, k), got in zip(rows, ex.map(h, [r[0] for r in rows], chunksize=256)):
        if got == 'MISSING' or (want and got != want): bad.append(f'{p}: {got[:16]} want {want[:16]}')
names = set()
with open(out, 'w') as o:
    for p, want, k in rows:
        n = os.path.basename(os.path.dirname(p)) + '/' + os.path.basename(p)[:-5] if p.endswith('.keys') else p
        if n in names: bad.append(f'{n}: listed twice')
        names.add(n); o.write(f'{p}\t{n}\t{k}\n')
print(len(rows), sum(r[2] for r in rows), len(bad), sum(1 for r in rows if r[1]), src)
for b in bad[:50]: print('BAD', b)
PY
  local NG LOGGED NBAD NSHA SRC
  read NG LOGGED NBAD NSHA SRC < <(head -1 "$OUT/corpus.txt")
  [ "${NBAD:-1}" = 0 ] && [ "${NG:-0}" -gt 0 ] || { fail "corpus  FAIL ${NBAD:-?} logs or manifests missing or changed: $(grep -m1 '^BAD' "$OUT/corpus.txt" | cut -c5-200)"; return 1; }
  say "corpus  PASS $NG games, $LOGGED logged keys ($SPEC from $SRC$([ "$NSHA" = "$NG" ] && echo ', every log checked against its sha256' || echo ", $NSHA logs checked against a sha256, the rest only found"))"
  RSHA=$(sha "$REF"); IDS=$("$B/compare" id --lib "$LIB" --ref "$REF" --stock-digest "$SDIG")
  FID=$(echo "$IDS" | awk '$1 == "fork" {print $2}'); SID=$(echo "$IDS" | awk '$1 == "stock" {print $2}')
  say "engine  $LIB/libpufferhack.so $(sha "$LIB/libpufferhack.so" | cut -c1-16), data $LIB/dat"
  say "stock   $REF ${RSHA:0:16}$([ "$RSHA" = "${PIN[$NHV.library_sha256]}" ] && echo ' (the pinned reference)' || echo " (NOT the pinned reference ${PIN[$NHV.library_sha256]:0:16})")"
  say "harness compare $(sha "$B/compare" | cut -c1-16), stock$NHV.so $(sha "$SDIG" | cut -c1-16), run.sh $(sha "$V/run.sh" | cut -c1-16), expected.tsv $(sha "$V/expected.tsv" | cut -c1-16)${A[*]:+, options ${A[*]}}"
  [ "$RSHA" = "${PIN[$NHV.library_sha256]}" ] || [ $UNPIN = 1 ] || { fail "stock   FAIL the reference is not the pinned build (run.sh stock $NHV, or --unpinned)"; return 1; }
  [ -n "$FID" ] && [ "$FID" = "$SID" ] || { fail "digest  FAIL definition ids differ or missing: engine '$FID', stock '$SID'"; return 1; }
  [ "$FID" = "${PIN[digest]}" ] || [ $UNPIN = 1 ] || { fail "digest  FAIL the fingerprint definition $FID is not the pinned ${PIN[digest]} (README.md: changing the fingerprint)"; return 1; }
  say "digest  $([ "$FID" = "${PIN[digest]}" ] && echo "PASS one definition on both sides, the pinned one ($FID)" || echo "NOTE one definition on both sides, $FID, not the pinned ${PIN[digest]}")"
  local BA=(); [[ " ${A[*]} " == *" --bind-all "* ]] && [[ " ${A[*]} " != *" --status-ref "* ]] && BA=(--ignore obs.bl)
  "$B/compare" run "$OUT/games.tsv" "$OUT" --lib "$LIB" --dat "$LIB/dat" --ref "$REF" --stock-dat "$SDAT" --stock-digest "$SDIG" \
    --expected "$V/expected.tsv" --jobs "$JOBS" "${A[@]}" "${BA[@]}" 2> "$OUT/compare.log" > /dev/null; RC=$?
  case $RC in 0) RES=PASS;; 4) RES=UNCONTROLLED;; 1) RES=FAIL;; *) fail "stock   FAIL compare exited $RC ($OUT/compare.log)"; return 1;; esac
  [ $RES = PASS ] && { [ "$RSHA" != "${PIN[$NHV.library_sha256]}" ] || [ "$FID" != "${PIN[digest]}" ]; } && RES=UNPINNED
  python3 -I - "$OUT" "$RES" "$SPEC" "$LIB" "$(sha "$LIB/libpufferhack.so" | cut -c1-16)" "$REF" "${RSHA:0:16}" "$FID" "$T0" <<'PY'
import json, sys, time
out, res, spec, lib, lsha, ref, rsha, fid, t0 = sys.argv[1:10]
s = json.load(open(out + '/summary.json'))
s.update(result=res, corpus=spec, engine=lib, engine_sha256_16=lsha, reference=ref, reference_sha256_16=rsha, digest_id=fid,
         total_wall_s=round(time.time() - float(t0), 3))
json.dump(s, open(out + '/summary.json', 'w'), indent=1)
PY
  say "result  $RES ($OUT) in $(python3 -c "import time; print(round(time.time() - $T0, 1))") s"
  [ $RES != FAIL ]
}

# ---------------------------------------------------------------- check: every pass, each to give its result (PASS, or
# UNCONTROLLED for the --controls 0 passes; UNPINNED for PASS with --unpinned)
check() {
  local LIB=$1 QUICK=0 OUT= X=() NF=0 N=0 T0=$(date +%s) name games opts WANT RES OK; shift
  while [ $# -gt 0 ]; do case $1 in --quick) QUICK=1; shift;; --out) OUT=$2; shift 2;; --jobs) X+=(--jobs "$2"); shift 2;;
    --unpinned) X+=(--unpinned); shift;; *) die "run.sh check: unknown argument $1";; esac; done
  [ -f "$LIB/libpufferhack.so" ] || die "usage: run.sh check LIBDIR [--quick] [--out DIR] [--jobs N] [--unpinned]"
  OUT=${OUT:-$V/runs/check_$(date -u +%m%d_%H%M%S)}; mkdir -p "$OUT"; : > "$OUT/summary.txt"
  while IFS='|' read -r name games opts; do
    name=$(echo $name); games=$(echo $games); [ -n "$name" ] || continue
    [ $QUICK = 1 ] && [[ $name == reach* || $name == trained* ]] && continue
    WANT=PASS; [[ " $opts " == *" --controls 0 "* ]] && WANT=UNCONTROLLED
    pass "$LIB" "$games" $opts --out "$OUT/$name" "${X[@]}" > "$OUT/$name.log" 2>&1
    RES=$(grep '^result' "$OUT/$name/summary.txt" 2> /dev/null | awk '{print $2}')
    N=$((N + 1)); OK=ok
    [ "$RES" = "$WANT" ] || { [ "$RES" = UNPINNED ] && [ $WANT = PASS ]; } || { OK=FAIL; NF=$((NF + 1)); }
    printf 'run     %-20s %-4s %s: %s\n' "$name" "$OK" "${RES:-NONE}" "$(grep -E '^stock   (PASS|FAIL)' "$OUT/$name/summary.txt" 2> /dev/null | cut -c9-130)" | tee -a "$OUT/summary.txt"
  done <<< "$PASSES"
  RES=$([ $NF = 0 ] && { grep -q ' UNPINNED:' "$OUT/summary.txt" && echo UNPINNED || echo PASS; } || echo FAIL)
  echo "result  $RES: $((N - NF))/$N passes as expected, $LIB/libpufferhack.so $(sha "$LIB/libpufferhack.so" | cut -c1-16) ($OUT) in $(($(date +%s) - T0)) s" | tee -a "$OUT/summary.txt"
  [ $RES != FAIL ]
}

case $1 in
  check|pass|stock|fetch|pack) c=$1; shift; $c "$@";;
  *) sed -n '2,17p' "$0" | cut -c3-; exit 2;;
esac
