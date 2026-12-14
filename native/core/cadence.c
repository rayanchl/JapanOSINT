/* core/cadence.c — see cadence.h. */
#include "cadence.h"
#include "static_cadence.h"
#include "../lib/jocore.h"
#include "scheduler.h"         /* sched_is_pod: pods are exempt from the policy */
#include "source_interval.h"   /* a per-source interval outranks the policy */
#include "../source.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "lib/joenv.h"
#include "../lib/jocore.h"

#define CAD_MAX_SEC (366L * 86400L)   /* a year: anything slower is a typo */
/* The compiled default when the database holds no policy and the environment
 * sets none. History: from 2026-10-22 it was ONE system-wide cadence of six
 * hours (the owner's "this interval system should be osint software wide").
 * On 2026-12-06 the owner took two decisions that met in a merge: each row
 * runs at its DECLARED interval with a FLOOR, not a global (ENG-18: the
 * global 6 h forced 36,948 rows that declare weekly and 31,781 that declare
 * daily to run four times a day, about 61 busy workers against the 40 the
 * owner runs), and "make the 6 hours base cadence 24h". The merged default,
 * the owner's choice of 2026-12-09, is that floor at a DAY: a row declared
 * hourly runs daily, one declared weekly or monthly keeps its own slower
 * cadence. Real-time rows (declared under an hour, or transport), pods and
 * static rows stay outside the floor. A row that must be fresher is set from
 * its own page (core/source_interval.h), which outranks this; an operator who
 * wants a global saves global_interval_sec from the Sources page. */
#define CAD_DEFAULT_MIN_SEC 86400L
/* A scheduled row whose DECLARED interval is at or below this is a real-time
 * feed (wolfx-eew 10 s, jma-tsunami 60 s, odpt-train 30 s, ...) and the policy
 * does not apply to it. 0 disables the exemption. A per-source override still
 * outranks it. */
/* CAD_DEFAULT_REALTIME_SEC lives in cadence.h: just under an hour (owner, 2026-11-14). */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static cadence_policy  g_pol;                 /* zeros = declared */
static const char     *g_src = "default";
static char            g_updated_at[32];
static char            g_updated_by[128];
static atomic_uint     g_gen;

static const char *K_GLOBAL = "sched.global_interval_sec";
static const char *K_MIN    = "sched.min_interval_sec";
static const char *K_MAX    = "sched.max_interval_sec";
static const char *K_RT     = "sched.realtime_max_sec";

/* JO_SCHED_REALTIME_MAX_SEC: unset/unparsable = the compiled default, 0 = the
 * exemption switched off. */
static long env_realtime(void) {
  return jo_env_long_strict("JO_SCHED_REALTIME_MAX_SEC", CAD_DEFAULT_REALTIME_SEC, 0, LONG_MAX);
}

static int ensure_table(db_handle *db) {
  return db_exec(db,
    "CREATE TABLE IF NOT EXISTS app_settings("
    " key TEXT PRIMARY KEY, value TEXT NOT NULL,"
    " updated_at TEXT NOT NULL, updated_by TEXT)", NULL);
}

/* read one key; returns 1 and fills *out when present */
static int read_key(db_handle *db, const char *key, long *out, char *at, size_t atn, char *by, size_t byn) {
  sqlite3_stmt *s = NULL; int hit = 0;
  if (sqlite3_prepare_v2(db->h, "SELECT value, updated_at, updated_by FROM app_settings WHERE key=?1", -1, &s, NULL) != SQLITE_OK) return 0;
  sqlite3_bind_text(s, 1, key, -1, SQLITE_STATIC);
  if (sqlite3_step(s) == SQLITE_ROW) {
    const unsigned char *v = sqlite3_column_text(s, 0);
    *out = v ? strtol((const char *)v, NULL, 10) : 0;
    const unsigned char *a = sqlite3_column_text(s, 1), *b = sqlite3_column_text(s, 2);
    if (at && a) snprintf(at, atn, "%s", (const char *)a);
    if (by && b) snprintf(by, byn, "%s", (const char *)b);
    hit = 1;
  }
  sqlite3_finalize(s);
  return hit;
}

