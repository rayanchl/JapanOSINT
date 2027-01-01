#include "source.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Sources self-register via REGISTER_SOURCE constructors at load time.
 * Headroom well above the current source count so late-loading collectors
 * (alphabetically last, e.g. world_reg_*) can't be silently dropped past the
 * cap — that failure mode cost us the 8 regional registries once already.
 *
 * Do NOT read a source count out of this comment; it was stale by 5x within
 * two months of being written ("~551" when the real figure was 2,563), and
 * that stale number is one of six contradictory counts that ended up
 * enshrined across the tree. The authority is the binary:
 *
 *     ./bin/japanosint --list-sources | wc -l
 *
 * The cap has already been hit once in earnest: adding 1,747 verified sources
 * to 2,563 existing ones needs 4,310, and at 4,096 the constructor for every
 * source past the cap logged OVERFLOW and was dropped. Sized here for room to
 * roughly triple again. The array is `const source_def *`, so the cost is one
 * pointer per slot — 128 KB at 16384 on LP64, paid once in .bss.
 *
 * 2026-08-09: doubled 16384 -> 32768 (256 KB in .bss) ahead of the second bulk
 * verified-source batch. Raising the cap is deliberately cheap and is done
 * BEFORE the sources land, because the failure mode when it is not is silent
 * in the only place that matters: the build succeeds, the fleet looks healthy,
 * and the sources past the cap simply do not exist at runtime.
 *
 * 2026-10-18: hit in exactly that way. Batch 45's French beat took the tree to
 * 43,453 and the build was clean, lint was clean, and 2,392 of its 11,021 rows
 * were OVERFLOW-dropped — found only because the beat's own registration count
 * (8,629) was compared against its table (11,021) before the emit audit was
 * believed. 32768 -> 131072 (1 MB in .bss): room to triple again, and raised
 * BEFORE the next batch rather than after it.
 * 2026-12-06: 131072 -> 524288 (4 MB in .bss) before batch 74's Socrata
 * tranche, which would have taken 114,560 toward the old cap's last margin. */
#define MAX_SOURCES 524288
static const source_def *g_srcs[MAX_SOURCES];
static int g_n = 0;

/* Duplicate ids are a SILENT failure without this check: registry_get()
 * returns the first match, so the second definition is shadowed — it is
 * scheduled (scheduler_loop walks the array, not the lookup) but can never be
 * dispatched, --run'd, or resolved by the OSINT router, and both write to the
 * same source_id rows. With sources authored in parallel across many files
 * that collision is a matter of time, and "my collector is registered and
 * still does nothing" is a miserable thing to debug. Fail loud at startup.
 *
 * THE CHECK USED TO BE THE BOOT COST. It was a linear scan inside
 * registry_add(), i.e. O(n^2) across the constructors: at 18,643 sources that
 * is ~174 M strcmp() calls before main() runs. registry_get() was the same
 * linear scan, and db_seed_sources() calls it (through src_meta_get) once per
 * source, so every boot — `--list-sources` included — paid for it twice.
 *
 * Now registry_add() only appends, and an open-addressing hash of indices is
 * built ONCE, after the constructors: by registry_freeze() from main(), or
 * lazily by the first lookup. Building it is where duplicates are detected and
 * reported, with the same message as before (Makefile's registry-floor and
 * tests/contract/accept_new_sources.sh grep for "DUPLICATE id"), and the FIRST
 * definition keeps the slot so registry_get() answers exactly what it did.
 *
 * Immutability: every registry_add() caller is an __attribute__((constructor))
 * (REGISTER_SOURCE, and hp_register() via HP_REGISTER_TABLE), so the array is
 * complete before main() and never changes after. A late registry_add() is
 * still handled — it is inserted into the built index — but it is not
 * thread-safe and nothing in the tree does it. */
/* THE OTHER WAY A REGISTERED SOURCE DOES NOTHING, and it is the same misery
 * the duplicate check above exists for: the row is unique, it registers, it
 * appears in /api/status — and neither of the two things that can RUN a source
 * will ever pick it.
 *
 * The scheduler takes `update_interval_sec > 0`. The OSINT dispatcher takes
 * `is_entity_pivot()` (core/osint_dispatch.c), which is
 * `collector == "osint" && update_interval_sec == 0`. A row with an interval of
 * 0 and any OTHER collector label satisfies neither, so it is dead — and
 * `collector` is a field nobody connects to dispatch, which is what makes this
 * invisible. Found 2026-10-12 across 16 live sources, every one an entity pivot
 * by design and saying so in its own file: the nine openFDA identifier pivots
 * (whose header documents them being converted from scheduled feeds to lookups
 * — the conversion kept the `us_health` label and so never took effect), CVE
 * Program record lookup, MITRE CWE lookup, two elevation lookups, NASA POWER,
 * Diavgeia by issuing body, and MLIT Kawabou observatory detail.
 *
 * The internal lanes (pods and probes) are exempt by their declared
 * `kind` (source.h source_def_kind), not by the spelling of their collector:
 * the '_' prefix is a label, and index_build() below reports any source whose
 * spelling and kind disagree as KIND-MISMATCH. PORT_SCANNER is a PROBE: it
 * opens raw sockets, so keeping it out of the LLM's schema enum is a security
 * decision, not an oversight. */
