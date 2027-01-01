/* native/source.h — the ONE data-acquisition ABI.
 *
 * Every data source is one .c file defining a `source_def`; a `collector` is
 * a .c module grouping sources. A JapanOSINT feed and an OSINTsaas service
 * are the SAME type — they differ only by `kind` and what run() does. All
 * emit the standard intel envelope into the single `intel_sink` chokepoint
 * (core/intel.c → upsert + FTS/MeCab + entity/alert hooks), exactly mirroring
 * intelStore.upsertItems semantics so the unification is real. */
#ifndef JO_SOURCE_H
#define JO_SOURCE_H

/* The longest source id any buffer has to hold, NUL included. Buffers of 64 and
 * 80 bytes cut the ids batch 95 introduced (up to 96 characters): a cut id either
 * resolved to nothing or to the sibling whose whole id was the prefix, and a run
 * guard keyed on it was never released (2026-12-31). registry_add() refuses an id
 * that does not fit. */
#define JO_SOURCE_ID_MAX 256

#include "core/db.h"
#include "core/httpclient.h"
#include "core/llm.h"

typedef struct intel_item {
  const char *uid;            /* NULL → sink derives "<source_id>|<key/hash>" */
  const char *remote_key;     /* natural id (earthquake_id, station_uid, …)  */
  const char *title, *body, *summary, *link, *author, *lang;
  const char *published_at;   /* ISO-8601 or NULL */
  int    has_geo; double lat, lon;
  const char *geometry_geojson;
  const char *record_type;
  const char *sub_source_id;
  const char *properties_json;/* "{}" if NULL */
  const char *tags_json;      /* "[]" if NULL */
} intel_item;

/* ── HOUSE RULE: EXHAUSTIVE USE (docs/SOURCE_EXHAUSTIVENESS.md) ────────────
 * A source that is called must be used exhaustively. If run() spends a request,
 * it emits EVERY record the response contained, with EVERY field of each record
 * in `properties`, follows pagination to the end, and follows the detail
 * endpoint behind each list hit. No implicit "first N", no hand-picked three
 * fields, no page-1-only read of a paged API.
 *
 * This is the twin of the no-fabrication rule: fabricating invents facts that
 * were never fetched, discarding throws away facts that were. Both misrepresent
 * what is known, and discarding is the more dangerous of the two because it
 * looks like a clean result.
 *
 * If something genuinely cannot be taken (a bulk file too large to hold, an
 * upstream hard cap), the shortfall is reported IN THE DATA — records_used vs
 * records_available — not left to a log line. `make audit-sources` scans for
 * the usual discard patterns. */

typedef struct intel_sink {
  void *ctx;
  /* returns 1 if a NEW row, 0 if updated, <0 on error.
   * (This was aspirational until the alert engine landed: the upsert's
   * sqlite3_changes() is 1 for an insert AND an update, so emit() always
   * returned 1. core/intel.c now probes for the uid first, so the
   * distinction is real — alert rules fire on new intel, not on every
   * scheduled re-fetch of an unchanged row.) */
  int (*emit)(struct intel_sink *, const intel_item *);
} intel_sink;

/* UNIFIED ABI: a source is a source. There is NO code distinction between a
 * JapanOSINT collector and an OSINTsaas service — no source_kind, no tag.
 * Every registered source is schedulable (when update_interval_sec>0) AND
 * dispatchable by the OSINT LLM search (any source, pivoted on an entity).
 * Polymorphism is purely via ctx->entity (set on an OSINT pivot, NULL on a
 * scheduled feed run). */

