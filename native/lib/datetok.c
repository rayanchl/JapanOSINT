/* lib/datetok.c -- see datetok.h. */
#include "datetok.h"
#include "joclock.h"
#include <time.h>
#include <ctype.h>
#include <limits.h>   /* LONG_MAX: an {ago:N<unit>} too large saturates */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Civil-date arithmetic by day number (H. Hinnant's days_from_civil), not
 * timegm(): it is not in C99, and every host must render the same date. */
static long dt_days_from_civil(long y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
static void dt_civil_from_days(long z, long *y, int *m, int *d) {
  z += 719468;
  long era = (z >= 0 ? z : z - 146096) / 146097;
  long doe = z - era * 146097;
  long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  long mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = yoe + era * 400 + (*m <= 2);
}
static int dt_month_days(long y, int m) {
  static const int D[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return D[m - 1];
}

/* Move day number `days` by `amount` units ('d' 'w' 'm' 'y'). Calendar months
 * clamp to the last day: March 31 minus one month is February 28/29. */
static long dt_shift_days(long days, long amount, char unit) {
  if (unit == 'm' || unit == 'y') {
    long y; int m, d;
    dt_civil_from_days(days, &y, &m, &d);
    long mm = (long)(m - 1) + (unit == 'y' ? amount * 12 : amount);
    y += mm >= 0 ? mm / 12 : (mm - 11) / 12;
    m = (int)(((mm % 12) + 12) % 12) + 1;
    if (d > dt_month_days(y, m)) d = dt_month_days(y, m);
    return dt_days_from_civil(y, m, d);
  }
  return days + (unit == 'w' ? amount * 7 : amount);
}

/* `spec` is the token body without braces: "date", "date-1d", "date+2w:%Y%m%d",
 * "date-3m", "date:@ms". Returns 1 and fills `out`, or 0 when spec is not a
 * well-formed date token (it is then left verbatim, like any unknown token). */
int datetok_render(const char *spec, size_t n, time_t now_in, int tz_min,
                   int shift, char shift_unit, char *out, size_t cap) {
  if (n < 4 || strncmp(spec, "date", 4)) return 0;
  size_t i = 4;
  long amount = 0; char unit = 'd';
  if (i < n && (spec[i] == '+' || spec[i] == '-')) {
    int sign = spec[i++] == '-' ? -1 : 1;
    if (i >= n || !isdigit((unsigned char)spec[i])) return 0;
    /* 7 digits at most: more is no real shift and would overflow `amount`
     * (and amount*12 / amount*7 below). The token is then left verbatim. */
    int nd = 0;
    while (i < n && isdigit((unsigned char)spec[i])) {
      if (++nd > 7) return 0;
      amount = amount * 10 + (spec[i++] - '0');
    }
    if (i < n && strchr("dwmy", spec[i])) unit = spec[i++];
    amount *= sign;
  }
  char fmt[96] = "%Y-%m-%d";
  long sfx_days = 0;
  if (i < n) {
    if (spec[i] != ':' || n - i - 1 == 0 || n - i - 1 >= sizeof fmt) return 0;
    memcpy(fmt, spec + i + 1, n - i - 1);
    fmt[n - i - 1] = 0;
    /* The second spelling of a day offset, {date:FORMAT:+N} / {date:FORMAT:-N},
     * which the engine shipped first (hp_date_token on main): the text after
     * the LAST ':' is a day offset when it is a SIGNED integer of 1-5 digits.
     * The sign is required: an unsigned tail is part of the format, or
     * {date:%Y-%m-%dT00:00:00} would lose its ":00" as "offset 0" (no row in
     * the tree wrote an unsigned offset when this was tightened). Both
     * spellings render through this one function. */
    char *colon = strrchr(fmt, ':');
    if (colon && (colon[1] == '+' || colon[1] == '-')) {
      const char *d = colon + 2;
      int digits = 0;
      while (isdigit((unsigned char)d[digits])) digits++;
      if (digits > 0 && digits <= 5 && d[digits] == 0) {
        sfx_days = strtol(colon + 1, NULL, 10);
        *colon = 0;
      }
    }
    if (!fmt[0]) return 0;
  }
  time_t now = now_in ? now_in : time(NULL);
  long long t = (long long)now + (long long)tz_min * 60;
  long days = (long)(t >= 0 ? t / 86400 : (t - 86399) / 86400);
  long secs = (long)(t - (long long)days * 86400);
  long y; int m, d;
  days = dt_shift_days(days, amount, unit);
  days += sfx_days;
  if (shift)
    days = dt_shift_days(days, -(long)shift, shift_unit ? shift_unit : 'd');
  dt_civil_from_days(days, &y, &m, &d);
  if (!strcmp(fmt, "@s") || !strcmp(fmt, "@ms")) {
    long long ep = (long long)days * 86400 + secs - (long long)tz_min * 60;
    snprintf(out, cap, "%lld", fmt[2] ? ep * 1000 : ep);
    return 1;
  }
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  tm.tm_year = (int)(y - 1900); tm.tm_mon = m - 1; tm.tm_mday = d;
  tm.tm_hour = (int)(secs / 3600); tm.tm_min = (int)(secs / 60 % 60);
  tm.tm_sec = (int)(secs % 60);
  tm.tm_wday = (int)(((days % 7) + 11) % 7);       /* 1970-01-01 was a Thursday */
  tm.tm_yday = (int)(days - dt_days_from_civil(y, 1, 1));
  if (!strftime(out, cap, fmt, &tm)) return 0;
  return 1;
}

/* {ago:<seconds>}: RFC 3339 UTC of (now - seconds), clamped at 0 — the "since
 * this instant" cursor of an append-only feed (the Go module index). Always
 * UTC: the trailing Z says so, whatever the row's tz_minutes. */
static int datetok_ago(const char *spec, size_t n, time_t now_in, char *out, size_t cap) {
  if (n < 5 || strncmp(spec, "ago:", 4)) return 0;
  char num[24];
  size_t k = n - 4 < sizeof num - 1 ? n - 4 : sizeof num - 1;
  memcpy(num, spec + 4, k); num[k] = 0;
  /* A unit suffix is honoured — s, m, h, d, w — and any other tail is not a
   * token: it is left verbatim (return 0) so the typo shows in the logged URL.
   * strtol alone read "{ago:7d}" as 7 SECONDS and "{ago:x}" as now, a window
   * of the wrong size with nothing to say so (audit #51). */
  char *end = NULL;
  long secs = strtol(num, &end, 10);
  if (!end || end == num) return 0;
  long mult = 1;
  if (*end) {
    if (end[1]) return 0;
    switch (*end) {
      case 's': mult = 1; break;
      case 'm': mult = 60; break;
      case 'h': mult = 3600; break;
      case 'd': mult = 86400; break;
      case 'w': mult = 604800; break;
      default:  return 0;
    }
  }
  if (secs < 0) secs = 0;
  if (mult > 1 && secs > LONG_MAX / mult) secs = LONG_MAX;
  else secs *= mult;
  time_t t = now_in ? now_in : time(NULL);
  t = (long long)secs >= (long long)t ? 0 : t - (time_t)secs;   /* never before 1970 */
  if (cap < 21) return 0;               /* "YYYY-MM-DDTHH:MM:SSZ" + NUL */
  jo_iso_fmt(t, -1, out, cap);
  return out[0] != 0;
}

/* {epoch}, {epoch-7d}, {epoch+6h}, {epoch-1w:ms}: Unix epoch seconds (or
 * milliseconds with `:ms`) of now shifted by N hours/days/weeks (unit h, d or
 * w; none = days, as {date-7} reads). For an upstream whose window is two
 * epoch instants -- IODA's from=/until= -- which {date} cannot spell without
 * a strftime round-trip. Pure second arithmetic, always UTC (an instant has
 * no timezone), never stepped by date_back. Months/years are refused: they
 * are not a fixed number of seconds, and {date-1m:@s} already exists for a
 * calendar shift. Malformed -> 0, the token is left verbatim. */
int datetok_epoch(const char *spec, size_t n, time_t now_in, char *out, size_t cap) {
  if (n < 5 || strncmp(spec, "epoch", 5)) return 0;
  size_t i = 5;
  long long amount = 0, unit = 86400;
  if (i < n && (spec[i] == '+' || spec[i] == '-')) {
    int sign = spec[i++] == '-' ? -1 : 1;
    if (i >= n || !isdigit((unsigned char)spec[i])) return 0;
    int nd = 0;
    while (i < n && isdigit((unsigned char)spec[i])) {
      if (++nd > 7) return 0;
      amount = amount * 10 + (spec[i++] - '0');
    }
    if (i < n && strchr("hdw", spec[i])) {
      unit = spec[i] == 'h' ? 3600 : spec[i] == 'w' ? 604800 : 86400;
      i++;
    }
    amount *= sign;
  }
  int ms = 0;
  if (i < n) {
    if (n - i == 3 && !strncmp(spec + i, ":ms", 3)) ms = 1;
    else if (!(n - i == 2 && !strncmp(spec + i, ":s", 2))) return 0;
  }
  long long t = (long long)(now_in ? now_in : time(NULL)) + amount * unit;
  if (t < 0) t = 0;                                    /* never before 1970 */
  int w = snprintf(out, cap, "%lld", ms ? t * 1000 : t);
  return w > 0 && (size_t)w < cap;
}

int datetok_render_any(const char *spec, size_t n, time_t now_in, int tz_min,
                       int shift, char shift_unit, char *out, size_t cap) {
  if (n >= 4 && !strncmp(spec, "ago:", 4)) return datetok_ago(spec, n, now_in, out, cap);
  /* {quarter}: 1-4, the calendar quarter of the same day {date} renders (same
   * timezone, same date_back shift), so `{date:%Y}/QTR{quarter}` is always one
   * consistent quarter — SEC's daily-index/<year>/QTR<n>/ layout. */
  if (n == 7 && !strncmp(spec, "quarter", 7)) {
    char mb[8];
    if (!datetok_render("date:%m", 7, now_in, tz_min, shift, shift_unit, mb, sizeof mb))
      return 0;
    int m = atoi(mb);
    if (m < 1 || m > 12 || cap < 2) return 0;
    out[0] = (char)('0' + (m - 1) / 3 + 1);
    out[1] = 0;
    return 1;
  }
  if (n >= 5 && !strncmp(spec, "epoch", 5)) return datetok_epoch(spec, n, now_in, out, cap);
  return datetok_render(spec, n, now_in, tz_min, shift, shift_unit, out, cap);
}

int datetok_present(const char *s) {
  for (const char *p = s ? strstr(s, "{date") : NULL; p; p = strstr(p + 1, "{date"))
    if (p[5] && strchr("}+-:", p[5])) return 1;   /* strchr matches the NUL too */
  return 0;
}

int datetok_epoch_present(const char *s) {
  for (const char *p = s ? strstr(s, "{epoch") : NULL; p; p = strstr(p + 1, "{epoch"))
    if (p[6] && strchr("}+-:", p[6])) return 1;
  return 0;
}

int datetok_moving_present(const char *s) {
  return datetok_present(s) || datetok_epoch_present(s) ||
         (s && (strstr(s, "{ago:") || strstr(s, "{quarter}")));
}


char *datetok_expand(const char *tmpl, time_t now_in, int tz_min,
                     int shift, char shift_unit) {
  if (!tmpl || !datetok_moving_present(tmpl)) return NULL;
  size_t cap = strlen(tmpl) + 256, len = 0;
  char *out = malloc(cap);
  if (!out) return NULL;
  for (const char *p = tmpl; *p; ) {
    char dbuf[128];
    const char *close = (*p == '{' && ((!strncmp(p + 1, "date", 4) && p[5] && strchr("}+-:", p[5])) ||
                                       (!strncmp(p + 1, "epoch", 5) && p[6] && strchr("}+-:", p[6])) ||
                                       !strncmp(p + 1, "ago:", 4) ||
                                       !strncmp(p + 1, "quarter}", 8)))
                        ? strchr(p, '}') : NULL;
    /* A '{' inside the body means THIS token was never closed and the '}'
     * belongs to the next one ("{date:%Y&b={q}"): leave it verbatim. */
    if (close && close - p < 112 && !memchr(p + 1, '{', (size_t)(close - p - 1)) &&
        datetok_render_any(p + 1, (size_t)(close - p - 1), now_in, tz_min, shift,
                           shift_unit, dbuf, sizeof dbuf)) {
      size_t dl = strlen(dbuf);
      if (len + dl + 1 > cap) {
        char *n = realloc(out, cap = (len + dl + 1) * 2);
        if (!n) { free(out); return NULL; }
        out = n;
      }
      memcpy(out + len, dbuf, dl); len += dl;
      p = close + 1;
      continue;
    }
    if (len + 2 > cap) {
      char *n = realloc(out, cap *= 2);
      if (!n) { free(out); return NULL; }
      out = n;
    }
    out[len++] = *p++;
  }
  out[len] = 0;
  return out;
}

/* ── whole-DAY arithmetic (datetok.h): the same civil-date helpers above,
 * exported, so a caller slicing a collection by date does not grow a second
 * copy of them. */
long datetok_day_from_iso(const char *s) {
  if (!s) return DATETOK_BAD_DAY;
  while (*s == ' ' || *s == '\t') s++;
  long y = 0; int m = 0, d = 0, n = 0;
  /* Hand-parsed rather than sscanf("%ld-%d-%d"): that accepts "2020-1-1" and
   * "2020-01-01junk" alike, and a window floor silently read as a different
   * day is exactly the kind of quiet wrongness this file exists to avoid. */
  for (n = 0; n < 4; n++) {
    if (s[n] < '0' || s[n] > '9') return DATETOK_BAD_DAY;
    y = y * 10 + (s[n] - '0');
  }
  if (s[4] != '-' || s[5] < '0' || s[5] > '9' || s[6] < '0' || s[6] > '9')
    return DATETOK_BAD_DAY;
  m = (s[5] - '0') * 10 + (s[6] - '0');
  if (s[7] != '-' || s[8] < '0' || s[8] > '9' || s[9] < '0' || s[9] > '9')
    return DATETOK_BAD_DAY;
  d = (s[8] - '0') * 10 + (s[9] - '0');
  const char *tail = s + 10;
  while (*tail == ' ' || *tail == '\t' || *tail == '\n' || *tail == '\r') tail++;
  if (*tail) return DATETOK_BAD_DAY;
  if (m < 1 || m > 12 || d < 1 || d > dt_month_days(y, m))
    return DATETOK_BAD_DAY;
  return dt_days_from_civil(y, m, d);
}

void datetok_iso_from_day(long day, char *out, size_t cap) {
  if (!out || cap < 11) { if (out && cap) out[0] = 0; return; }
  long y; int m, d;
  dt_civil_from_days(day, &y, &m, &d);
  snprintf(out, cap, "%04ld-%02d-%02d", y, m, d);
}

long datetok_day_of(time_t now_in, int tz_min) {
  time_t t = now_in ? now_in : time(NULL);
  /* Floor division, not truncation: C integer division rounds toward zero, so
   * an instant before 1970 would land on the day after the one it is in. */
  long long secs = (long long)t + (long long)tz_min * 60;
  long long day = secs / 86400;
  if (secs < 0 && secs % 86400) day--;
  return (long)day;
}

time_t datetok_day_start(long day, int tz_min) {
  return (time_t)((long long)day * 86400 - (long long)tz_min * 60);
}