/* The complement of registry_is_entity_pivot() under ONE definition: a row
 * with no interval that is not an internal lane and that no entity can reach
 * — for an hpengine row, a URL/body without an entity token (house rule 3's
 * static-URL-no-interval row). The collector NAME is no longer part of either
 * rule: hpengine rows take their table's name as collector (2026-10-12), so
 * `collector != "osint"` would call 1,864 live pivots dead. */
static int source_never_runs(const source_def *d) {
  if (!d || d->update_interval_sec > 0) return 0;
  if (source_def_is_internal(d)) return 0;
  if (!d->collector || !d->collector[0]) return 1;
  return !registry_is_entity_pivot(d);
}

static int g_dupes;
static int g_dead;
static int g_kindmm;
static int     *g_slot;          /* index+1 into g_srcs, 0 = empty          */
static unsigned g_mask;          /* capacity-1 (capacity is a power of two) */
static int      g_built;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static uint64_t id_hash(const char *s) {          /* FNV-1a 64 */
  uint64_t h = 1469598103934665603ULL;
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
  return h;
}

/* Insert g_srcs[i]; report and skip when its id is already present. */
static void index_insert(int i) {
  const source_def *d = g_srcs[i];
  if (!d || !d->id || !g_slot) return;
  for (unsigned p = (unsigned)id_hash(d->id) & g_mask;; p = (p + 1) & g_mask) {
    int k = g_slot[p];
    if (!k) { g_slot[p] = i + 1; return; }
    if (strcmp(g_srcs[k - 1]->id, d->id) == 0) {
      fprintf(stderr, "[registry] DUPLICATE id '%s' (collector '%s' vs '%s')"
                      " — second definition is unreachable\n",
              d->id, g_srcs[k - 1]->collector ? g_srcs[k - 1]->collector : "?",
              d->collector ? d->collector : "?");
      g_dupes++;
      return;
    }
  }
}

static void index_build(void) {
  /* Sized for MAX_SOURCES, not for g_n, so a late registry_add() can never
   * push the load factor past 1/2 and no rehash path is needed. 256 KB. */
  unsigned cap = 1;
  while (cap < 2u * (unsigned)MAX_SOURCES) cap <<= 1;
  g_slot = calloc(cap, sizeof *g_slot);
  if (!g_slot) {
    fprintf(stderr, "[registry] out of memory for the id index; lookups fall "
                    "back to a linear scan\n");
    return;
  }
  g_mask = cap - 1;
  for (int i = 0; i < g_n; i++) index_insert(i);
  for (int i = 0; i < g_n; i++) {
    if (!source_never_runs(g_srcs[i])) continue;
    fprintf(stderr, "[registry] NEVER-RUNS id '%s' (collector '%s',"
                    " interval 0) — the scheduler skips it and"
                    " is_entity_pivot() rejects it\n",
            g_srcs[i]->id ? g_srcs[i]->id : "?",
            g_srcs[i]->collector ? g_srcs[i]->collector : "");
    g_dead++;
  }
  /* The collector's '_' spelling is a LABEL; the kind is the declaration. The
   * two must agree, so the spelling cannot drift back into carrying
   * behaviour unseen. This is the one place the prefix is read. */
  for (int i = 0; i < g_n; i++) {
    const source_def *d = g_srcs[i];
    if (!d) continue;
    int under = d->collector && d->collector[0] == '_';
    int internal = d->kind == SOURCE_KIND_POD || d->kind == SOURCE_KIND_PROBE;
    if (under == internal) continue;
    fprintf(stderr, "[registry] KIND-MISMATCH id '%s' (collector '%s', kind %s)"
                    " — a '_' collector must declare kind POD or PROBE, and a"
                    " POD or PROBE must use a '_' collector\n",
            d->id ? d->id : "?", d->collector ? d->collector : "",
            source_def_kind_name(d->kind));
    g_kindmm++;
  }
  g_built = 1;
}

static int g_stride, g_skipped;   /* defined with registry_add() below */
static void registry_freeze_once(void) {
  index_build();
  if (g_skipped)
    fprintf(stderr, "[registry] TEST SAMPLE: JO_TEST_REGISTRY_STRIDE=%d kept %d "
                    "source(s) and left %d out — not a production registry\n",
            g_stride, g_n, g_skipped);
}
void registry_freeze(void) { pthread_once(&g_once, registry_freeze_once); }

