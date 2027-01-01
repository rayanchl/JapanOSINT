#!/bin/bash
# tests/unit/run.sh — build and run the unit tests against a scratch database.
#
# Each test #includes the .c it is testing so it can reach static functions, so
# the link line takes every object EXCEPT main.o (its own main) and the object
# of the file under test (duplicate symbols).
#
# Usage:  make -j && tests/unit/run.sh
#
# OBJDIR/CC are overridable so the same tests can run against a sanitizer
# build, which is the point of having them for a threaded change:
#   make CC="cc -fsanitize=thread" OBJ=obj-tsan BIN=bin/japanosint-tsan -j
#   OBJDIR=obj-tsan CC="cc -fsanitize=thread" tests/unit/run.sh
set -u
cd "$(dirname "$0")/../.." || exit 1     # -> native/

OBJDIR="${OBJDIR:-obj}"
CC="${CC:-cc}"
# ThreadSanitizer aborts with "unexpected memory mapping" under the ASLR
# entropy most current kernels default to; setarch -R pins it. Harmless for
# non-sanitizer runs, so it is applied whenever available.
RUNNER="${RUNNER:-}"
if [ -z "$RUNNER" ] && command -v setarch >/dev/null 2>&1; then
  setarch -R true >/dev/null 2>&1 && RUNNER="setarch -R"
fi
[ -d "$OBJDIR" ] || { echo "no $OBJDIR/ — run make first"; exit 2; }

# -Werror=implicit-function-declaration: clang (the macOS CI runner) refuses a call
# with no declaration in scope as an ERROR where gcc only warns, so a test that
# calls a function the merge moved or made static failed to BUILD on macOS and
# built "with a warning" on Linux. Make Linux fail the same way.
CFLAGS="-O1 -g -Wall -Wextra -Wno-unused-parameter -pthread -Ithird_party -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types"
# The same two quote-include paths the main Makefile passes. A test that
# #includes a COLLECTOR reaches `#include "source.h"` and `#include
# "_jp_osint.inc"`, and "" search starts in the directory of the including
# file — collectors/sources/ — not in native/. Without these the collector
# under test does not compile at all, which reads as a broken test rather than
# as a missing -I. Additive: nothing that built before builds differently.
CFLAGS="$CFLAGS -iquote . -iquote collectors/sources"
CFLAGS="$CFLAGS -DJO_REPO_ROOT=\"$(cd .. && pwd)\""
# Ask the Makefile for the link line rather than re-deriving it. The previous
# `pkg-config --libs libcurl openssl 2>/dev/null` had none of the fallbacks the
# Makefile spends fifteen lines explaining are necessary on macOS: openssl@3 is
# keg-only so pkg-config often resolves nothing, and Apple's libcurl is built
# without the WebSocket support lib/ws.c needs. Worse, the 2>/dev/null turned a
# total failure to resolve into an EMPTY STRING, so the failure surfaced as
# undefined EVP_* symbols at link instead of a clear message. Duplicating the
# resolution is why the two drifted; there is now one copy.
LDLIBS="$(make -s -C "$(dirname "$0")/../.." print-ldlibs)"
if [ -z "$LDLIBS" ]; then
  echo "FAILED: could not resolve link libraries via 'make print-ldlibs'." >&2
  echo "Check that libcurl, openssl and mecab are installed and discoverable." >&2
  exit 1
fi
CFLAGS="$CFLAGS $(make -s -C "$(dirname "$0")/../.." print-cflags)"

SCRATCH="${TMPDIR:-/tmp}/jo-unit-$$"
mkdir -p "$SCRATCH"
trap 'rm -rf "$SCRATCH"' EXIT