static const char *validate(const cadence_policy *p);

void cadence_init(db_handle *db) {
  cadence_policy p = {0, 0, 0, 0}; const char *src = "default";
  char at[32] = {0}, by[128] = {0};
  if (db && ensure_table(db) == 0) {
    int n = 0;
    n += read_key(db, K_GLOBAL, &p.global_sec, at, sizeof at, by, sizeof by);
    n += read_key(db, K_MIN,    &p.min_sec,    at, sizeof at, by, sizeof by);
    n += read_key(db, K_MAX,    &p.max_sec,    at, sizeof at, by, sizeof by);
    /* A policy saved before this key existed has no row for it: that reads as
     * the compiled default (exempt), not as 0 (switched off), because an
     * operator never chose "off" - 0 is only what a PUT of zeros stores. */
    if (!read_key(db, K_RT, &p.realtime_max_sec, at, sizeof at, by, sizeof by))
      p.realtime_max_sec = CAD_DEFAULT_REALTIME_SEC;
    else n++;
    if (n) src = "db";
    /* A row written by an older build or by hand gets the same check a PUT
     * gets: an invalid stored policy is not honoured, the next source is. */
    const char *e = n ? validate(&p) : NULL;
    if (e) {
      fprintf(stderr, "[cadence] ignoring the stored policy (global=%ld min=%ld max=%ld): %s\n", p.global_sec, p.min_sec, p.max_sec, e);
      p = (cadence_policy){0, 0, 0, 0}; src = "default"; at[0] = 0; by[0] = 0;
    }
  }
  if (!strcmp(src, "default")) {
    p.realtime_max_sec = env_realtime();
    p.global_sec = jo_env_long_strict("JO_SCHED_INTERVAL_SEC", 0, 1, LONG_MAX) /* 0 = knob off */;
    p.min_sec    = jo_env_long_strict("JO_SCHED_MIN_INTERVAL_SEC", 0, 1, LONG_MAX) /* 0 = knob off */;
    p.max_sec    = jo_env_long_strict("JO_SCHED_MAX_INTERVAL_SEC", 0, 1, LONG_MAX) /* 0 = knob off */;
    const char *e = validate(&p);
    if (e) {
      fprintf(stderr, "[cadence] ignoring JO_SCHED_*INTERVAL_SEC (global=%ld min=%ld max=%ld): %s\n", p.global_sec, p.min_sec, p.max_sec, e);
      p = (cadence_policy){0, 0, 0, env_realtime()};
    }
    if (p.global_sec || p.min_sec || p.max_sec) src = "env";
    else p.min_sec = CAD_DEFAULT_MIN_SEC;   /* the compiled default: declared, floor 24 h */
  }
  pthread_mutex_lock(&g_mu);
  g_pol = p; g_src = src;
  snprintf(g_updated_at, sizeof g_updated_at, "%s", at);
  snprintf(g_updated_by, sizeof g_updated_by, "%s", by);
  pthread_mutex_unlock(&g_mu);
  if (p.global_sec || p.min_sec || p.max_sec)
    fprintf(stderr, "[cadence] policy from %s: global=%ld min=%ld max=%ld realtime_max=%ld\n", src, p.global_sec, p.min_sec, p.max_sec, p.realtime_max_sec);
}

cadence_policy cadence_get(void) {
  pthread_mutex_lock(&g_mu); cadence_policy p = g_pol; pthread_mutex_unlock(&g_mu);
  return p;
}
const char *cadence_source(void) {
  pthread_mutex_lock(&g_mu); const char *s = g_src; pthread_mutex_unlock(&g_mu);
  return s;
}
unsigned cadence_generation(void) { return atomic_load(&g_gen); }

