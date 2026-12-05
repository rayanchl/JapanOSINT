/* lib/joclock.h — the two millisecond clocks, in one place.
 *
 * jo_mono_ms()  CLOCK_MONOTONIC: for intervals, timeouts and pacing. It does
 *               not jump when the wall clock is set.
 * jo_wall_ms()  the wall clock: for a timestamp that is stored or compared
 *               with one that was.
 *
 * Nine files each carried a private copy (mono_ms / now_ms), and the name
 * now_ms meant the monotonic clock in four of them and the wall clock in
 * three. Pick by what the value is FOR, not by the name it used to have. */
#ifndef JO_CLOCK_H
#define JO_CLOCK_H
#include <sys/time.h>
#include <stdio.h>
#include <time.h>

static inline long long jo_mono_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000LL + t.tv_nsec / 1000000LL;
}

static inline long long jo_wall_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}
/* ISO-8601 UTC timestamps: ONE implementation for the two shapes the tree
 * stores (2026-11-07: core/ held 24 private iso_now/now_iso copies).
 *
 *   ms  >= 0   "YYYY-MM-DDTHH:MM:SS.mmmZ"   (Node's toISOString; 24 chars)
 *   ms  <  0   "YYYY-MM-DDTHH:MM:SSZ"       (20 chars)
 *
 * The two shapes are NOT interchangeable: a stored timestamp's spelling is
 * part of the data, and the two sort differently as strings ('.' < 'Z'), so
 * each caller keeps the shape it always wrote. The %0Nd widths are minimums,
 * not caps: to -Wformat-truncation `tm_year + 1900` is a plain int worth up
 * to 11 characters, so the fixed stamp "may be truncated"; the modulos are
 * identity for every value gmtime_r can return and make the length provable.
 * On a gmtime_r failure (impossible in practice) it writes "" rather than a
 * plausible time. */
static inline void jo_iso_fmt(time_t sec, int ms, char *o, size_t n) {
  struct tm tm;
  if (!o || !n) return;
  if (!gmtime_r(&sec, &tm)) { o[0] = 0; return; }
  if (ms >= 0)
    snprintf(o, n, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u,
             (unsigned)tm.tm_min % 100u, (unsigned)tm.tm_sec % 100u,
             (unsigned)ms % 1000u);
  else
    snprintf(o, n, "%04u-%02u-%02uT%02u:%02u:%02uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u,
             (unsigned)tm.tm_min % 100u, (unsigned)tm.tm_sec % 100u);
}

/* "now", milliseconds — the shape core/intel.c stores in fetched_at. */
static inline void jo_iso_now_ms(char *o, size_t n) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  jo_iso_fmt(tv.tv_sec, (int)(tv.tv_usec / 1000), o, n);
}

/* ---- the other formats core/ wrote with private copies (ARC-05) ----------
 * jo_iso_now() above is the millisecond form. Seven more files in core/ kept a
 * private helper because they write a DIFFERENT shape, and the shape is part of
 * what they store or compare, so each is a named variant here rather than a
 * flag. Output is byte-identical to the copies they replace (pinned by
 * tests/unit/test_jocore_time.c). Every field is reduced to its printed width
 * for the same -Wformat-truncation reason as jo_iso_now.
 *
 *   jo_iso_now_s     2026-11-23T04:05:06Z          seconds, no fraction
 *   jo_iso_now_ms0   2026-11-23T04:05:06.000Z      the milliseconds written as
 *                                                  zeros (image/entity vec)
 *   jo_sql_now       2026-11-23 04:05:06           datetime('now') shape, which
 *                                                  evidence.c hashes and stores
 * All three read the wall clock with time(); on the impossible gmtime failure
 * they write an empty string rather than a date assembled from the stack. */
static inline void jo_fmt_utc_(char *o, size_t n, int sep, const char *frac) {
  if (!o || n == 0) return;
  o[0] = 0;
  time_t t = time(NULL);
  struct tm tm;
  if (gmtime_r(&t, &tm) == NULL) return;
  snprintf(o, n, "%04u-%02u-%02u%c%02u:%02u:%02u%s",
           (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
           (unsigned)tm.tm_mday % 100u, sep, (unsigned)tm.tm_hour % 100u,
           (unsigned)tm.tm_min % 100u, (unsigned)tm.tm_sec % 100u, frac);
}
static inline void jo_iso_now_s(char *o, size_t n)   { jo_fmt_utc_(o, n, 'T', "Z"); }
static inline void jo_iso_now_ms0(char *o, size_t n) { jo_fmt_utc_(o, n, 'T', ".000Z"); }
static inline void jo_sql_now(char *o, size_t n)     { jo_fmt_utc_(o, n, ' ', ""); }


/* "now", whole seconds. */
static inline void jo_iso_now_sec(char *o, size_t n) {
  jo_iso_fmt(time(NULL), -1, o, n);
}

/* The original name, kept for the collectors that call it: same shape. */
static inline void jo_iso_now(char *o, size_t n) { jo_iso_now_ms(o, n); }

/* Epoch seconds -> "YYYY-MM-DDTHH:MM:SSZ" (UTC): the one formatter for stored
 * ISO timestamps; tools/lint_clock.py fails a private copy. */
static inline void jo_iso_epoch_s(time_t sec, char *o, size_t n) { jo_iso_fmt(sec, -1, o, n); }
#endif