typedef struct source_ctx {
  const char  *source_id;
  const char  *config_json;
  const char  *entity;        /* OSINT-search pivot value; NULL on a scheduled
                               * feed run. Any source may read it. */
  const char  *entity_type;
  http_client *http;
  llm_client  *llm;
  db_handle   *db;
  const char  *tenant_id;
  volatile int *cancel;
  void (*progress)(const char *json);
  /* ── WHERE THE LAST RUN STOPPED, so a collection larger than one run's page
   * budget is read over a CYCLE instead of re-reading its first pages forever.
   *
   * Measured 2026-10-12 (docs/measured-page-ceilings-2026-10-12.tsv): 89
   * scheduled rows declare an upstream total needing more than 200 pages — up
   * to 55,971 pages for one 5.6-million-item STAC catalogue, 1.93 billion
   * records between them — and 534 more page past their ceiling with no total
   * published at all. Raising a page ceiling does not serve those: 55,971
   * requests a run against one host is not exhaustiveness. Reading the next
   * slice each run is, and it is what collectors/sources/wayback_jp.c already
   * does by hand (mhlw's index, 2,064 pages, over ~207 daily runs).
   *
   * `resume_in` is the token this source stored on its previous run, or NULL;
   * `resume_out` stores one for the next (NULL clears it, which is how a
   * collector says the cycle completed and the next run starts over). The
   * token is OPAQUE to the caller — a page number, a cursor, a next-page URL —
   * and a collector must treat a token it does not recognise as absent.
   *
   * WHY THIS IS ON THE CONTEXT and not in the engine: lib/ holds no database
   * code (hptest links lib/hpengine.c with no sqlite3 at all), and putting
   * persistence behind the ABI keeps that true while making the mechanism
   * available to every collector rather than to one engine.
   *
   * Both are NULL on an ENTITY PIVOT, deliberately: "what do we have on X"
   * must answer from the start of X's result set, not from page 37 of the last
   * entity someone asked about. core/scheduler.c sets them, core/osint_dispatch.c
   * does not. Appended last so every existing initializer keeps compiling. */
  const char  *resume_in;
  /* `struct source_ctx` spelled out: the typedef is not complete yet inside
   * its own definition, and `source_ctx` here compiles as an unknown type. */
  void (*resume_out)(const struct source_ctx *ctx, const char *token);
  /* A SNAPSHOT row (hpengine's `snapshot`) finished reading a whole edition:
   * delete this source's records not seen since `cycle_start` (epoch seconds),
   * so the previous edition is replaced rather than kept beside the new one.
   * The scheduler carries the deletion out AFTER run() returns and the run's
   * batched writes are flushed (since 2026-12-11; before, it ran inside run()
   * and deleted-then-reinserted this run's own records), and skips it when
   * any record failed to store. Returns 0 when accepted, -1 when refused.
   * NULL on an entity pivot and outside the scheduler, exactly like
   * resume_out; core/supersede.c implements the deletion.
   * Appended last so every existing initializer keeps compiling. */
  long long (*supersede)(const struct source_ctx *ctx, long long cycle_start);
} source_ctx;

/* WHAT A SOURCE IS, declared instead of encoded in a string prefix.
 *
 * A leading '_' in `collector` used to be the only thing that said "this is a
 * pipeline pod": it picked the scheduler's maintenance lane, exempted the row
 * from the cadence policy, hid it from the LLM's routing menu, exempted it
 * from the NEVER-RUNS check and the pivot rule, made the API run routes refuse
 * it, and made the tools report POD. Behaviour hung off a spelling, and the
 * cadence policy once forgot the spelling and retimed every pod to six hours.
 * `kind` is now the declaration; the collector string is a label and a
 * grouping key and carries no behaviour. Read it ONLY through
 * source_def_kind_of() (registry.c).
 *
 *   FEED   (0, the default) scheduled collection: interval > 0
 *   PIVOT  an on-demand entity lookup: interval 0 and an entity token
 *   POD    internal pipeline/maintenance/enrichment/test work: the
 *          maintenance lane, exempt from the cadence policy, never offered to
 *          the LLM, never a data source
 *   PROBE  an on-demand operator tool that touches the network in ways a
 *          request path must not reach (PORT_SCANNER's raw sockets). Distinct
 *          from POD because it has no schedule and no lane at all — it is not
 *          pipeline work — but it shares every POD exemption.
 *
 * The enum is named source_def_kind because core/source_card.h already owns
 * `source_kind` (the index's pivot/scheduled/pod/manual vocabulary, which is
 * DERIVED from this and from the interval). */
typedef enum {
  SOURCE_KIND_FEED = 0,
  SOURCE_KIND_PIVOT,
  SOURCE_KIND_POD,
  SOURCE_KIND_PROBE
} source_def_kind;