# THE SUITE IS OFFLINE UNLESS ASKED (JO_UNIT_NETWORK=1).
#
# At least 14 tests reach third-party hosts (Nominatim among them) through
# collectors and pods they exercise; each waited out a 20 s timeout and then
# passed on its failure path, about 700 s of a run (audit 2026-12-12), and it
# sent requests nobody meant to send from a test. So each test runs in a
# network namespace of its own: a loopback interface (up, so the tests' own
# servers on 127.0.0.1 still answer) and no route anywhere else. A third-party
# name fails to resolve at once and the code under test takes the same
# failure path it took after the timeout. Nothing in the code under test
# changes: no proxy variable, no test switch in the product.
#
# Where an unprivileged user namespace is refused (some CI kernels), the tests
# run as they always did, on the host's network, and this says so; that is
# a slower run, not a hidden difference. JO_UNIT_NETWORK=1 asks for the
# host's network explicitly, for checking a test against a live upstream.
OFFLINE=""
if [ "${JO_UNIT_NETWORK:-0}" = 1 ]; then
  echo "--- JO_UNIT_NETWORK=1: tests reach the network ---"
else
  printf '#!/bin/sh\nip link set lo up || exit 125\nexec "$@"\n' > "$SCRATCH/offline.sh"
  chmod +x "$SCRATCH/offline.sh"
  if command -v unshare >/dev/null 2>&1 && command -v ip >/dev/null 2>&1 &&
     unshare -rn "$SCRATCH/offline.sh" true >/dev/null 2>&1; then
    OFFLINE="unshare -rn $SCRATCH/offline.sh"
    echo "--- offline: each test runs in its own network namespace (loopback only; JO_UNIT_NETWORK=1 to reach the network) ---"
  else
    # JO_UNIT_REQUIRE_OFFLINE=1 (set by the Linux CI jobs, which lift the
    # AppArmor restriction on unprivileged user namespaces first) turns this
    # fallback into a failure, so a runner image that starts refusing the
    # namespace cannot quietly put the suite back on the network.
    if [ "${JO_UNIT_REQUIRE_OFFLINE:-0}" = 1 ]; then
      echo "--- FAIL: JO_UNIT_REQUIRE_OFFLINE=1 but no unprivileged network namespace is available (unshare -rn refused) ---" >&2
      exit 1
    fi
    echo "--- NOT offline: no unprivileged network namespace here; tests that reach third-party hosts will wait out their timeouts ---" >&2
  fi
fi
RUNNER="${OFFLINE:+$OFFLINE }$RUNNER"