/* A real-time row: scheduled, and DECLARED at or below the policy's limit. The
 * test is on the declared interval, never on the adaptive measurement, so a
 * feed that merely went quiet is not mistaken for one that must stay fresh. */
static int is_realtime(const cadence_policy *p, long declared) {
  return p->realtime_max_sec > 0 && declared > 0 && declared <= p->realtime_max_sec;
}

/* `base` is the interval the row would run at before the policy (its declared
 * value, or the adaptive measurement); `declared` is what it was authored
 * with. A real-time row runs as it is: outside the policy altogether, global,
 * floor and ceiling (the owner's decision of 2026-11-14). Any other row: a
 * global interval replaces base, else the min/max clamps apply. */
static long apply_row(const cadence_policy *p, long declared, long base) {
  if (base <= 0) return base;
  if (is_realtime(p, declared)) return base;
  if (p->global_sec > 0) return p->global_sec;
  long v = base;
  if (p->min_sec > 0 && v < p->min_sec) v = p->min_sec;
  if (p->max_sec > 0 && v > p->max_sec) v = p->max_sec;
  return v;
}
static long apply(const cadence_policy *p, long declared) { return apply_row(p, declared, declared); }

long cadence_apply(long declared) {
  cadence_policy p = cadence_get();
  return apply(&p, declared);
}
int cadence_is_realtime(long declared) {
  cadence_policy p = cadence_get();
  return is_realtime(&p, declared);
}

/* ONE rule for which rows the policy does not move: a maintenance pod (the
 * explicit kind, never the collector's `_` prefix), a transport source, or a
 * row declaring at or below the policy's realtime_max_sec. */
const char *cadence_exempt_reason(const struct source_def *d) {
  if (!d || d->update_interval_sec <= 0) return NULL;
  if (sched_is_pod(d)) return "pod";
  if (d->category && !strcmp(d->category, "transport")) return "realtime";
  if (cadence_is_realtime(d->update_interval_sec)) return "realtime";
  return NULL;
}

int cadence_row_is_static(const struct source_def *d, long base) {
  if (!d || base < CAD_STATIC_SEC) return 0;
  if (static_cadence_for(d->id, NULL) > 0) return 1;
  return d->adaptive_interval != 0;   /* a measured (or authored) slow feed */
}

long cadence_stable_max(void) {
  long v = jo_env_long_strict("JO_SCHED_STABLE_MAX_SEC", 0, 0, LONG_MAX);
  if (v <= 0) v = 365L * 86400L;
  return v < CAD_STATIC_SEC ? CAD_STATIC_SEC : v;
}

/* A static row runs at its base; only an operator's CEILING moves it. */
static long apply_static(const cadence_policy *p, long base) {
  return p->max_sec > 0 && base > p->max_sec ? p->max_sec : base;
}

long cadence_apply_for(const struct source_def *d, long base) {
  if (base <= 0) return base;
  if (cadence_exempt_reason(d)) return base;
  if (cadence_row_is_static(d, base)) {
    cadence_policy p = cadence_get();
    return apply_static(&p, base);
  }
  return cadence_apply_row(d ? d->update_interval_sec : base, base);
}

const char *cadence_mode_for_def(const struct source_def *d, long base) {
  if (d && cadence_row_is_static(d, base)) {
    cadence_policy p = cadence_get();
    return apply_static(&p, base) != base ? "clamped" : "static";
  }
  return cadence_mode_for_row(d ? d->update_interval_sec : base, base);
}

long cadence_apply_row(long declared, long base) {
  cadence_policy p = cadence_get();
  return apply_row(&p, declared, base);
}

static const char *mode_row(const cadence_policy *p, long declared, long base) {
  if (base <= 0) return "declared";
  if (is_realtime(p, declared)) return "realtime";
  if (p->global_sec > 0) return "global";
  return apply_row(p, declared, base) != base ? "clamped" : "declared";
}
const char *cadence_mode_for(long declared) {
  cadence_policy p = cadence_get();
  return mode_row(&p, declared, declared);
}
const char *cadence_mode_for_row(long declared, long base) {
  cadence_policy p = cadence_get();
  return mode_row(&p, declared, base);
}

