#include "source_aggs.h"
#include "cadence.h"
#include "../lib/jocore.h"
#include "source_interval.h"
#include "scheduler.h"
#include "statusapi.h"
#include "collectortab.h"
#include "intelapi.h"           /* intelapi_is_intel_id — INTEL_SOURCE_IDS */
#include "source_registry.h"
#include "source_trust.h"
#include "breach_meta.h"
#include "credtab.h"
#include "ratelimit.h"          /* counters: ratelimit_denials */
#include "respcache.h"          /* counters: respcache_stats */
#include "../lib/vecindex.h"  /* vectorIndexes: every registered vector index's coverage */
#include "httpclient.h"       /* the probe fetch — hostgated, protocol-pinned */
#include "../source.h"        /* registry_get — the probe URL comes from the registry */
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <sys/time.h>
#include <pthread.h>
#include "../lib/jocore.h"   /* jo_iso_now */
#include "../lib/joclock.h"
#include "fts_schema.h"       /* fts_index_status_json */

static const char *ctext(sqlite3_stmt *s, int i) {
  return sqlite3_column_type(s, i) == SQLITE_NULL
           ? NULL : (const char *)sqlite3_column_text(s, i);
}
static void add_str_or_null(cJSON *o, const char *k, const char *v) {
  cJSON_AddItemToObject(o, k, v ? cJSON_CreateString(v) : cJSON_CreateNull());
}
static void add_num_or_null(cJSON *o, const char *k, sqlite3_stmt *s, int i) {
  cJSON_AddItemToObject(o, k, sqlite3_column_type(s, i) == SQLITE_NULL
    ? cJSON_CreateNull() : cJSON_CreateNumber(sqlite3_column_double(s, i)));
}
/* The Node entrypoint runs applyOverlayToEnv() (apiKeysStore.js) BEFORE the
 * routes load: every non-empty string in data/api-keys.json (the iOS
 * API-keys tab store) is written into process.env, overriding .env/ambient.
 * getCredentialStatus then reads process.env. To match byte-for-byte we
 * resolve the same way: overlay non-empty string wins, else getenv. */
#include "reporoot.h"
/* Loaded exactly once, through pthread_once. The fleet build runs on worker
 * threads now (httpd.c fleet_thread), and the old `if (done) return; done = 1;
 * ...parse...; g_overlay = j;` let a second worker see done==1 while the first
 * was still parsing, read g_overlay as NULL, answer every credential question
 * from getenv alone — and that wrong snapshot was then cached for every client
 * by the fleet response cache. pthread_once makes every caller wait for the
 * one load to finish. */
static cJSON *g_overlay;     /* loaded once; NULL if absent/unparseable */
static pthread_once_t g_overlay_once = PTHREAD_ONCE_INIT;
static void overlay_load_once(void) {
  char path[1024];
  /* The same file keysapi.c reads and writes: $JO_API_KEYS_FILE when set
   * (tests, containers with a read-only tree), else data/api-keys.json under
   * the repo root. Ignoring the variable made this report credentials from a
   * different file than the one the keys page edits. */
  const char *kf = getenv("JO_API_KEYS_FILE");
  if (kf && *kf) snprintf(path, sizeof path, "%s", kf);
  else snprintf(path, sizeof path, "%s/data/api-keys.json", JO_REPO_ROOT);
  FILE *f = fopen(path, "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  if (n > 0 && n < (1 << 20)) {
    char *buf = malloc(n + 1);
    if (!buf) { fclose(f); return; }
    if (fread(buf, 1, n, f) == (size_t)n) {
      buf[n] = 0;
      cJSON *j = cJSON_Parse(buf);
      if (j && cJSON_IsObject(j)) g_overlay = j; else cJSON_Delete(j);
    }
    free(buf);
  }
  fclose(f);
}
static void overlay_load(void) { pthread_once(&g_overlay_once, overlay_load_once); }
/* isSet(name): trim().length>0 over the overlay-then-getenv resolved value. */
static int env_set(const char *name) {
  overlay_load();
  const char *v = NULL;
  if (g_overlay) {
    cJSON *o = cJSON_GetObjectItem(g_overlay, name);
    if (o && cJSON_IsString(o) && o->valuestring[0]) v = o->valuestring;
  }
  if (!v) v = getenv(name);
  if (!v) return 0;
  while (*v && isspace((unsigned char)*v)) v++;
  return *v != 0;
}

/* ── apiCredentials.CREDENTIALS (req/any/opt, NULL-terminated) ───────────── */
/* CREDENTIALS table lives in credtab.c (shared with keysapi). */

/* getCredentialStatus(id): appends requiresKey,configured,envVars,missingVars
 * to `o` in that order; returns requiresKey for the gated calc. */
static int add_cred_status(cJSON *o, const char *id) {
  const cred_def *e = cred_get(id);
  if (!e) {
    /* NO RECORD IS NOT THE SAME AS NO REQUIREMENT.
     *
     * This used to answer requiresKey:0, configured:1 — asserting as fact that
     * the source needs no credential and is ready to run. credtab.c covers a
     * fraction of the 9,681 registered sources, so that assertion was made for
     * thousands of sources nobody had ever classified, including 88 collectors
     * that DO gate on a credential and 32 of those that are scheduled and
     * therefore no-op on every tick. It also made the dashboard's "needs key"
     * filter structurally unable to surface any of them.
     *
     * null is the honest answer: we do not know. House rule 1 — a failure to
     * determine something degrades to an explicit unknown, never to invented
     * content. `credentialStatus` names the reason in-band so a client can
     * distinguish "no key needed" from "never classified". */
    cJSON_AddNullToObject(o, "requiresKey");
    cJSON_AddNullToObject(o, "configured");
    cJSON_AddStringToObject(o, "credentialStatus", "unknown");
    cJSON_AddItemToObject(o, "envVars", cJSON_CreateArray());
    cJSON_AddItemToObject(o, "missingVars", cJSON_CreateArray());
    return 0;
  }
  int nr = cred_alen(e->req), na = cred_alen(e->any), no = cred_alen(e->opt);
  int requiresKey = nr > 0 || na > 0;

  int anyOfSat = na == 0;
  for (int i = 0; i < na; i++) if (env_set(e->any[i])) { anyOfSat = 1; break; }
  int missingReq = 0;
  for (int i = 0; i < nr; i++) if (!env_set(e->req[i])) missingReq++;

  int configured = (nr == 0 && na == 0) ? 1 : (missingReq == 0 && anyOfSat);

  cJSON_AddBoolToObject(o, "requiresKey", requiresKey);
  cJSON_AddBoolToObject(o, "configured", configured);

  cJSON *ev = cJSON_CreateArray();
  for (int i = 0; i < nr; i++) {
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "name", e->req[i]);
    cJSON_AddBoolToObject(x, "set", env_set(e->req[i]));
    cJSON_AddStringToObject(x, "role", "required");
    cJSON_AddItemToArray(ev, x);
  }
  for (int i = 0; i < na; i++) {
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "name", e->any[i]);
    cJSON_AddBoolToObject(x, "set", env_set(e->any[i]));
    cJSON_AddStringToObject(x, "role", "anyOf");
    cJSON_AddItemToArray(ev, x);
  }
  for (int i = 0; i < no; i++) {
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "name", e->opt[i]);
    cJSON_AddBoolToObject(x, "set", env_set(e->opt[i]));
    cJSON_AddStringToObject(x, "role", "optional");
    cJSON_AddItemToArray(ev, x);
  }
  cJSON_AddItemToObject(o, "envVars", ev);

  cJSON *mv = cJSON_CreateArray();
  for (int i = 0; i < nr; i++)
    if (!env_set(e->req[i])) cJSON_AddItemToArray(mv, cJSON_CreateString(e->req[i]));
  if (!anyOfSat)
    for (int i = 0; i < na; i++) cJSON_AddItemToArray(mv, cJSON_CreateString(e->any[i]));
  cJSON_AddItemToObject(o, "missingVars", mv);
  return requiresKey;
}