# ORPHAN OBJECTS ARE NOT PART OF THIS TREE.
#
# This used to link `find $OBJDIR -name '*.o'` — EVERY object, including ones
# whose .c was renamed or moved months ago and which `make` itself never links
# (it derives its object list from the current sources). A moved collector then
# registers its ids TWICE and the binary reports `[registry] DUPLICATE id …`,
# a phantom that does not exist in the repo: `grep` finds exactly one
# definition and the real build is clean. Measured 2026-09-13 on a TSan tree:
# `collectors/sources/anomaly_triage.o` beside `collectors/pod/anomaly_triage.o`
# and twelve more like it, which made the service-index test see 1,846 pivots
# where the source tree has 1,838 — read as a product regression, and it was a
# stale directory. So: keep an object only if its source still exists.
prune_orphans() {                       # stdin: object paths, stdout: the live ones
  local o rel
  while read -r o; do
    rel=${o#"$OBJDIR"/}
    rel=${rel%.o}.c
    if [ -f "$rel" ]; then printf '%s\n' "$o"; else
      printf 'stale object ignored (no %s): %s\n' "$rel" "$o" >&2
    fi
  done
}

under_of() {                            # a test's #included .c, as an object path
  grep -oE '#include "\.\./\.\./[a-z0-9_/]+\.c"' "$1" |
    head -1 | sed 's|#include "../../||; s|"$||; s|\.c$|.o|'
}

# ONE PARTIAL LINK INSTEAD OF 84 FULL ONES.
#
# Every test links the whole tree, so the link line used to be ~1,860 objects
# and the suite spent its time in ld rather than in the tests: measured
# 2026-10-23 on this tree, 35.7 s per test — about fifty minutes of pure
# linking, which is what made the TSan job hit its 90-minute ceiling.
#
# `ld -r` merges the objects NO test excludes into one relocatable object once
# (1.2 s), and each test then links that plus the 53 objects some test does
# exclude: 2.7 s, a 13x saving, for a binary 4 KB different from the old one.
#
# It is a PARTIAL link, not an archive, and that distinction is the whole
# reason this is safe. An `ar` archive measured 0.27 s and produced a binary
# 10.5 MB against 128.3 MB: archive members are pulled only to satisfy an
# undefined symbol, and this tree's collectors self-register from constructors
# that nothing references, so the test ran against an EMPTY registry (`[db]
# seeded sources from registry (0 new … 58047 stale pruned)`) and still printed
# "all passed", because the one it was checked with needs only *some* scheduled
# row. A partial link keeps every section and every .init_array entry, so the
# registry seeds the same 58,047 rows it does without this.
#
# It also keeps the duplicate-symbol check the prune_orphans note above exists
# for — verified rather than assumed: `ld -r` over two objects defining one
# function reports "multiple definition" and exits 1, exactly as the final link
# does. So a stale object that redefines a symbol still fails the build, once
# here instead of 84 times. A duplicate REGISTRATION (same id, different
# symbol) is not a link error either way and is still caught by prune_orphans.
live_objs="$SCRATCH/live.txt"
find "$OBJDIR" -name '*.o' ! -name 'main.o' | prune_orphans | sort -u > "$live_objs"
for src in tests/unit/test_*.c; do under_of "$src"; done |
  sed '/^$/d' | sort -u | sed "s|^|$OBJDIR/|" > "$SCRATCH/under.txt"
grep -vxFf "$SCRATCH/under.txt" "$live_objs" > "$SCRATCH/common.txt"

COMMON=""
# shellcheck disable=SC2046
if ld -r -o "$SCRATCH/common.o" $(cat "$SCRATCH/common.txt") 2>"$SCRATCH/ldr.err"; then
  COMMON="$SCRATCH/common.o"
  echo "--- partial link: $(wc -l < "$SCRATCH/common.txt") objects -> common.o," \
       "$(wc -l < "$SCRATCH/under.txt") kept separate ---"
else
  # Not fatal: fall back to the old full object list. A real duplicate symbol
  # then fails every test's own link instead, so nothing is hidden by this.
  echo "--- partial link unavailable, linking every object per test ---" >&2
  sed -n '1,5p' "$SCRATCH/ldr.err" >&2
fi

objs_for() {                            # the link line for a test's own object
  local under="$1"
  if [ -n "$COMMON" ]; then
    printf '%s %s' "$COMMON" "$(grep -vxF "$OBJDIR/$under" "$SCRATCH/under.txt")"
  else
    grep -vxF "$OBJDIR/$under" "$live_objs"
  fi
}

# ONE SEEDED DATABASE, COPIED, INSTEAD OF 88 DERIVED FROM SCRATCH.
#
# db_open() applies the schema, runs the boot migrations and seeds `sources`
# from the registry — 58,055 sources x two prepared statement steps, every one
# of which ThreadSanitizer instruments. Measured 2026-10-24: 0.75 s natively,
# 30 s under TSan, paid once per test because each test gets its own database.
# The TSan job's log is a column of those lines: test_alert_tenancy opens 39
# databases and spent 21 of the job's 82.8 minutes doing it.
#
# So build that database ONCE here and copy the file per test. Each test then
# sees exactly what its own first db_open() used to leave it — schema,
# migrations, a seeded sources table and nothing else, because that is all
# seed_template.c does — and its own db_open() matches the fingerprint
# core/db.c now stamps into `_registry_seed` and skips the pass in 0.07 s.
#
# A failure here is NOT fatal: without a template each test creates its own
# database exactly as before, which is slow and correct. That matters because
# the alternative — a test silently running against a database somebody else
# prepared — is the `ar` trap one section up, and the difference between the
# two is that this one is a file copy of a database the suite's own code wrote.
TEMPLATE=""
echo "--- seed template (one db_open, copied per test) ---"
# shellcheck disable=SC2046 disable=SC2086
if $CC $CFLAGS tests/unit/seed_template.c $(objs_for "") \
      -o "$SCRATCH/seed_template" $LDLIBS 2>"$SCRATCH/seed_template.cc" &&
   JO_DB="$SCRATCH/template.db" $RUNNER "$SCRATCH/seed_template"; then
  TEMPLATE="$SCRATCH/template.db"
  rm -f "$SCRATCH/seed_template"
else
  echo "--- no seed template; every test will derive its own database ---" >&2
  sed -n '1,10p' "$SCRATCH/seed_template.cc" >&2
fi

fail=0
# $JO_UNIT_MATCH limits the loop to tests whose name contains it, for
# iterating on ONE test: the whole suite is ~8 minutes (~40 under TSan) and a
# new fixture is usually wrong three times before it is right. It is a
# developer convenience and nothing reads it in CI, so `make unit` with the
# variable unset is still every test — and a run that skipped some says so on
# the last line rather than printing the same "all passed" as a full one.
selected=()
for src in tests/unit/test_*.c; do
  name=$(basename "$src" .c)
  if [ -n "${JO_UNIT_MATCH:-}" ]; then
    case "$name" in *"$JO_UNIT_MATCH"*) ;; *) continue ;; esac
  fi
  # JO_UNIT_ONLY=<regex>: run only the tests whose name matches (the suite is
  # ~8 minutes; a change to one module should not need all of it to iterate).
  if [ -n "${JO_UNIT_ONLY:-}" ] && ! [[ $name =~ $JO_UNIT_ONLY ]]; then continue; fi
  # JO_UNIT_SKIP=<regex>: the complement, so a CI job can be split in two by
  # one regex — the TSan job runs test_source_category in a job of its own,
  # because that one test is half the suite's time under the sanitiser.
  if [ -n "${JO_UNIT_SKIP:-}" ] && [[ $name =~ $JO_UNIT_SKIP ]]; then continue; fi
  selected+=("$src")
