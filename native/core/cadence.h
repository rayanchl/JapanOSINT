/* core/cadence.h — ONE system-wide collection cadence policy.
 *
 * Every source declares its own `update_interval_sec` (measured when it was
 * authored: 60 s for an earthquake feed, a week for a statistical bulk file).
 * The policy sits ABOVE those declarations and is the operator's: a single
 * global interval that every scheduled row runs at, or a floor and a ceiling
 * the declared values are clamped into, or nothing (each row as declared).
 * Entity pivots (interval 0) are never touched — they run when asked.
 *
 * Stored in app_settings (one row per key) so it survives restarts and is
 * editable from the Sources page; JO_SCHED_INTERVAL_SEC /
 * JO_SCHED_MIN_INTERVAL_SEC / JO_SCHED_MAX_INTERVAL_SEC bootstrap it when the
 * database holds no policy; and when neither says anything the COMPILED
 * default is each row's declared interval with a FLOOR of a day
 * (CAD_DEFAULT_MIN_SEC in cadence.c: the owner's decisions of 2026-12-06,
 * merged 2026-12-09; a global six hours from 2026-10-22 until then). Saving
 * zeros removes the floor; saving a global interval brings one cadence for
 * every row back. The scheduler reads cadence_apply() for every
 * row, so a change takes effect without a restart: a row whose next due time
 * is further away than the new interval is pulled in to now + interval.
 * The declared value stays as data — the source pages show both. */
#ifndef JO_CADENCE_H
#define JO_CADENCE_H
#include "db.h"

typedef struct {
  long global_sec;   /* >0: every scheduled row runs at this interval */
  long min_sec;      /* >0: no scheduled row runs more often than this */
  long max_sec;      /* >0: no scheduled row runs less often than this */
  long realtime_max_sec; /* >0: a row DECLARED at or below this is exempt from
                          * global_sec (min/max still clamp it); 0 = no exemption.
                          * Compiled default CAD_DEFAULT_REALTIME_SEC (under an hour). */
} cadence_policy;

/* Load the policy from the database (creating app_settings if it is missing),
 * else from the environment, else the compiled default (declared, floor 24 h). Safe to
 * call more than once. */
void cadence_init(db_handle *db);

/* The interval the scheduler uses for a row declaring `declared`. <= 0 (an
 * entity pivot or a pod that is not scheduled) is returned unchanged. */
long cadence_apply(long declared);

/* The same for a row whose pre-policy interval `base` can differ from what it
 * declared (an adaptive row's freshness measurement). The real-time exemption
 * is decided on `declared`, never on the measurement; the result is `base`
 * for an exempt row, else `base` clamped, else the global. */
long cadence_apply_row(long declared, long base);

/* REAL-TIME FEEDS ARE NOT THE POLICY'S (the owner's decisions of 2026-11-14).
 * ONE rule, ONE knob: a row DECLARED at or below the policy's
 * `realtime_max_sec` (sched.realtime_max_sec / JO_SCHED_REALTIME_MAX_SEC;
 * compiled default CAD_DEFAULT_REALTIME_SEC = just under an hour, 0 switches
 * the exemption off) exists to be current - earthquake early warning (10 s),
 * JMA tsunami and intensity (60 s), train and aircraft positions (30-120 s) -
 * and a fleet-wide cadence would turn it into a reading a day old. It
 * runs as declared under ANY policy: global, floor or ceiling. To change one
 * row, set its own interval from its page, which outranks everything. */
#define CAD_REALTIME_BELOW_SEC 3600L
#define CAD_DEFAULT_REALTIME_SEC (CAD_REALTIME_BELOW_SEC - 1)
/* Declared at or below the policy's realtime_max_sec (a bare interval: no
 * category is known here, so a transport row is seen only through
 * cadence_exempt_reason). */
int cadence_is_realtime(long declared);

/* "declared" | "global" | "clamped" | "realtime" for a row declaring `declared`
 * ("realtime" = the row is exempt from the policy and runs as declared). */
const char *cadence_mode_for(long declared);
const char *cadence_mode_for_row(long declared, long base);
/* The same for one ROW, which can also read "static" (see below). */
struct source_def;
const char *cadence_mode_for_def(const struct source_def *d, long base);