/* ── layers.js STRIP_LAYER_IDS.
 *
 * Node's set was STRIP_LAYER_IDS ∪ intelCatalog's INTEL_SOURCE_IDS, and the
 * port inlined a verbatim copy of the second half here — 34 ids duplicated
 * byte-for-byte with intelapi.c's INTEL_IDS. Two copies, two places to update,
 * and both had drifted identically: boj-stats / jcg-navarea / nict-atlas name
 * collectors deleted in the 66-source removal sweep. The copy is gone;
 * statusapi_strip_has() below unions this list with intelapi_is_intel_id(), so
 * the membership test is unchanged and there is now one definition of each
 * half. */
/* 2026-08: THE THEMATIC BLOCK IS RETIRED. This list used to also hide the
 * multi-source thematic layer ids — transport, cyber, social, satellite,
 * infrastructure, radar, river, telecom, energy, crime, economy, health,
 * population, hazard, basemap, elevation, geocode, landuse, poi,
 * admin-boundaries, news-feed, ocean, emergency, warnings, classifieds —
 * which meant every source declaring one of them was invisible in
 * /api/status AND its layer invisible in /api/layers: fetched, stored,
 * unreachable. Those ids are now REAL layers, owned by the curated taxonomy
 * in core/layers.def (data_type + modality declared per layer) or surfaced
 * as declared layers; hiding them again would contradict the whole point of
 * that table. What remains stripped is only the provider/plumbing tier:
 * sources folded into unified-* parents (a member listed both inside its
 * parent and as its own layer would double-serve its rows) and the sweep
 * sub-layers sweepapi serves under the unified ids. core/layertab.c consults
 * this same set when honouring a source's declared `.layer`, so nothing can
 * resolve INTO a stripped id — a source whose declared layer is stripped
 * falls to the generated catch-all instead of vanishing. */
static const char *STRIP[] = {
  "osm-transport-trains","osm-transport-subways","osm-transport-buses",
  "osm-transport-ports","mlit-n02-stations","mlit-n07-bus-routes",
  "mlit-p11-bus-stops","mlit-c02-ports","mlit-p02-airports","gtfs-jp",
  "maritime","maritime-ais","marine-traffic","vessel-finder",
  "aviation","narita-flights","haneda-flights","flight-adsb",
  "camera-discovery",
  "unified-station-footprints","unified-stations","bus-routes",
  "highway-traffic","jartic-traffic",
};
int statusapi_strip_has(const char *id) {
  if (!id) return 0;
  for (size_t i = 0; i < sizeof STRIP / sizeof *STRIP; i++)
    if (strcmp(STRIP[i], id) == 0) return 1;
  return intelapi_is_intel_id(id);   /* ...∪ INTEL_SOURCE_IDS (intelapi.c) */
}

/* listSources() aggregates keyed by source_id (status uses item_count,
 * geocoded, ungeocoded, awaiting_geo, last_fetched). */
typedef struct {
  char src[256]; long ic, gc, uc, ag; char lf[64]; int has_lf;
} agg_t;

/* ── health-driven scheduling state (core/scheduler.c) ───────────────────
 * Loaded once per build, like load_aggs(): one SELECT, not one per row. */
typedef struct {
  char src[256]; int failures, empties, quarantined; long effective; long long backoff_until;
  long freshness;   /* the adaptive measurement (freshness_interval), 0 = none */
  long long last_probe, last_run;   /* last_run = source_sched_state.updated_at */
  int stable_runs, cycling;         /* the stability measure; a cycle in progress */
} sched_t;

static const sched_t *sched_find(const sched_t *S, int ns, const char *id) {
  for (int k = 0; k < ns; k++) if (strcmp(S[k].src, id) == 0) return &S[k];
  return NULL;
}

/* The bulk row as the scheduler's own struct, so the intervals below come
 * from core/scheduler.c's arithmetic; NULL (never ran) is the zeroed state. */
static sched_state sched_as_state(const sched_t *r) {
  sched_state st = {0};
  if (!r) return st;
  st.consecutive_failures = r->failures;
  st.consecutive_empties  = r->empties;
  st.effective_interval   = r->effective;
  st.backoff_until        = (time_t)r->backoff_until;
  st.quarantined          = r->quarantined;
  st.last_probe           = (time_t)r->last_probe;
  st.freshness_interval   = r->freshness;
  st.last_run             = (time_t)r->last_run;
  st.stable_runs          = r->stable_runs;
  st.cycling              = r->cycling;
  return st;
}