static const char *validate(const cadence_policy *p) {
  if (p->global_sec < 0 || p->min_sec < 0 || p->max_sec < 0 || p->realtime_max_sec < 0) return "an interval cannot be negative";
  if (p->realtime_max_sec > CAD_MAX_SEC) return "realtime_max_sec longer than a year is a typo";
  if (p->global_sec > CAD_MAX_SEC || p->min_sec > CAD_MAX_SEC || p->max_sec > CAD_MAX_SEC) return "an interval longer than a year is a typo";
  if (p->global_sec > 0 && p->global_sec < 10) return "global_interval_sec under 10 s would run every scheduled row continuously";
  if (p->max_sec > 0 && p->max_sec < 10) return "max_interval_sec under 10 s would run every scheduled row continuously";
  if (p->min_sec > 0 && p->max_sec > 0 && p->min_sec > p->max_sec) return "min_interval_sec exceeds max_interval_sec";
  return NULL;
}

/* All four keys in ONE statement, which SQLite applies atomically. The old
 * BEGIN / four upserts / COMMIT ran on the shared loop handle (g_db), so a
 * busy writer elsewhere left the handle inside an open transaction that the
 * next loop-side statement then joined. */
static int write_policy(db_handle *db, const cadence_policy *p, const char *at,
                        const char *who) {
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "INSERT INTO app_settings(key,value,updated_at,updated_by) VALUES"
        " (?1,?2,?9,?10),(?3,?4,?9,?10),(?5,?6,?9,?10),(?7,?8,?9,?10) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at, updated_by=excluded.updated_by",
        -1, &s, NULL) != SQLITE_OK) return -1;
  const char *keys[4] = { K_GLOBAL, K_MIN, K_MAX, K_RT };
  long vals[4] = { p->global_sec, p->min_sec, p->max_sec, p->realtime_max_sec };
  for (int i = 0; i < 4; i++) {
    char buf[32]; snprintf(buf, sizeof buf, "%ld", vals[i]);
    sqlite3_bind_text(s, 1 + 2 * i, keys[i], -1, SQLITE_STATIC);
    sqlite3_bind_text(s, 2 + 2 * i, buf, -1, SQLITE_TRANSIENT);
  }
  sqlite3_bind_text(s, 9, at, -1, SQLITE_STATIC);
  if (who && *who) sqlite3_bind_text(s, 10, who, -1, SQLITE_STATIC); else sqlite3_bind_null(s, 10);
  int rc = sqlite3_step(s) == SQLITE_DONE ? 0 : -1;
  sqlite3_finalize(s);
  return rc;
}

/* `who` is the operator's user ID (never an email: this lands in a settings
 * row, the reply's updated_by and the log). */
int cadence_set(db_handle *db, const cadence_policy *p, const char *who, const char **err) {
  const char *e = validate(p);
  if (e) { if (err) *err = e; return -1; }
  if (!db || ensure_table(db) != 0) { if (err) *err = "settings table unavailable"; return -1; }
  char at[32]; jo_iso_now_s(at, sizeof at);
  if (write_policy(db, p, at, who) != 0) {
    if (err) *err = "could not persist the policy";
    return -1;
  }
  pthread_mutex_lock(&g_mu);
  g_pol = *p; g_src = "db";
  snprintf(g_updated_at, sizeof g_updated_at, "%s", at);
  snprintf(g_updated_by, sizeof g_updated_by, "%s", who ? who : "");
  pthread_mutex_unlock(&g_mu);
  atomic_fetch_add(&g_gen, 1);
  fprintf(stderr, "[cadence] policy set by %s: global=%ld min=%ld max=%ld realtime_max=%ld\n", who && *who ? who : "?", p->global_sec, p->min_sec, p->max_sec, p->realtime_max_sec);
  return 0;
}