typedef struct source_def {
  const char *id;
  const char *collector;
  const char *name;
  const char *name_ja;
  int  update_interval_sec;   /* >0 scheduled; 0 = on-demand (OSINT/explicit) */
  int  (*run)(const source_ctx *, intel_sink *);
  /* Self-describing metadata — THE place a source describes itself.
   *
   * These fields are the whole of `src_meta` (core/source_registry.h), so a
   * source needs nothing outside its own .c file to appear in /api/status,
   * /api/intel/sources and — when it declares a `layer` — /api/layers.
   * core/source_registry.gen.c is only an OVERLAY of Node-era prose (rich JA
   * names, long descriptions) laid on top per field by
   * core/source_registry_dyn.c; NEW SOURCES MUST NOT BE ADDED TO IT.
   *
   * All fields optional (designated initializers leave them NULL/0). `layer`
   * MUST stay NULL for entity-pivot services so they never appear in
   * /api/layers. Emit nothing rather than a plausible default: a NULL url or
   * description is serialized as JSON null, which a client can tell apart from
   * a guess. */
  /* Category. NULL still degrades to "investigation" when synthesized, but
   * that fallback is a safety net for new code, not a resting state: every
   * source in the tree carries an explicit category, because an unset one
   * silently mislabels the source as an investigation service in
   * /api/intel/sources, /api/layers, the web dashboard and the iOS category
   * filter. Internal pipeline pods use "maintenance" (collector "_maint"),
   * "enrichment" ("_enrich") and "test" ("_test") so they stop masquerading
   * as data sources. */
  const char *category;
  const char *type;           /* api|dataset|scraped|web_request; NULL→"api" */
  const char *url;            /* canonical/base or internal:// sentinel      */
  const char *description;
  const char *license;
  const char *layer;          /* map layer id; NULL for services             */
  int  free_tier;             /* 1 = free; 0 (default) = paid                */
  /* Which machinery runs this row — "hpengine" (lib/hpengine.c, set by
   * hp_register), "vjson" / "vrss" / "vgeo" / "vcsv" (the generated feed
   * macros in _verified_macros.inc), "socrata", "rss", or NULL for a
   * hand-written run(), which the API serialises as "native". It exists so a
   * client can show HOW a source is fetched and parsed without guessing from
   * the run pointer; nothing dispatches on it. */
  const char *engine;
  /* 1 = the scheduler re-measures this row's cadence from the age of the
   * newest item it stored (core/scheduler.c sched_freshness_measure) and uses
   * that in place of update_interval_sec; 0 = the declared interval is the
   * cadence. Set from hp_source.adaptive_interval by hp_register; a
   * hand-written source may set it too. */
  int  adaptive_interval;
  /* See source_def_kind. Left at the default (FEED), the accessor derives
   * PIVOT or FEED from the interval and entity rule; a POD or PROBE must be
   * declared. A '_' collector with a kind that is not POD/PROBE (and the
   * reverse) is a registry KIND-MISMATCH, which `make registry-floor` fails. */
  source_def_kind kind;
  /* WHAT AN ENTITY PIVOT ACCEPTS, declared: a comma-separated list of the
   * entity-type names core/source_card.h defines ("person", "company",
   * "domain_ip", "email", "phone", "vessel", "aircraft", "place", "document",
   * "text"). For a source whose URL the card cannot read — a hand-written
   * run(), a platform family (core/source_family.h) — this is the only way to
   * say it, and an unlabelled pivot is one the router cannot keep away from
   * an entity it cannot answer for. An hpengine row's label is DERIVED from
   * its declaration and this field adds to it. An unknown name is reported at
   * card build and ignored. NULL = say nothing. Appended last so every
   * existing initializer keeps compiling. */
  const char *accepts;
} source_def;

/* The `category` vocabulary — ONE list, for both registries.
 *
 * The two registries had grown two disjoint vocabularies: 28 values appeared
 * only in source_registry.gen.c rows, 19 only in inline `.category=`
 * literals, overlapping in just 16 — so /api/status already emitted the union
 * of 31 while neither half could be used as a reference. Reconciled by taking
 * THE UNION as canonical rather than by collapsing synonyms: `category` is a
 * free-form string in every client (ios/JapanOsintApp/Models.swift decodes it
 * as `String?` and falls back to "Other"), the values are user-visible group
 * headings, and merging e.g. news/media into intelligence would silently
 * re-bucket live sources for no gain. Nothing is renamed; the list is written
 * down so the next author picks from it instead of inventing a 32nd.
 *
 *   agriculture  breach       classifieds  commercial   crime
 *   culture      cyber        defense      economy      environment
 *   food         geospatial   government   health       industry
 *   infrastructure  intelligence  investigation  marketplace  media
 *   news         ocean        safety       satellite    seismic
 *   social       statistics   telecom      tourism      transport
 *   wildlife
 *
 * (`breach` is also synthesized for the breach_meta catalog rows that
 * /api/status and /api/intel/sources append for operators.) */