done

# LINK IN BOUNDED BATCHES, IN PARALLEL; RUN EACH BATCH ONE AT A TIME; DELETE.
#
# Each test is a final link of common.o (the whole registry) plus its own
# object. Measured on CI 2026-12-07 at 147,141 registered sources: 17 s of
# link and 0-3 s of run per test, serially, which put build-and-test over its
# 60-minute ceiling (locally the same link is 4 s, so the runner's disk and
# CPU are the difference, not the code). The links are independent of each
# other, so they run JO_UNIT_LINK_JOBS at a time (default: nproc, bounded by memory below). The tests
# are NOT parallelised: they share ports, the clock and the scratch dir, and
# the order and output stay exactly what they were.
#
# The links are BATCHED, not all done up front. Each binary is ~388 MB (the
# whole registry), and linking all ~184 before running any held ~34 GB in
# $TMPDIR at once — measured 2026-12-11, which fills WSL's 16 GB /tmp tmpfs
# and most CI runners' disks. Now at most JO_UNIT_LINK_BATCH binaries
# (default: the link parallelism) exist at a time: a batch is linked in
# parallel, then its tests run in order and each binary is deleted as soon
# as it has run. No link runs while a test runs, exactly as before, so a
# timing-sensitive test sees the same quiet machine it always did.
link_one() {                            # compile + link one test, record rc and seconds
  local src="$1" name under objs t0
  name=$(basename "$src" .c)
  # Which object does this test include? (duplicate symbols if also linked.)
  under=$(under_of "$src")
  objs=$(objs_for "$under")
  t0=$SECONDS
  # shellcheck disable=SC2086
  $CC $CFLAGS "$src" $objs -o "$SCRATCH/$name" $LDLIBS 2>"$SCRATCH/$name.cc"
  echo "$? $((SECONDS - t0)) ${under:-<none>}" > "$SCRATCH/$name.link"
}