static int take(cJSON *j, const char *k, long *out, const char **err) {
  cJSON *v = cJSON_GetObjectItemCaseSensitive(j, k);
  if (!v || cJSON_IsNull(v)) return 0;
  if (!cJSON_IsNumber(v)) { if (err) *err = "intervals are numbers of seconds"; return -1; }
  /* Range first (NaN fails both comparisons, 1e999 parses to inf), so the
   * cast below is defined; then a fraction is refused, not truncated to 0. */
  double x = v->valuedouble;
  if (!(x >= -(double)CAD_MAX_SEC && x <= (double)CAD_MAX_SEC)) { if (err) *err = "an interval is out of range: at most a year of seconds"; return -1; }
  if ((double)(long)x != x) { if (err) *err = "intervals are whole numbers of seconds"; return -1; }
  *out = (long)x;
  return 0;
}

int cadence_parse(const char *json, const cadence_policy *base, cadence_policy *out, const char **err) {
  cJSON *j = json ? cJSON_Parse(json) : NULL;
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); if (err) *err = "body must be a JSON object"; return -1; }
  cadence_policy p = base ? *base : (cadence_policy){0, 0, 0, CAD_DEFAULT_REALTIME_SEC};
  int rc = take(j, "global_interval_sec", &p.global_sec, err) | take(j, "min_interval_sec", &p.min_sec, err) |
           take(j, "max_interval_sec", &p.max_sec, err) | take(j, "realtime_max_sec", &p.realtime_max_sec, err);
  cJSON_Delete(j);
  if (rc) return -1;
  *out = p;
  return 0;
}

static cJSON *estimate_cached(const cadence_policy *p);

char *cadence_json(db_handle *db) {
  (void)db;
  cadence_policy p = cadence_get();
  cJSON *o = cJSON_CreateObject();
  cJSON *pj = cJSON_CreateObject();
  cJSON_AddNumberToObject(pj, "global_interval_sec", (double)p.global_sec);
  cJSON_AddNumberToObject(pj, "min_interval_sec", (double)p.min_sec);
  cJSON_AddNumberToObject(pj, "max_interval_sec", (double)p.max_sec);
  cJSON_AddNumberToObject(pj, "realtime_max_sec", (double)p.realtime_max_sec);
  cJSON_AddNumberToObject(pj, "realtime_below_sec", (double)(p.realtime_max_sec + 1));
  cJSON_AddStringToObject(pj, "mode", p.global_sec > 0 ? "global" : (p.min_sec > 0 || p.max_sec > 0) ? "clamped" : "declared");
  cJSON_AddItemToObject(o, "policy", pj);
  pthread_mutex_lock(&g_mu);
  cJSON_AddStringToObject(o, "source", g_src);
  if (g_updated_at[0]) cJSON_AddStringToObject(o, "updated_at", g_updated_at); else cJSON_AddNullToObject(o, "updated_at");
  if (g_updated_by[0]) cJSON_AddStringToObject(o, "updated_by", g_updated_by); else cJSON_AddNullToObject(o, "updated_by");
  pthread_mutex_unlock(&g_mu);
  cJSON *est = estimate_cached(&p);
  if (est) cJSON_AddItemToObject(o, "estimate", est);
  else     cJSON_AddNullToObject(o, "estimate");
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js ? js : strdup("{\"error\":\"out_of_memory\"}");
}

/* What the policy costs, measured over the registry. The walk visits every
 * registered row (255k) and this route answers on the event loop, so the
 * result is kept per (policy generation, per-source interval generation):
 * the only inputs that change while the process lives (the registry and the
 * static cadence table are compiled in). */