/* registry.c */
void               registry_add(const source_def *def);
int                registry_count(void);
/* >0 means some source id is defined twice and the second copy is
 * unreachable via registry_get/--run/the OSINT dispatcher. */
int                registry_duplicate_count(void);
/* >0 means some source can never execute: interval 0 (so the scheduler skips
 * it) under a collector that is neither "osint" nor an internal "_" lane (so
 * core/osint_dispatch.c's is_entity_pivot() rejects it too). House rule 3. */
int                registry_never_runs_count(void);
const source_def **registry_all(void);
const source_def  *registry_get(const char *id);
/* 1 when a test knob (JO_TEST_REGISTRY_STRIDE) left sources out of this
 * process's registry, so "not registered" does not mean "retired". */
int                registry_is_sampled(void);
/* THE one definition of "entity pivot" — the set the OSINT dispatcher offers
 * the analysis LLM and service_vec indexes. House rule 3's distinction: a row
 * is a pivot because it takes an entity, and scheduled because it declares an
 * interval. So: update_interval_sec == 0, not an internal pod (collector
 * starting with '_'), and — for an hpengine row — a URL or POST body that
 * carries an entity token (a fixed-endpoint row with interval 0 is rule 3's
 * unreachable row, not a pivot). It used to be `collector == "osint" &&
 * interval == 0` in two places; that stopped describing the registry when
 * hpengine rows took their table's name as collector, and it had always left
 * out the 15 interval-0 {q} rows that named another collector. */
int                registry_is_entity_pivot(const source_def *d);
/* THE one accessor for what a source is. The declared kind when it is not the
 * default; otherwise PIVOT when registry_is_entity_pivot(), else FEED. Every
 * behavioural decision that used to test collector[0] == '_' reads this. */
source_def_kind    source_def_kind_of(const source_def *d);
/* POD or PROBE: internal, not a data source. */
int                source_def_is_internal(const source_def *d);
const char        *source_def_kind_name(source_def_kind k);
/* >0 means a source's `collector` spelling ('_' prefix) and its declared kind
 * disagree. Reported as "[registry] KIND-MISMATCH id '…'"; registry-floor
 * fails on it. */
int                registry_kind_mismatch_count(void);
/* Index of `id` in registry_all(), or -1. O(1): a hash built once after the
 * constructors (registry.c). */
int                registry_index(const char *id);
/* Build the id index and report DUPLICATE ids now rather than at the first
 * lookup. Idempotent and thread-safe; main() calls it first thing. */
void               registry_freeze(void);

/* ── credentials a collector reads (2026-11-16) ──────────────────────────
 * jo_getenv(name) is getenv(name) — same "" for set-but-empty, same NULL for
 * unset — except that a thread-local RESOLVER installed for the run in
 * progress is asked first. core/osint_dispatch.c installs one for a pivot
 * dispatched for a workspace, so a hand-written collector's credential read
 * resolves to THAT WORKSPACE's saved key (core/keysapi.c), the way an hp row's
 * key_env already does (hp_run_key_set). Only names a workspace can save —
 * the known-credential list — ever resolve; every other name, configuration
 * included, falls through to the environment. Collectors read credentials
 * through this (or jo_env, which calls it), never through getenv directly,
 * or a workspace's key silently does not reach them. lib/joenv.c. */
const char        *jo_getenv(const char *name);
typedef const char *(*jo_env_resolver_fn)(void *ctx, const char *name);
/* Installs (fn non-NULL) or clears the calling thread's resolver. */
void               jo_env_resolver_set(jo_env_resolver_fn fn, void *ctx);
/* This thread's resolver, for a collector that hands work to its own worker
 * threads and must carry the run's credential view with it. */
void               jo_env_resolver_get(jo_env_resolver_fn *fn, void **ctx);

#define REGISTER_SOURCE(defsym) \
  __attribute__((constructor)) static void reg_##defsym(void) { \
    registry_add(&defsym); }

#endif