static sched_t *load_sched(db_handle *db, int *out_n) {
  *out_n = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT source_id,consecutive_failures,consecutive_empties,quarantined,"
        "effective_interval,backoff_until,freshness_interval,last_probe,updated_at,"
        "stable_runs,resume_token IS NOT NULL AND resume_token<>'' "
        "FROM source_sched_state",
        -1, &s, NULL) != SQLITE_OK) return NULL;
  int cap = 64, n = 0;
  sched_t *S = malloc((size_t)cap * sizeof *S);
  if (!S) { sqlite3_finalize(s); return NULL; }
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (n == cap) {
      sched_t *NS = realloc(S, (size_t)cap * 2 * sizeof *S);
      if (!NS) break;
      S = NS; cap *= 2;
    }
    sched_t *r = &S[n++];
    snprintf(r->src, sizeof r->src, "%s", (const char *)sqlite3_column_text(s,0));
    r->failures    = sqlite3_column_int(s,1);
    r->empties     = sqlite3_column_int(s,2);
    r->quarantined = sqlite3_column_int(s,3);
    r->effective   = (long)sqlite3_column_int64(s,4);
    r->backoff_until = sqlite3_column_type(s,5) == SQLITE_NULL
                         ? 0 : sqlite3_column_int64(s,5);
    r->freshness   = (long)sqlite3_column_int64(s,6);   /* NULL -> 0 */
    r->last_probe  = sqlite3_column_int64(s,7);
    r->last_run    = sqlite3_column_int64(s,8);
    r->stable_runs = sqlite3_column_int(s,9);
    r->cycling     = sqlite3_column_int(s,10);
  }
  sqlite3_finalize(s);
  *out_n = n;
  return S;
}

static void iso_epoch(long long t, char *buf, size_t n) {
  jo_iso_epoch_s((time_t)t, buf, n);
}

/* The `sched` object on a status row. Two quarantines are reported side by
 * side because they are two different claims: `quarantined` is the scheduler's
 * own health verdict (N consecutive failed fetches; clears itself on the first
 * good probe), `repairQuarantined` is the repair pod's breaker on the collector
 * code (sources.quarantined_until; cleared by an operator or by time). A row
 * with no state yet (never run since the table existed) says so with
 * `tracked:false` and a null effectiveInterval rather than inventing zeros. */
static cJSON *sched_obj(const sched_t *r, const source_def *d,
                        const sched_policy *pol,
                        const src_meta *m, int repair_q, time_t now) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "tracked", r != NULL);
  cJSON_AddItemToObject(o, "declaredInterval",
    (m && m->update_interval > 0) ? cJSON_CreateNumber((double)m->update_interval)
                                  : cJSON_CreateNull());
  cJSON_AddItemToObject(o, "effectiveInterval",
    r ? cJSON_CreateNumber((double)r->effective) : cJSON_CreateNull());
  /* what an adaptive row's own newest item re-bucketed it to (core/scheduler.c
   * sched_freshness_measure); null when the row is not adaptive or has stored
   * no dated item yet. The policy (below) applies on top of this figure. A
   * stored measurement on a row that is not adaptive is not what runs. */
  cJSON_AddItemToObject(o, "measuredInterval",
    (d && d->adaptive_interval && r && r->freshness > 0) ? cJSON_CreateNumber((double)r->freshness) : cJSON_CreateNull());
  /* what the scheduler will actually space attempts by (sched_next_delay):
   * override, policy, measurement and backoff composed. effectiveInterval
   * above is only what the last run stored. */
  { sched_state st = sched_as_state(r);
    long run = (d && pol) ? sched_next_delay(&st, pol, d) : 0;
    cJSON_AddItemToObject(o, "runInterval", run > 0 ? cJSON_CreateNumber((double)run) : cJSON_CreateNull()); }
  cJSON_AddNumberToObject(o, "consecutiveFailures", r ? r->failures : 0);
  cJSON_AddNumberToObject(o, "consecutiveEmpties",  r ? r->empties  : 0);
  int backed = r && r->backoff_until > (long long)now;
  cJSON_AddBoolToObject(o, "backedOff", backed);
  if (backed) {
    char ts[32]; iso_epoch(r->backoff_until, ts, sizeof ts);
    cJSON_AddStringToObject(o, "backoffUntil", ts);
  } else cJSON_AddNullToObject(o, "backoffUntil");
  cJSON_AddBoolToObject(o, "quarantined", r && r->quarantined);
  cJSON_AddBoolToObject(o, "repairQuarantined", repair_q);
  return o;
}

/* serializeRow(row,reg,creds,intelAgg) — `s` must be stepped to a row of the
 * 19-col sources query below; `A`/`na` the intel-aggregate table. */