/* WHICH rows the policy does not move (2026-11-14, the owner's decision "let
 * all transport or live-needing sources be real time"). Two kinds run at their
 * OWN cadence — the declared interval, or the measured one for an adaptive
 * row — whatever the system-wide policy says:
 *   "pod"      a maintenance pod (sched_is_pod: the explicit kind, never the
 *              collector's `_` prefix): it asks no upstream (2026-11-07);
 *   "realtime" a transport source (category "transport"), or any source
 *              declaring an interval at or below the policy's realtime_max_sec
 *              (default just under an hour) — its author
 *              measured minute-scale data (vehicle positions, webcams, grid
 *              telemetry, quake and warning feeds), which a six-hour policy
 *              turns into a stale snapshot.
 * NULL for every other row. An operator's per-source interval still outranks
 * both (core/source_interval.h). Measured over the registry when it shipped:
 * 2,239 transport rows (2,006 of them declare LONGER than six hours — static
 * timetables, which now run less often, as declared) and 1,024 rows declaring
 * under an hour; together about +122,000 runs a day on 345,000. */
struct source_def;
const char *cadence_exempt_reason(const struct source_def *d);

/* STATIC ROWS ARE READ SLOWER THAN THE POLICY (2026-12-06, the owner: "let
 * them be pulled once a month or a year even"). Until then the compiled 6 h
 * global ran every row at six hours WHATEVER it declared — 38,522 rows
 * declaring a week or a month, and every adaptive feed whose newest item was
 * a year old, were read four times a day. A row is static when
 *   - it is in core/static_cadence.def (tools/static_cadence_sweep.py: a
 *     registry, a reference layer, a catalogue, a quiet weekly declaration), or
 *   - it is adaptive and its MEASURED base is a week or slower (its newest
 *     stored item is more than a year old: sched_freshness_bucket);
 * and its base is at least CAD_STATIC_SEC. Such a row runs at its base; an
 * operator's ceiling (max_sec) still holds it, a global or a floor does not
 * speed it up. Every other row is governed by the policy as before. */
#define CAD_STATIC_SEC 604800L
int cadence_row_is_static(const struct source_def *d, long base);
/* How far the stability measure may stretch a static row whose complete reads
 * keep changing nothing (sched_stable_stretch): $JO_SCHED_STABLE_MAX_SEC,
 * default a year, never below CAD_STATIC_SEC. */
long cadence_stable_max(void);

/* The policy applied to THIS row's base interval (declared, or measured for
 * an adaptive row): `base` unchanged for an exempt row, the static rule above
 * for a static row, cadence_apply(base) otherwise. Every reader that shows or uses "the interval under policy"
 * calls this, so a page cannot show a policy figure the scheduler ignores. */
long cadence_apply_for(const struct source_def *d, long base);

cadence_policy cadence_get(void);
/* Where the current policy came from: "db" | "env" | "default". */
const char *cadence_source(void);
/* Increments on every successful cadence_set; the scheduler re-plans on change. */
unsigned cadence_generation(void);

/* Validate and persist a policy. Returns 0, or -1 with *err naming the
 * rejected field (a static string). who may be NULL. */
int cadence_set(db_handle *db, const cadence_policy *p, const char *who, const char **err);

/* Parse {"global_interval_sec":N,"min_interval_sec":N,"max_interval_sec":N,"realtime_max_sec":N}
 * onto `base` (fields absent from the body keep base's value). Returns 0 or
 * -1 with *err set. */
int cadence_parse(const char *json, const cadence_policy *base, cadence_policy *out, const char **err);

/* The policy, its provenance and what it costs: the registry's scheduled
 * rows, runs/day as declared and runs/day under the policy — per-source
 * intervals honoured, realtime rows and maintenance pods exempt, as the
 * scheduler runs them (exempt_rows / exempt_runs_per_day count them);
 * the adaptive measurement and health backoff are per-row state and are not
 * counted. Malloc'd JSON. */
char *cadence_json(db_handle *db);

#endif