run_one() {                             # run one linked test, then delete its binary
  local src="$1" name link_rc link_s under t_run stride rc
  name=$(basename "$src" .c)
  read -r link_rc link_s under < "$SCRATCH/$name.link"
  echo "--- $name ($OBJDIR, excludes $under) ---"
  if [ "$link_rc" != 0 ]; then
    echo "BUILD FAILED"; sed -n '1,20p' "$SCRATCH/$name.cc"; fail=1
    rm -f "$SCRATCH/$name" "$SCRATCH/$name.link" "$SCRATCH/$name.cc"
    return
  fi
  t_run=$SECONDS
  # A copy of the seeded template, or nothing — in which case the test's own
  # db_open() creates and seeds the file itself, as it always did. The -wal and
  # -shm are NOT copied: the template was closed cleanly, so its WAL is already
  # folded in, and copying a stale sidecar is how a copied SQLite database goes
  # wrong.
  # Two tests index or vote over EVERY registered source, by design, and under
  # a sanitizer that is most of the job: at 109,801 sources the thread-sanitizer
  # job was cancelled at 90 minutes inside test_source_category. In a sanitizer
  # tree they run on one registration in 8, chosen by a hash of its id, plus
  # the one source test_service_vec names (JO_TEST_REGISTRY_STRIDE / _KEEP,
  # registry.c). The plain tree keeps the whole registry, so full-size coverage
  # still runs on every PR in build-and-test. A sampled registry does not match
  # the template's seed stamp, so those runs start from an empty database.
  stride=""
  case "$OBJDIR:$name" in
    *san*:test_source_category|*san*:test_service_vec)
      stride="${JO_UNIT_SAN_STRIDE:-8}" ;;
  esac
  if [ -n "$stride" ] && [ "$stride" != 0 ]; then
    echo "    (sanitizer tree: registry sampled 1 in $stride)"
    JO_TEST_REGISTRY_KEEP="DOMAIN_WHOIS" JO_TEST_REGISTRY_STRIDE="$stride" JO_DB="$SCRATCH/$name.db" $RUNNER "$SCRATCH/$name"
  else
    [ -n "$TEMPLATE" ] && cp "$TEMPLATE" "$SCRATCH/$name.db"
    JO_DB="$SCRATCH/$name.db" $RUNNER "$SCRATCH/$name"
  fi
  rc=$?
  # Link and run are printed on one line per test, so a slower suite says
  # which half grew; the link seconds are that link's own, taken in parallel.
  echo "    (link $link_s s, run $((SECONDS - t_run)) s)"
  [ $rc -eq 0 ] || { echo "FAILED (exit $rc)"; fail=1; }
  rm -f "$SCRATCH/$name" "$SCRATCH/$name.db"* "$SCRATCH/$name.link" "$SCRATCH/$name.cc"   # the -wal/-shm sidecars too
}