static cJSON *status_row(sqlite3_stmt *s, agg_t *A, int na,
                         const source_trust *TT, int nt,
                         const sched_t *S, int ns, const sched_policy *pol, time_t now) {
  const char *id = ctext(s,0);
  const sched_t *sr = sched_find(S, ns, id);
  const src_meta *m = src_meta_get(id);
  const char *status = ctext(s,5);
  int probeConsent = sqlite3_column_int(s,18) == 1;

  /* A is sorted by source id (load_aggs): a linear search here made the
   * full list ~114,000 x 114,000 string compares. */
  agg_t *g = NULL;
  if (A && na > 0 && id) {
    int lo = 0, hi = na - 1;
    while (lo <= hi) {
      int mid = lo + (hi - lo) / 2, c = strcmp(A[mid].src, id);
      if (!c) { g = &A[mid]; break; }
      if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
  }

  cJSON *o = cJSON_CreateObject();
  add_str_or_null(o,"id", id);
  add_str_or_null(o,"name", ctext(s,1));
  cJSON_AddBoolToObject(o,"probeConsent", probeConsent);

  cJSON *cred = cJSON_CreateObject();
  int requiresKey = add_cred_status(cred, id);
  int gated = requiresKey && !probeConsent;
  cJSON_AddBoolToObject(o,"gated", gated);

  cJSON_AddNumberToObject(o,"intelTotal",       g ? (double)g->ic : 0);
  cJSON_AddNumberToObject(o,"intelGeocoded",    g ? (double)g->gc : 0);
  cJSON_AddNumberToObject(o,"intelUngeocoded",  g ? (double)g->uc : 0);
  cJSON_AddNumberToObject(o,"intelAwaitingGeo", g ? (double)g->ag : 0);
  add_str_or_null(o,"intelLastFetched", g && g->has_lf ? g->lf : NULL);

  add_str_or_null(o,"nameJa", m && m->name_ja && m->name_ja[0] ? m->name_ja : NULL);
  add_str_or_null(o,"type", ctext(s,2));
  add_str_or_null(o,"category", ctext(s,3));
  add_str_or_null(o,"url", ctext(s,4));
  add_str_or_null(o,"description",
                  m && m->description && m->description[0] ? m->description : NULL);
  cJSON_AddItemToObject(o,"free",
    m ? cJSON_CreateBool(m->free) : cJSON_CreateNull());
  add_str_or_null(o,"layer", m && m->layer && m->layer[0] ? m->layer : NULL);
  /* The collector a source belongs to (every registered source has exactly
   * one; hpengine rows default to their table's name), its display label from
   * core/collectors.def, the engine that runs it, and its kind. The iOS
   * dashboard groups on `collector`; it used to group on `layer`, which only
   * ~1% of sources declare, so 99% sat in one "Uncategorised" bucket. */
  {
    const source_def *d = registry_get(id);
    const collector_meta *cm = d ? collector_meta_get(d->collector) : NULL;
    add_str_or_null(o,"collector", d ? d->collector : NULL);
    add_str_or_null(o,"collectorLabel", cm ? cm->label : NULL);
    {
      const char *g = d ? collector_group_of(d->collector) : NULL;
      const collector_meta *gm = g ? collector_meta_get(g) : NULL;
      add_str_or_null(o,"collectorGroup", g);
      add_str_or_null(o,"collectorGroupLabel", gm ? gm->label : NULL);
    }
    add_str_or_null(o,"engine", d ? (d->engine && d->engine[0] ? d->engine : "native") : NULL);
    add_str_or_null(o,"kind", d ? (source_def_is_internal(d) ? "internal"
                                 : d->update_interval_sec > 0 ? "scheduled"
                                 : registry_is_entity_pivot(d) ? "pivot" : "unreachable") : NULL);
    add_str_or_null(o,"sourceKind", d ? source_def_kind_name(source_def_kind_of(d)) : NULL);
  }
  cJSON_AddItemToObject(o,"updateInterval",
    (m && m->update_interval > 0) ? cJSON_CreateNumber((double)m->update_interval)
                                  : cJSON_CreateNull());
  { const source_def *pd = registry_get(id);   /* the system-wide cadence policy applied to this row */
    /* as the detail page and the scheduler compose it: over the measured
     * base for an adaptive row, and not at all for a maintenance pod */
    sched_state pst = sched_as_state(sr);
    cJSON_AddItemToObject(o,"policyInterval",
      (pd && pd->update_interval_sec > 0) ? cJSON_CreateNumber((double)source_interval_default(&pst, pd))
                                          : cJSON_CreateNull());
    long ov = (pd && pd->update_interval_sec > 0) ? source_interval_for(id) : 0;   /* set for this one source */
    cJSON_AddItemToObject(o,"overrideInterval", ov > 0 ? cJSON_CreateNumber((double)ov) : cJSON_CreateNull()); }
  add_str_or_null(o,"status", status);
  add_str_or_null(o,"lastCheck", ctext(s,6));
  add_str_or_null(o,"lastSuccess", ctext(s,7));
  add_num_or_null(o,"responseTimeMs", s, 8);
  add_num_or_null(o,"recordsCount", s, 9);
  add_str_or_null(o,"errorMessage", ctext(s,10));

  int configured = cJSON_IsTrue(cJSON_GetObjectItem(cred,"configured"));
  cJSON_AddBoolToObject(o,"requiresKey", requiresKey);
  cJSON_AddBoolToObject(o,"configured", configured);
  cJSON_AddItemToObject(o,"envVars", cJSON_DetachItemFromObject(cred,"envVars"));
  cJSON_AddItemToObject(o,"missingVars", cJSON_DetachItemFromObject(cred,"missingVars"));
  cJSON_Delete(cred);

  /* Roadmap item 30 — reliability badge. `rated:false` (with null score and
   * grade) means "no fetch history in the 30-day window", which is a distinct
   * claim from a bad score; the client must render it as "unrated", never as
   * zero. Components ride along so the UI can explain the number instead of
   * asserting it. */
  {
    const source_trust *t = source_trust_find(TT, nt, id);
    cJSON *tr = cJSON_CreateObject();
    if (t && t->rated) {
      cJSON_AddBoolToObject(tr,"rated", 1);
      cJSON_AddNumberToObject(tr,"reliability", t->reliability);
      cJSON_AddStringToObject(tr,"grade", t->grade);
      cJSON_AddNumberToObject(tr,"successRate", t->success_rate);
      cJSON_AddNumberToObject(tr,"freshness", t->freshness);
      cJSON_AddNumberToObject(tr,"anomalyRate", t->anomaly_rate);
      cJSON_AddNumberToObject(tr,"volumeStability", t->volume_stability);
      cJSON_AddNumberToObject(tr,"runs30d", (double)t->runs_30d);
      cJSON_AddNumberToObject(tr,"anomalies30d", (double)t->anomalies_30d);
      cJSON_AddBoolToObject(tr,"quarantined", t->quarantined);
    } else {
      cJSON_AddBoolToObject(tr,"rated", 0);
      cJSON_AddItemToObject(tr,"reliability", cJSON_CreateNull());
      cJSON_AddItemToObject(tr,"grade", cJSON_CreateNull());
    }
    cJSON_AddItemToObject(o,"trust", tr);
    /* repair-pod quarantine is what trust already reads off sources.quarantined_until;
     * an unrated source has no trust row, so fall back to the column itself. */
    int repair_q = t ? t->quarantined : 0;
    if (!t) {
      sqlite3_stmt *qs;
      if (sqlite3_prepare_v2(sqlite3_db_handle(s),
            "SELECT 1 FROM sources WHERE id=?1 AND quarantined_until IS NOT NULL"
            " AND quarantined_until>datetime('now') LIMIT 1", -1, &qs, NULL) == SQLITE_OK) {
        sqlite3_bind_text(qs, 1, id, -1, SQLITE_TRANSIENT);
        repair_q = sqlite3_step(qs) == SQLITE_ROW;
        sqlite3_finalize(qs);
      }
    }
    cJSON_AddItemToObject(o,"sched", sched_obj(sr, registry_get(id), pol, m, repair_q, now));
  }

  add_str_or_null(o,"probeRequestUrl", ctext(s,11));
  add_str_or_null(o,"probeRequestMethod", ctext(s,12));
  add_str_or_null(o,"probeRequestHeaders", ctext(s,13));
  add_num_or_null(o,"probeResponseStatus", s, 14);
  add_str_or_null(o,"probeResponseHeaders", ctext(s,15));
  add_str_or_null(o,"probeResponseBody", ctext(s,16));
  add_str_or_null(o,"probeKind", ctext(s,17));
  return o;
}

/* One breach_meta catalog row → a synthesized status row.
 *
 * Key order is identical to status_row() above so a client decodes both shapes
 * with one model. A breach is a dataset you either have records for or don't:
 * there is no endpoint to probe and no credential to configure, so probe*, the
 * env-var table and layer/updateInterval are all null/empty, and trust is
 * `rated:false` — never 0, which would read as "scored badly" rather than
 * "not applicable". recordsCount falls back to the catalog's account count so
 * the row is informative before any ingest has run. */
static cJSON *breach_status_row(const breach_src_row *br) {
  long long count = 0;
  const char *fresh = NULL;
  char desc[192];
  breach_meta_display(br, &count, &fresh, desc, sizeof desc);

  cJSON *o = cJSON_CreateObject();
  add_str_or_null(o, "id", br->breach_id);
  add_str_or_null(o, "name", br->name[0] ? br->name : br->breach_id);
  cJSON_AddBoolToObject(o, "probeConsent", 0);
  cJSON_AddBoolToObject(o, "gated", 0);

  cJSON_AddNumberToObject(o, "intelTotal",       (double)count);
  cJSON_AddNumberToObject(o, "intelGeocoded",    0);
  cJSON_AddNumberToObject(o, "intelUngeocoded",  0);
  cJSON_AddNumberToObject(o, "intelAwaitingGeo", 0);
  add_str_or_null(o, "intelLastFetched", fresh);

  cJSON_AddNullToObject(o, "nameJa");
  add_str_or_null(o, "type", "dataset");
  add_str_or_null(o, "category", "breach");
  add_str_or_null(o, "collector", "_breach");
  add_str_or_null(o, "collectorLabel", "Breach corpus");
  add_str_or_null(o, "collectorGroup", collector_group_of("_breach"));
  { const collector_meta *gm = collector_meta_get(collector_group_of("_breach"));
    add_str_or_null(o, "collectorGroupLabel", gm ? gm->label : NULL); }
  add_str_or_null(o, "engine", "breach");
  add_str_or_null(o, "kind", "corpus");
  add_str_or_null(o, "url", br->domain[0] ? br->domain : NULL);
  add_str_or_null(o, "description", desc);
  cJSON_AddBoolToObject(o, "free", 1);
  cJSON_AddNullToObject(o, "layer");
  cJSON_AddNullToObject(o, "updateInterval");

  add_str_or_null(o, "status", br->item_count > 0 ? "online" : "pending");
  cJSON_AddNullToObject(o, "lastCheck");
  add_str_or_null(o, "lastSuccess", fresh);
  cJSON_AddNullToObject(o, "responseTimeMs");
  cJSON_AddNumberToObject(o, "recordsCount", (double)count);
  cJSON_AddNullToObject(o, "errorMessage");

  cJSON_AddBoolToObject(o, "requiresKey", 0);
  cJSON_AddBoolToObject(o, "configured", 1);
  cJSON_AddItemToObject(o, "envVars", cJSON_CreateArray());
  cJSON_AddItemToObject(o, "missingVars", cJSON_CreateArray());

  cJSON *tr = cJSON_CreateObject();
  cJSON_AddBoolToObject(tr, "rated", 0);
  cJSON_AddNullToObject(tr, "reliability");
  cJSON_AddNullToObject(tr, "grade");
  cJSON_AddItemToObject(o, "trust", tr);
  /* not a scheduled collector: tracked:false, everything null/0 */
  cJSON_AddItemToObject(o, "sched", sched_obj(NULL, NULL, NULL, NULL, 0, 0));

  cJSON_AddNullToObject(o, "probeRequestUrl");
  cJSON_AddNullToObject(o, "probeRequestMethod");
  cJSON_AddNullToObject(o, "probeRequestHeaders");
  cJSON_AddNullToObject(o, "probeResponseStatus");
  cJSON_AddNullToObject(o, "probeResponseHeaders");
  cJSON_AddNullToObject(o, "probeResponseBody");
  cJSON_AddNullToObject(o, "probeKind");
  return o;
}

cJSON *statusapi_cred_json(const char *id) {
  cJSON *o = cJSON_CreateObject();
  add_cred_status(o, id);
  return o;
}

#define STATUS_SRC_COLS \
  "SELECT id,name,type,category,url,status,last_check,last_success," \
  "response_time_ms,records_count,error_message,probe_request_url," \
  "probe_request_method,probe_request_headers,probe_response_status," \
  "probe_response_headers,probe_response_body,probe_kind,probe_consent " \
  "FROM sources"

static void agg_from(agg_t *r, const source_agg *x) {
  memset(r, 0, sizeof *r);
  snprintf(r->src, sizeof r->src, "%s", x->id);
  r->ic = (long)x->items; r->gc = (long)x->geocoded;
  r->uc = (long)x->ungeocoded; r->ag = (long)x->awaiting_geo;
  r->has_lf = x->last_fetched[0] != 0;
  snprintf(r->lf, sizeof r->lf, "%s", x->last_fetched);
}
/* aggregates (== listSources()) into a fresh malloc'd table sorted by source
 * id; caller frees. Copied from core/source_aggs.c, which computes them off
 * the request path: this used to be a GROUP BY over all of intel_items on
 * every call, and on the live database that scan takes longer than 15 minutes.
 * In a process without the background thread (tests, CLI) it is still computed
 * on each call, as before. */
static agg_t *load_aggs(db_handle *db, int *out_n) {
  *out_n = 0;
  const source_agg *arr = NULL; int n = 0;
  source_aggs_acquire(db, 0, &arr, &n, NULL);
  agg_t *A = malloc((size_t)(n > 0 ? n : 1) * sizeof *A);
  if (A) for (int i = 0; i < n; i++) agg_from(&A[i], &arr[i]);
  source_aggs_release();
  if (!A) return NULL;
  *out_n = n;
  return A;
}
/* One source's aggregate, counted through intel_items' source_id index. */
static agg_t *load_agg_one(db_handle *db, const char *id, int *out_n) {
  *out_n = 0;
  source_agg x;
  if (source_aggs_one(db->h, id, &x) != 0 || x.items == 0) return NULL;
  agg_t *A = malloc(sizeof *A);
  if (!A) return NULL;
  agg_from(A, &x);
  *out_n = 1;
  return A;
}

/* GET /api/status/:id — single serializeRow, or NULL if no such source. */
char *statusapi_one(db_handle *db, const char *id) {
  int na = 0, nt = 0, ns = 0;
  agg_t *A = load_agg_one(db, id, &na);
  source_trust *TT = source_trust_load(db, &nt);
  sched_t *S = load_sched(db, &ns);
  sched_policy pol; sched_policy_load(&pol);
  time_t now = time(NULL);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, STATUS_SRC_COLS " WHERE id=?1", -1, &s, NULL)
      != SQLITE_OK) { free(A); free(TT); free(S); return NULL; }
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  char *js = NULL;
  if (sqlite3_step(s) == SQLITE_ROW) {
    cJSON *o = status_row(s, A, na, TT, nt, S, ns, &pol, now);
    js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
  }
  sqlite3_finalize(s);
  free(A);
  free(TT);
  free(S);
  return js;
}