static cJSON *estimate_build(const cadence_policy *pp) {
  cadence_policy p = *pp;
  const source_def **a = registry_all(); int n = registry_count();
  long rows = 0, rt_rows = 0, exempt_rows = 0, static_rows = 0;
  double decl = 0, eff = 0, exempt_rpd = 0;
  long fastest = 0, slowest = 0;
  for (int i = 0; i < n; i++) {
    long d = a[i]->update_interval_sec;
    if (d <= 0) continue;
    /* as sched_row_interval composes it, minus the one input that needs a
     * per-row DB read (the adaptive measurement): a per-source interval, else
     * the exemption the scheduler applies (cadence_exempt_reason: a pod or a
     * realtime row runs as declared), else the policy */
    long ov = source_interval_for(a[i]->id);
    int ex = ov <= 0 && cadence_exempt_reason(a[i]) != NULL;
    long sc = static_cadence_for(a[i]->id, NULL);
    long b = sc > d ? sc : d;            /* the classified base, as sched_row_base */
    int st = ov <= 0 && !ex && cadence_row_is_static(a[i], b);
    long e = ov > 0 ? ov : ex ? d : st ? apply_static(&p, b) : apply(&p, d);
    if (ex) { exempt_rows++; exempt_rpd += 86400.0 / (double)d; }
    if (st) static_rows++;
    if (ov <= 0 && !sched_is_pod(a[i]) && is_realtime(&p, d)) rt_rows++;
    rows++; decl += 86400.0 / (double)d; eff += 86400.0 / (double)e;
    if (!fastest || e < fastest) fastest = e;
    if (e > slowest) slowest = e;
  }
  cJSON *est = cJSON_CreateObject();
  cJSON_AddNumberToObject(est, "scheduled_rows", (double)rows);
  cJSON_AddNumberToObject(est, "realtime_exempt_rows", (double)rt_rows);
  cJSON_AddNumberToObject(est, "runs_per_day_declared", (double)(long)(decl + 0.5));
  cJSON_AddNumberToObject(est, "runs_per_day_effective", (double)(long)(eff + 0.5));
  cJSON_AddNumberToObject(est, "fastest_effective_sec", (double)fastest);
  cJSON_AddNumberToObject(est, "slowest_effective_sec", (double)slowest);
  cJSON_AddNumberToObject(est, "exempt_rows", (double)exempt_rows);
  cJSON_AddNumberToObject(est, "exempt_runs_per_day", (double)(long)(exempt_rpd + 0.5));
  cJSON_AddNumberToObject(est, "static_rows", (double)static_rows);
  cJSON_AddStringToObject(est, "basis", "every scheduled row's declared interval with the policy applied, except rows with a per-source interval (that interval), real-time rows (a transport source, or declared at or below realtime_max_sec: outside the policy, as declared), maintenance pods (exempt: as declared) and static rows (core/static_cadence.def: their classified interval, only a ceiling moves it); pivots excluded; adaptive re-measurement, the stability stretch, cycles in progress, backoff and quarantine not counted");
  return est;
}

static pthread_mutex_t g_est_mu = PTHREAD_MUTEX_INITIALIZER;
static char *g_est_json;             /* printed estimate for the keys below */
static unsigned g_est_cgen, g_est_igen;
static cadence_policy g_est_pol;

static cJSON *estimate_cached(const cadence_policy *p) {
  unsigned cg = cadence_generation(), ig = source_interval_generation();
  pthread_mutex_lock(&g_est_mu);
  if (g_est_json && g_est_cgen == cg && g_est_igen == ig &&
      !memcmp(&g_est_pol, p, sizeof *p)) {
    cJSON *hit = cJSON_Parse(g_est_json);
    pthread_mutex_unlock(&g_est_mu);
    if (hit) return hit;
  } else {
    pthread_mutex_unlock(&g_est_mu);
  }
  cJSON *est = estimate_build(p);
  char *s = est ? cJSON_PrintUnformatted(est) : NULL;
  if (s) {
    pthread_mutex_lock(&g_est_mu);
    free(g_est_json);
    g_est_json = s;
    g_est_cgen = cg; g_est_igen = ig; g_est_pol = *p;
    pthread_mutex_unlock(&g_est_mu);
  }
  return est;
}