/* JO_TEST_REGISTRY_STRIDE=N keeps every Nth registration (and every `_` pod),
 * for the two unit tests whose cost is O(registry) under a sanitizer. It is a
 * TEST knob: a binary run with it collects from a fraction of the sources, so
 * registry_freeze() says so on stderr. Read here, in the registration path,
 * so every consumer sees one consistent smaller registry. */
static int g_stride = -1, g_offered, g_skipped;
static int registry_sampled_out(const source_def *def) {
  if (g_stride < 0) {
    const char *e = getenv("JO_TEST_REGISTRY_STRIDE");
    long v = e && *e ? strtol(e, NULL, 10) : 0;
    g_stride = v > 1 && v <= 1000 ? (int)v : 0;
  }
  if (!g_stride) return 0;
  g_offered++;
  if (source_def_is_internal(def)) return 0;   /* kind POD or PROBE, never the spelling */
  const char *id = def->id ? def->id : "";
  /* By a hash of the id, never by registration order: link order differs
   * between machines, and a test that names a source must find it everywhere. */
  unsigned h = 2166136261u;
  for (const unsigned char *c = (const unsigned char *)id; *c; c++) h = (h ^ *c) * 16777619u;
  if (h % (unsigned)g_stride == 0) return 0;
  /* JO_TEST_REGISTRY_KEEP=id,id — sources a sampled test names outright. */
  const char *keep = getenv("JO_TEST_REGISTRY_KEEP");
  size_t n = strlen(id);
  for (const char *q = keep; q && *q && n; ) {
    const char *e = strchr(q, ',');
    size_t len = e ? (size_t)(e - q) : strlen(q);
    if (len == n && !memcmp(q, id, n)) return 0;
    q = e ? e + 1 : NULL;
  }
  g_skipped++;
  return 1;
}

void registry_add(const source_def *def) {
  if (!def) return;
  if (registry_sampled_out(def)) return;
  if (def->id && strlen(def->id) >= JO_SOURCE_ID_MAX) {
    fprintf(stderr, "[registry] OVERFLOW: dropped '%s' (id longer than %d)\n",
            def->id, JO_SOURCE_ID_MAX - 1);
    return;
  }
  if (g_n < MAX_SOURCES) {
    g_srcs[g_n++] = def;
    if (g_built) index_insert(g_n - 1);
  }
  /* Loud on overflow so this never silently truncates again. */
  else fprintf(stderr, "[registry] OVERFLOW: dropped '%s' (cap %d)\n",
               def->id ? def->id : "?", MAX_SOURCES);
}

int registry_duplicate_count(void) { registry_freeze(); return g_dupes; }
int registry_never_runs_count(void) { registry_freeze(); return g_dead; }
int registry_kind_mismatch_count(void) { registry_freeze(); return g_kindmm; }
int registry_count(void) { return g_n; }
const source_def **registry_all(void) { return g_srcs; }

int registry_index(const char *id) {
  if (!id) return -1;
  registry_freeze();
  if (!g_slot) {                                   /* OOM fallback */
    for (int i = 0; i < g_n; i++)
      if (g_srcs[i]->id && strcmp(g_srcs[i]->id, id) == 0) return i;
    return -1;
  }
  for (unsigned p = (unsigned)id_hash(id) & g_mask;; p = (p + 1) & g_mask) {
    int k = g_slot[p];
    if (!k) return -1;
    if (strcmp(g_srcs[k - 1]->id, id) == 0) return k - 1;
  }
}

const source_def *registry_get(const char *id) {
  int i = registry_index(id);
  return i >= 0 ? g_srcs[i] : NULL;
}

#include "lib/hpengine.h"
int source_def_is_internal(const source_def *d) {
  return d && (d->kind == SOURCE_KIND_POD || d->kind == SOURCE_KIND_PROBE);
}

const char *source_def_kind_name(source_def_kind k) {
  switch (k) {
    case SOURCE_KIND_FEED:  return "feed";
    case SOURCE_KIND_PIVOT: return "pivot";
    case SOURCE_KIND_POD:   return "pod";
    case SOURCE_KIND_PROBE: return "probe";
  }
  return "feed";
}

source_def_kind source_def_kind_of(const source_def *d) {
  if (!d) return SOURCE_KIND_FEED;
  if (d->kind != SOURCE_KIND_FEED) return d->kind;
  return registry_is_entity_pivot(d) ? SOURCE_KIND_PIVOT : SOURCE_KIND_FEED;
}

int registry_is_entity_pivot(const source_def *d) {
  if (!d || d->update_interval_sec != 0) return 0;
  if (source_def_is_internal(d)) return 0;
  if (!d->collector) return 0;
  if (d->engine && !strcmp(d->engine, "hpengine"))
    return hp_source_uses_entity(d->id);
  return 1;
}

int registry_is_sampled(void) { return g_skipped > 0; }