/* Returns malloc'd {summary,apis,view,vectorIndexes,timestamp} (200). NULL →
 * caller 500. `vectorIndexes` is {"<index>": {embedded, eligible, failed,
 * refused, backlog, model, dim, state, last_run}} for every lib/vecindex
 * index — eligible/backlog null until measured, never estimated.
 *
 * `include_breach` appends the breach_meta catalog (~1k rows) to `apis` as
 * synthesized sources with category "breach", so the app's Sources screen can
 * show them next to real collectors. It is operator-only and the caller decides:
 * httpd.c passes opgate_check(&usr)==0. Ordinary users get the payload they
 * always got — this is why it is a parameter and not a query flag. `summary`
 * always carries breachTotal/breachMaterialized (0 when not included) so a
 * client can decode them unconditionally.
 *
 * `limit <= 0` means "every row", which is what both clients still get by
 * default. (The unbounded wrapper statusapi_build() had no caller; removed
 * 2026-11-07.)
 *
 * The rows outside the window are still BUILT — the summary tallies are read
 * back off each row object, so skipping construction would change the numbers —
 * and then freed instead of printed. That is the half worth skipping: measured
 * 2026-09-11, this payload is 20.5 MB and ~8 s, and serialising it is most of
 * both. A caller that wants the counters and not the catalogue (`summary_only`)
 * pays neither.
 *
 * Whatever is left out is stated in `view`, never silently dropped: total,
 * shown, offset, limit, truncated. House rule 2 — a bounded view that does not
 * announce its bound is the violation. */