# Memory bounds the default as well as cores (2027-01-01): with 302,021 sources
# every test links the whole registry, and four links at once were killed by
# the kernel on a 4-core, 16 GB machine ("ld terminated with signal 9") while
# two at once pass. So the default is nproc, but at most one link per 6 GB of
# MemTotal; JO_UNIT_LINK_JOBS still overrides it.
default_link_jobs() {
  local n mem_kb cap
  n="$(nproc 2>/dev/null || echo 2)"
  mem_kb="$(awk '/^MemTotal:/ {print $2}' /proc/meminfo 2>/dev/null)"
  if [ -n "$mem_kb" ]; then
    cap=$(( mem_kb / (6 * 1024 * 1024) ))
    [ "$cap" -lt 1 ] && cap=1
    [ "$n" -gt "$cap" ] && n="$cap"
  fi
  echo "$n"
}
link_jobs="${JO_UNIT_LINK_JOBS:-$(default_link_jobs)}"
link_batch="${JO_UNIT_LINK_BATCH:-$link_jobs}"
[ "$link_batch" -ge 1 ] 2>/dev/null || link_batch=1
link_total=0
nsel=${#selected[@]}
for ((b = 0; b < nsel; b += link_batch)); do
  batch=("${selected[@]:b:link_batch}")
  t_links=$SECONDS
  for src in "${batch[@]}"; do
    while [ "$(jobs -rp | wc -l)" -ge "$link_jobs" ]; do wait -n; done
    link_one "$src" &
  done
  wait
  link_total=$((link_total + SECONDS - t_links))
  for src in "${batch[@]}"; do run_one "$src"; done
done
echo "--- linked $nsel tests in $link_total s, $link_jobs at a time, $link_batch per batch ---"

# tools/cleanup_stale_uids.py deletes rows from a live database. Its self-test
# builds a scratch DB from core/schema.sql and pins that only rows whose
# replacement is proven go, and nothing else does.
echo "--- cleanup_stale_uids self-test ---"
python3 tools/cleanup_stale_uids.py --self-test || { echo "FAILED"; fail=1; }

# tools/measure_thresholds.py is the harness for open item E1 — the eleven
# embedding thresholds that have never been measured on the production model.
# It needs a real embedding server to measure anything and refuses a stub for
# that, so what runs here is its own self-test: a stub server in-process, which
# tests THE TOOL. It pins the one thing that would silently invert a reading —
# that an L2 distance is swept the other way round from a cosine — and that it
# reads all eleven keys out of core/thresholds.c rather than keeping a copy.
echo "--- measure_thresholds self-test ---"
python3 tools/measure_thresholds.py --self-test || { echo "FAILED"; fail=1; }

# tools/audit_registry_emit.py decides the verdict every registry sweep is read
# by, and its COLLISION arithmetic was wrong for as long as it has had a
# database reading: `emitted` counts engine notices and the database read
# excludes them, so a row that DISCLOSED something was reported as having lost
# records, by exactly the notice count. Measured 2026-11-12. Nothing could have
# caught it, because the wrong answer looks exactly like the right one unless
# you check the arithmetic — so the arithmetic is checked here, on four
# fixtures, two of them real readings confirmed to come back COLLISION against
# the old line. No binary and no network.
echo "--- audit_registry_emit self-test ---"
python3 tools/audit_registry_emit.py --self-test || { echo "FAILED"; fail=1; }

# tools/audit_distinctness.py answers the question the COLLISION verdict only
# RAISES: is a row's declared id_keys the record's identity, and does it beat
# the content hash it replaces. Both halves matter and the second is the one
# that gets skipped — a row with no id_keys already reaches the ceiling through
# the content-hash fallback, so declaring a "real" id can make it WORSE, which
# CLAUDE.md records for four Socrata rows measured, applied and reverted. Its
# arithmetic has the same property as audit_registry_emit's: the wrong answer
# looks exactly like the right one unless it is checked. Its fixtures need
# no binary and no network (the count grows, so it is not written here — a
# number in a comment went stale within a day); the first three were confirmed to FAIL when the piece
# they cover is broken (the hp_flat_get resolver, `,` composing like `+`, and
# the ceiling read as the record count), and that exercise found a real defect
# — a key resolving on no record at all had read as KEY_IS_IDENTITY.
echo "--- audit_distinctness self-test ---"
python3 tools/audit_distinctness.py --self-test || { echo "FAILED"; fail=1; }

# socrata_id_churn: whether a Socrata `:id` survives the publisher's refresh.
# The comparison itself needs two readings a day apart; what is pinned here is
# its judgement — that only a row whose CONTENT survived can say anything, and
# that system fields never enter the content hash.
echo "--- socrata_id_churn self-test ---"
python3 tools/socrata_id_churn.py --self-test || { echo "FAILED"; fail=1; }
# Rule 4d for SCHEDULED rows: the grouping of rows into filter families and the
# three-request verdict (real / sibling / impossible value).
python3 tools/audit_scheduled_filter.py --self-test || { echo "FAILED"; fail=1; }
# diff_pivot_labels: the before/after check every entity-type name or label
# change goes through (docs/rules/entity-types.md) — NEW never fails,
# CHANGED/REMOVED fail unless allowed, and a reordered list is no change.
echo "--- diff_pivot_labels self-test ---"
python3 tools/diff_pivot_labels.py --self-test || { echo "FAILED"; fail=1; }

if [ -n "${JO_UNIT_MATCH:-}" ]; then
  # Never let a filtered run be mistaken for a full one: a green partial run
  # printing the same last line as a green suite is the shape this tree keeps
  # correcting — a tool reporting on a set it never opened.
  echo "PARTIAL RUN: only tests matching '$JO_UNIT_MATCH' were built and run."
fi
exit $fail