char *statusapi_build_view(db_handle *db, int include_breach,
                           int limit, int offset, int summary_only) {
  int na = 0, nt = 0, ns = 0;
  if (offset < 0) offset = 0;
  if (summary_only) limit = 0;            /* nothing kept; `view` says so */
  int row_idx = 0, kept = 0;
  const int windowed = (summary_only || limit > 0);
  agg_t *A = load_aggs(db, &na);
  source_trust *TT = source_trust_load(db, &nt);
  sched_t *S = load_sched(db, &ns);
  sched_policy pol; sched_policy_load(&pol);
  time_t now = time(NULL);
  sqlite3_stmt *s;
  /* getAllSources(): SELECT * FROM sources ORDER BY category, name */
  if (sqlite3_prepare_v2(db->h, STATUS_SRC_COLS " ORDER BY category, name",
                         -1, &s, NULL) != SQLITE_OK) { free(A); free(TT); free(S); return NULL; }

  cJSON *apis = cJSON_CreateArray();
  int c_total=0,c_online=0,c_degraded=0,c_offline=0,c_pending=0,c_gated=0,
      c_reqkey=0,c_configured=0,c_missing=0,c_working=0,
      c_backed=0,c_hquar=0,c_rquar=0;

  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *id = ctext(s,0);
    const src_meta *m = src_meta_get(id);
    if (statusapi_strip_has(id)) continue;
    if (m && statusapi_strip_has(m->layer)) continue;

    cJSON *o = status_row(s, A, na, TT, nt, S, ns, &pol, now);
    int in_window = !windowed ||
                    (!summary_only && row_idx >= offset && kept < limit);
    row_idx++;
    if (in_window) { cJSON_AddItemToArray(apis, o); kept++; }
    {
      cJSON *sc = cJSON_GetObjectItem(o,"sched");
      if (cJSON_IsTrue(cJSON_GetObjectItem(sc,"quarantined")))      c_hquar++;
      else if (cJSON_IsTrue(cJSON_GetObjectItem(sc,"backedOff")))   c_backed++;
      if (cJSON_IsTrue(cJSON_GetObjectItem(sc,"repairQuarantined"))) c_rquar++;
    }

    /* summary tallies (mirrors status.js filters) — read back from `o` */
    const char *status = ctext(s,5);
    int gated      = cJSON_IsTrue(cJSON_GetObjectItem(o,"gated"));
    int requiresKey= cJSON_IsTrue(cJSON_GetObjectItem(o,"requiresKey"));
    int configured = cJSON_IsTrue(cJSON_GetObjectItem(o,"configured"));
    c_total++;
    int isOnline = status && strcmp(status,"online")==0;
    int isDegraded = status && strcmp(status,"degraded")==0;
    int isOffline = status && strcmp(status,"offline")==0;
    int isPending = status && strcmp(status,"pending")==0;
    if (!gated && isOnline)   c_online++;
    if (!gated && isDegraded) c_degraded++;
    if (!gated && isOffline)  c_offline++;
    if (!gated && isPending)  c_pending++;
    if (gated) c_gated++;
    if (requiresKey) c_reqkey++;
    if (requiresKey && configured) c_configured++;
    if (requiresKey && !configured) c_missing++;
    if (!gated && isOnline && (!requiresKey || configured)) c_working++;
    /* Outside the window the row has done its job (the tallies above read it)
     * and is dropped here rather than serialised. */
    if (!in_window) cJSON_Delete(o);
  }
  sqlite3_finalize(s);
  free(A);
  free(TT);
  free(S);

  /* Breach catalog rows, appended for operators only. They tally into the
   * ordinary status counters like any other row, plus their own two totals. */
  int c_breach = 0, c_breach_mat = 0;
  if (include_breach) {
    int nb = 0;
    breach_src_row *B = breach_meta_sources(db, &nb);
    for (int k = 0; k < nb; k++) {
      /* never shadow a real registry source that happens to share the slug —
       * the same guard intelapi_intel_sources() applies. */
      if (src_meta_get(B[k].breach_id)) continue;

      {
        int in_window = !windowed ||
                        (!summary_only && row_idx >= offset && kept < limit);
        row_idx++;
        if (in_window) { cJSON_AddItemToArray(apis, breach_status_row(&B[k])); kept++; }
      }
      c_total++;
      c_breach++;
      if (B[k].item_count > 0) { c_online++; c_working++; c_breach_mat++; }
      else                       c_pending++;
    }
    free(B);
  }

  cJSON *summary = cJSON_CreateObject();
  cJSON_AddNumberToObject(summary,"total", c_total);
  cJSON_AddNumberToObject(summary,"online", c_online);
  cJSON_AddNumberToObject(summary,"degraded", c_degraded);
  cJSON_AddNumberToObject(summary,"offline", c_offline);
  cJSON_AddNumberToObject(summary,"pending", c_pending);
  cJSON_AddNumberToObject(summary,"gated", c_gated);
  cJSON_AddNumberToObject(summary,"requiresKey", c_reqkey);
  cJSON_AddNumberToObject(summary,"configured", c_configured);
  cJSON_AddNumberToObject(summary,"missingKey", c_missing);
  cJSON_AddNumberToObject(summary,"working", c_working);
  /* Always emitted (0 when the caller isn't an operator) so clients can decode
   * them without treating absence as a distinct case. */
  cJSON_AddNumberToObject(summary,"breachTotal", c_breach);
  cJSON_AddNumberToObject(summary,"breachMaterialized", c_breach_mat);
  /* Health-driven scheduling totals (core/scheduler.c). `schedQuarantined` is
   * the scheduler's own quarantine, `repairQuarantined` the repair pod's; a
   * source can be in both, so they are not summed. */
  cJSON_AddNumberToObject(summary,"schedBackedOff", c_backed);
  cJSON_AddNumberToObject(summary,"schedQuarantined", c_hquar);
  cJSON_AddNumberToObject(summary,"repairQuarantined", c_rquar);
  /* Process counters nothing used to read (2026-11-07): the rate limiter's
   * denials, the response cache's hits/misses/bytes (both since boot, this
   * process), and the story hook's running totals from story_meta (core/
   * story.h: every row is processed or queued, and both counts live there).
   * stories is null until the hook has written its table — never 0 when
   * nothing was measured. */
  { cJSON *ctr = cJSON_CreateObject();
    cJSON_AddNumberToObject(ctr, "rateLimitDenials", (double)ratelimit_denials());
    long long rh = 0, rm = 0; size_t rb = 0;
    respcache_stats(&rh, &rm, &rb);
    cJSON *rc = cJSON_AddObjectToObject(ctr, "responseCache");
    cJSON_AddNumberToObject(rc, "hits", (double)rh);
    cJSON_AddNumberToObject(rc, "misses", (double)rm);
    cJSON_AddNumberToObject(rc, "bytes", (double)rb);
    cJSON *st = NULL;
    sqlite3_stmt *q;
    if (db && db->h &&
        sqlite3_prepare_v2(db->h, "SELECT k, CAST(v AS INTEGER) FROM story_meta",
                           -1, &q, NULL) == SQLITE_OK) {
      st = cJSON_CreateObject();
      while (sqlite3_step(q) == SQLITE_ROW) {
        const char *k = (const char *)sqlite3_column_text(q, 0);
        if (k) cJSON_AddNumberToObject(st, k, (double)sqlite3_column_int64(q, 1));
      }
      sqlite3_finalize(q);
    }
    cJSON_AddItemToObject(ctr, "stories", st ? st : cJSON_CreateNull());
    cJSON_AddItemToObject(summary, "counters", ctr); }

  char ts[40]; jo_iso_now(ts, sizeof ts);
  cJSON *env = cJSON_CreateObject();
  cJSON_AddItemToObject(env,"summary", summary);
  cJSON_AddItemToObject(env,"apis", apis);
  /* What this response is showing, out of what exists. Always present — a
   * client must not have to infer from an array length whether it received the
   * whole catalogue, and `summary.total` counts rows the window may have
   * excluded, so the two numbers genuinely differ. */
  {
    cJSON *view = cJSON_CreateObject();
    cJSON_AddNumberToObject(view, "total", row_idx);
    cJSON_AddNumberToObject(view, "shown", windowed ? kept : row_idx);
    cJSON_AddNumberToObject(view, "offset", offset);
    cJSON_AddNumberToObject(view, "limit", limit);
    cJSON_AddBoolToObject(view, "truncated", windowed && kept < row_idx);
    cJSON_AddStringToObject(view, "note",
      summary_only ? "summary only: counters describe every source; apis[] was "
                     "not built (?summary=1). Drop the parameter for the rows."
      : windowed   ? "a page of the source catalogue; summary counters still "
                     "describe every source. Use ?offset= to walk the rest."
                   : "every registered source (no ?limit given)");
    cJSON_AddItemToObject(env, "view", view);
    /* The same window in the envelope every other list route uses. */
    cJSON *pg = cJSON_CreateObject();
    cJSON_AddNumberToObject(pg, "limit", limit);
    cJSON_AddNumberToObject(pg, "offset", offset);
    cJSON_AddNumberToObject(pg, "total", row_idx);
    cJSON_AddBoolToObject(pg, "has_more", windowed && offset + kept < row_idx);
    cJSON_AddItemToObject(env, "page", pg);
  }
  /* Every vector index (lib/vecindex registry), compact: embedded / eligible
   * / failed / refused / backlog / model / dim / state / last_run. Read from
   * each index's meta table plus a count of its (small) fail table — no scan
   * of a vector table and no request to the embedding server, so it costs a
   * few point reads on a payload that is already 20 MB. A semantic search
   * that answers from 40,000 of 12.9M rows is a coverage fact a client should
   * be able to see without running a search first. */
  cJSON_AddItemToObject(env, "vectorIndexes", vecindex_status_json(db));
  /* The intel full-text index's segmentation version and, while a re-index
   * to a new one runs, its progress (core/fts_schema.h). Two point reads. */
  { cJSON *fi = (cJSON *)fts_index_status_json(db);
    if (fi) cJSON_AddItemToObject(env, "ftsIndex", fi); }
  cJSON_AddStringToObject(env,"timestamp", ts);
  char *js = cJSON_PrintUnformatted(env);
  cJSON_Delete(env);
  return js;
}

/* ── probe ─────────────────────────────────────────────────────────────────
 *
 * The `probe_*` columns and `probe_consent` have been in the schema — and read
 * by status_row() above — since the Node port, but NOTHING in the tree ever
 * wrote them. They were read-only scaffolding: every value was permanently
 * NULL, `probeConsent` permanently 0, and the iOS client's two probe controls
 * called routes that did not exist. This is the writer.
 *
 * WHAT A PROBE IS. One GET of the source's OWN registered endpoint
 * (source_def.url — a compile-time constant, never anything the caller
 * supplies), recording what went out and what came back. It answers "is this
 * source's endpoint reachable, and what does it actually say" without running
 * the collector or writing a single intel row.
 *
 * WHY IT IS NOT AN SSRF PRIMITIVE. The URL is not attacker-influenced: it is
 * looked up from the registry by id, and the fetch goes through
 * http_request(), which applies hostgate's URL check, the protocol pins and
 * the per-hop peer re-check. A caller can choose WHICH registered source to
 * probe, never WHERE the request goes.
 *
 * WHAT IS STORED, AND WHY IT IS SAFE TO SERVE. status_row() exposes
 * probeRequestHeaders and probeResponseBody to any authenticated reader, so a
 * probe must never capture a credential. It does not: the probe deliberately
 * sends NO collector auth headers — only a User-Agent — and that is exactly
 * what gets recorded, so the stored request headers are a constant. The body
 * is a bounded, control-character-scrubbed snippet of a public endpoint's
 * reply.
 *
 * probe_response_headers stays NULL: http_response does not carry them, and a
 * plausible-looking reconstruction would be invented content (house rule 1).
 */
#define PROBE_BODY_MAX   2000
#define PROBE_TIMEOUT_MS 10000
#define PROBE_UA "User-Agent: JapanOSINT/1.0 (source probe; +https://github.com/)"

static char *probe_err(int *st, int code, const char *msg) {
  *st = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *j = cJSON_PrintUnformatted(o); cJSON_Delete(o); return j;
}

/* A bounded, printable snippet. Truncation is disclosed by the caller via
 * `body_truncated`, never silently. */
/* The STORED row says so too: probe_response_body is read later on its own
 * (the source page), where the reply's body_truncated is long gone, so a cut
 * snippet ends with "[truncated: first N of M bytes]". The cut steps back to
 * a UTF-8 lead byte rather than split a character. */
static char *probe_snip(const char *body, size_t len, int *truncated) {
  size_t n = len < PROBE_BODY_MAX ? len : PROBE_BODY_MAX;
  *truncated = (len > n);
  if (*truncated)
    while (n > 0 && ((unsigned char)body[n] & 0xC0) == 0x80) n--;
  char *out = malloc(n + 80);
  if (!out) return NULL;
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char ch = (unsigned char)body[i];
    if (ch == '\n' || ch == '\t') out[o++] = ' ';
    else if (ch < 0x20 || ch == 0x7F) out[o++] = '.';
    else out[o++] = (char)ch;
  }
  out[o] = 0;
  if (*truncated)
    snprintf(out + o, 80, " [truncated: first %zu of %zu bytes]", n, len);
  return out;
}

char *statusapi_set_consent(db_handle *db, const char *id, int consent, int *st) {
  if (!db || !db->h || !id || !*id) return probe_err(st, 400, "source id required");
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "UPDATE sources SET probe_consent=?1 WHERE id=?2", -1, &s, NULL) != SQLITE_OK)
    return probe_err(st, 500, "prepare_failed");
  sqlite3_bind_int(s, 1, consent ? 1 : 0);
  sqlite3_bind_text(s, 2, id, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(s);
  sqlite3_finalize(s);
  if (rc != SQLITE_DONE) return probe_err(st, 500, "consent_update_failed");
  /* changes()==0 means no such source — report that rather than a cheerful ok
   * for a row that does not exist. */
  if (sqlite3_changes(db->h) == 0) return probe_err(st, 404, "not_found");

  *st = 200;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddBoolToObject(o, "probeConsent", consent ? 1 : 0);
  char *j = cJSON_PrintUnformatted(o); cJSON_Delete(o); return j;
}

char *statusapi_probe(db_handle *db, const char *id, int *st) {
  if (!db || !db->h || !id || !*id) return probe_err(st, 400, "source id required");

  const source_def *d = registry_get(id);
  if (!d) return probe_err(st, 404, "no_collector_registered");
  const char *url = d->url;
  if (!url || !*url) return probe_err(st, 400, "source declares no endpoint to probe");
  /* Datasets and internal pods carry an `internal://` url — there is nothing
   * on the network to reach, and pretending otherwise would manufacture a
   * result. */
  if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)
    return probe_err(st, 400, "source endpoint is not an http(s) url");

  const char *hdrs[] = { PROBE_UA, NULL };
  http_client *hc = http_client_new();
  if (!hc) return probe_err(st, 500, "http_client_alloc_failed");
  http_response r = {0};
  int hard = http_request(hc, "GET", url, hdrs, NULL, 0,
                          PROBE_TIMEOUT_MS, 0, &r);
  long code = r.status;
  int truncated = 0;
  char *snip = (r.body && r.body_len) ? probe_snip(r.body, r.body_len, &truncated) : NULL;
  http_response_free(&r);
  http_client_free(hc);

  char now[40]; jo_iso_now(now, sizeof now);

  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "UPDATE sources SET probe_request_url=?1, probe_request_method='GET',"
        " probe_request_headers=?2, probe_response_status=?3,"
        " probe_response_headers=NULL, probe_response_body=?4, probe_kind='http'"
        " WHERE id=?5", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, PROBE_UA, -1, SQLITE_STATIC);
    if (code > 0) sqlite3_bind_int(s, 3, (int)code); else sqlite3_bind_null(s, 3);
    if (snip) sqlite3_bind_text(s, 4, snip, -1, SQLITE_TRANSIENT);
    else      sqlite3_bind_null(s, 4);
    sqlite3_bind_text(s, 5, id, -1, SQLITE_TRANSIENT);
    /* The step result decides what we claim below: a probe that could not be
     * recorded is still a probe that HAPPENED, but the row the client will
     * read next has not moved, and saying "stored" would be a lie. */
    if (sqlite3_step(s) != SQLITE_DONE) {
      fprintf(stderr, "[status] probe of %s ran but could not be stored: %s\n",
              id, sqlite3_errmsg(db->h));
    }
  }
  sqlite3_finalize(s);

  *st = 200;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddStringToObject(o, "probedAt", now);
  cJSON_AddStringToObject(o, "probeRequestUrl", url);
  cJSON_AddStringToObject(o, "probeRequestMethod", "GET");
  cJSON_AddStringToObject(o, "probeRequestHeaders", PROBE_UA);
  cJSON_AddStringToObject(o, "probeKind", "http");
  if (code > 0) cJSON_AddNumberToObject(o, "probeResponseStatus", (double)code);
  else          cJSON_AddNullToObject(o, "probeResponseStatus");
  /* http_response carries no headers, so this is null rather than invented. */
  cJSON_AddNullToObject(o, "probeResponseHeaders");
  if (snip) cJSON_AddStringToObject(o, "probeResponseBody", snip);
  else      cJSON_AddNullToObject(o, "probeResponseBody");
  cJSON_AddBoolToObject(o, "bodyTruncated", truncated);
  cJSON_AddBoolToObject(o, "reachable", (!hard && code > 0));
  if (hard || code == 0)
    cJSON_AddStringToObject(o, "error", "transport_error");
  free(snip);
  char *j = cJSON_PrintUnformatted(o); cJSON_Delete(o); return j;
}
