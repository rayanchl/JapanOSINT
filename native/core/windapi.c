/* core/windapi.c — the NOAA GFS 10 m wind field for the map (windapi.h).
 *
 * WHERE THE DATA COMES FROM. NOMADS' grib filter hands out the GFS global
 * forecast keyless, cut to the two fields wanted — UGRD and VGRD at
 * 10 m above ground on the 1.0° grid (360 x 181) — as GRIB2:
 *   https://nomads.ncep.noaa.gov/cgi-bin/filter_gfs_1p00.pl?dir=%2Fgfs.<ymd>%2F<hh>%2Fatmos
 *     &file=gfs.t<hh>z.pgrb2.1p00.f<fff>&var_UGRD=on&var_VGRD=on&lev_10_m_above_ground=on
 * GFS packs them with "complex packing and spatial differencing" (data
 * representation template 5.3 / data template 7.3) on a regular lat/lon grid
 * (grid template 3.0). This file decodes exactly that and REFUSES anything
 * else (another template, a bitmap, missing-value groups) rather than misread
 * it — a refused file answers 502, never a field of zeros.
 *
 * THE TIME AXIS. The newest run is the latest 00/06/12/18 UTC cycle whose f000
 * NOMADS already serves (a cycle appears ~4-5 h after its nominal time; the
 * three most recent candidates are probed, the answer kept 30 min). The slider
 * covers run-72 h … run+120 h in 3 h steps: a time at or after the run reads the
 * run's forecast hour; an earlier time reads the cycle that contains it (its
 * analysis f000, or f003), falling back to the previous cycle's f006/f009
 * when NOMADS no longer has that file. NOMADS keeps ~10 days; older is 404.
 *
 * Nothing is interpolated or filled: u/v are the decoded values rounded to
 * tenths of m/s. Ported from the OSIRIS reference (MIT, src/lib/wind-field.ts)
 * via the stale Node port's weather/gfs.js + grib2.js.
 *
 * CACHE. Decoded bodies (~0.6 MB of JSON each) are kept per (cycle, fh), up to
 * WIND_MAX_FILES, least-recently-used out; NOMADS is asked for each file once
 * however many clients want it. Downloads happen OUTSIDE the lock; two
 * simultaneous misses for the same file may both download (harmless). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* timegm */
#endif
#include "windapi.h"
#include "httpclient.h"
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HOUR            3600L
#define WIND_STEP_H     3
#define WIND_PAST_H     72
#define WIND_AHEAD_H    120
#define WIND_RUN_TTL    (30 * 60)
#define WIND_KEEP_S     (9L * 24 * HOUR)
#define WIND_MAX_FILES  48

/* ── small helpers ─────────────────────────────────────────────────────── */

static void iso_of(time_t t, char *out, size_t n) {
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(out, n, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
}

/* "YYYY-MM-DDTHH:MM[:SS[.fff]][Z]" (UTC) → epoch, or -1. */
static time_t iso_parse(const char *s) {
  if (!s || !*s) return -1;
  int Y, M, D, h = 0, m = 0, sec = 0;
  int n = sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &m, &sec);
  if (n < 3) return -1;
  if (M < 1 || M > 12 || D < 1 || D > 31 || h > 23 || m > 59 || sec > 60) return -1;
  struct tm tm = {0};
  tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D;
  tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = sec;
  return timegm(&tm);
}

static char *dupf(const char *fmt, const char *a) {
  size_t n = strlen(fmt) + (a ? strlen(a) : 0) + 1;
  char *o = malloc(n);
  if (o) snprintf(o, n, fmt, a ? a : "");
  return o;
}

/* ── GRIB2 (edition 2), grid 3.0 + data 5.3/7.3 only ───────────────────── */

static uint64_t rd_u(const unsigned char *b, size_t at, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; i++) v = (v << 8) | b[at + i];
  return v;
}
/* GRIB2 signed integers are sign-and-magnitude, not two's complement. */
static long long sign_mag(uint64_t v, int bits) {
  uint64_t top = (uint64_t)1 << (bits - 1);
  return v >= top ? -(long long)(v - top) : (long long)v;
}

typedef struct { const unsigned char *b; size_t byte, end; int bit; int over; } bitrd;
static uint64_t br_read(bitrd *r, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; i++) {
    if (r->byte >= r->end) { r->over = 1; return 0; }
    v = (v << 1) | ((r->b[r->byte] >> (7 - r->bit)) & 1);
    if (++r->bit == 8) { r->bit = 0; r->byte++; }
  }
  return v;
}
static void br_align(bitrd *r) { if (r->bit) { r->bit = 0; r->byte++; } }

/* Unpack one 5.3/7.3 field into out[count]. 0 ok, -1 + err. */
static int unpack_complex(const unsigned char *b, size_t s5, size_t s7, size_t s7len,
                          float **out, long *count_out, char *err, size_t ec) {
  long count = (long)rd_u(b, s5 + 5, 4);
  uint32_t rbits = (uint32_t)rd_u(b, s5 + 11, 4);
  float R; memcpy(&R, &rbits, 4);
  int E = (int)sign_mag(rd_u(b, s5 + 15, 2), 16);
  int D = (int)sign_mag(rd_u(b, s5 + 17, 2), 16);
  int ref_bits = b[s5 + 19];
  int missing = b[s5 + 22];
  long NG = (long)rd_u(b, s5 + 31, 4);
  int width_ref = b[s5 + 35], width_bits = b[s5 + 36];
  long len_ref = (long)rd_u(b, s5 + 37, 4);
  int len_inc = b[s5 + 41];
  long last_len = (long)rd_u(b, s5 + 42, 4);
  int len_bits = b[s5 + 46];
  int order = b[s5 + 47];
  int extra = b[s5 + 48];
  if (missing != 0) { snprintf(err, ec, "GRIB2: missing-value groups not supported"); return -1; }
  if (order != 1 && order != 2) { snprintf(err, ec, "GRIB2: spatial differencing order %d", order); return -1; }
  if (count <= 0 || count > 50000000L || NG <= 0 || NG > count || extra < 1 || extra > 4) {
    snprintf(err, ec, "GRIB2: implausible 5.3 header"); return -1;
  }
  size_t at = s7 + 5, end = s7 + s7len;
  long long ival1 = sign_mag(rd_u(b, at, extra), extra * 8); at += (size_t)extra;
  long long ival2 = 0;
  if (order == 2) { ival2 = sign_mag(rd_u(b, at, extra), extra * 8); at += (size_t)extra; }
  long long minsd = sign_mag(rd_u(b, at, extra), extra * 8); at += (size_t)extra;

  long long *refs = malloc((size_t)NG * sizeof *refs);
  int *widths = malloc((size_t)NG * sizeof *widths);
  long *lens = malloc((size_t)NG * sizeof *lens);
  double *ifld = malloc((size_t)count * sizeof *ifld);
  float *vals = malloc((size_t)count * sizeof *vals);
  if (!refs || !widths || !lens || !ifld || !vals) {
    free(refs); free(widths); free(lens); free(ifld); free(vals);
    snprintf(err, ec, "out of memory"); return -1;
  }
  bitrd r = { b, at, end, 0, 0 };
  for (long g = 0; g < NG; g++) refs[g] = (long long)br_read(&r, ref_bits);
  br_align(&r);
  for (long g = 0; g < NG; g++) widths[g] = width_ref + (int)br_read(&r, width_bits);
  br_align(&r);
  for (long g = 0; g < NG; g++) lens[g] = len_ref + (long)len_inc * (long)br_read(&r, len_bits);
  lens[NG - 1] = last_len;
  br_align(&r);
  long n = 0;
  for (long g = 0; g < NG && !r.over; g++) {
    int w = widths[g];
    for (long k = 0; k < lens[g] && n < count; k++)
      ifld[n++] = (double)refs[g] + (w ? (double)br_read(&r, w) : 0.0);
  }
  int bad = r.over || n != count;
  if (bad) snprintf(err, ec, "GRIB2: unpacked %ld of %ld values%s", n, count,
                    r.over ? " (data section overrun)" : "");
  if (!bad) {
    ifld[0] = (double)ival1;
    if (order == 1) {
      for (long i = 1; i < count; i++) ifld[i] = ifld[i] + (double)minsd + ifld[i - 1];
    } else {
      if (count > 1) ifld[1] = (double)ival2;
      for (long i = 2; i < count; i++)
        ifld[i] = ifld[i] + (double)minsd + 2 * ifld[i - 1] - ifld[i - 2];
    }
    double bin = pow(2.0, E), dec = pow(10.0, -D);
    for (long i = 0; i < count; i++) vals[i] = (float)(((double)R + ifld[i] * bin) * dec);
  }
  free(refs); free(widths); free(lens); free(ifld);
  if (bad) { free(vals); return -1; }
  *out = vals; *count_out = count;
  return 0;
}

typedef struct { long ni, nj; double la1, lo1, di, dj; float *u, *v; long nu, nv; } wind_grid;

static int decode_grib(const unsigned char *b, size_t len, wind_grid *g, char *err, size_t ec) {
  memset(g, 0, sizeof *g);
  size_t off = 0;
  while (off + 16 <= len) {
    if (memcmp(b + off, "GRIB", 4) != 0) { snprintf(err, ec, "GRIB2: no message at byte %zu", off); return -1; }
    if (b[off + 7] != 2) { snprintf(err, ec, "GRIB2: not edition 2"); return -1; }
    uint64_t total = rd_u(b, off + 8, 8);
    if (total < 16 || off + total > len) { snprintf(err, ec, "GRIB2: truncated message"); return -1; }
    size_t end = off + (size_t)total, p = off + 16, s5 = 0;
    int have_grid = 0, have_s5 = 0, cat = -1, par = -1;
    long ni = 0, nj = 0; double la1 = 0, lo1 = 0, di = 0, dj = 0;
    while (p + 5 <= end - 4) {
      size_t sl = (size_t)rd_u(b, p, 4);
      int num = b[p + 4];
      if (sl < 5 || p + sl > end) { snprintf(err, ec, "GRIB2: bad section length"); return -1; }
      if (num == 3) {
        if (sl < 72 || rd_u(b, p + 12, 2) != 0) { snprintf(err, ec, "GRIB2: grid template not 3.0"); return -1; }
        if (b[p + 71] != 0) { snprintf(err, ec, "GRIB2: unexpected scanning mode"); return -1; }
        ni = (long)rd_u(b, p + 30, 4); nj = (long)rd_u(b, p + 34, 4);
        la1 = (double)sign_mag(rd_u(b, p + 46, 4), 32) / 1e6;
        lo1 = (double)sign_mag(rd_u(b, p + 50, 4), 32) / 1e6;
        di = (double)rd_u(b, p + 63, 4) / 1e6; dj = (double)rd_u(b, p + 67, 4) / 1e6;
        have_grid = 1;
      } else if (num == 4) {
        if (sl < 11) { snprintf(err, ec, "GRIB2: short section 4"); return -1; }
        cat = b[p + 9]; par = b[p + 10];
      } else if (num == 5) {
        if (sl < 49 || rd_u(b, p + 9, 2) != 3) { snprintf(err, ec, "GRIB2: data template not 5.3"); return -1; }
        s5 = p; have_s5 = 1;
      } else if (num == 6) {
        if (b[p + 5] != 255) { snprintf(err, ec, "GRIB2: bitmaps are not supported"); return -1; }
      } else if (num == 7) {
        if (!have_grid || !have_s5) { snprintf(err, ec, "GRIB2: data before its grid"); return -1; }
        float *vals = NULL; long cnt = 0;
        if (unpack_complex(b, s5, p, sl, &vals, &cnt, err, ec) != 0) return -1;
        if (cat == 2 && (par == 2 || par == 3)) {
          float **slot = par == 2 ? &g->u : &g->v;
          long *cnt_slot = par == 2 ? &g->nu : &g->nv;
          free(*slot);
          *slot = vals; *cnt_slot = cnt;
          g->ni = ni; g->nj = nj; g->la1 = la1; g->lo1 = lo1; g->di = di; g->dj = dj;
        } else {
          free(vals);
        }
      }
      p += sl;
    }
    off = end;
  }
  if (!g->u || !g->v) { snprintf(err, ec, "GRIB2: UGRD/VGRD not both present"); return -1; }
  if (g->nu != g->ni * g->nj || g->nv != g->nu) { snprintf(err, ec, "GRIB2: grid size mismatch"); return -1; }
  return 0;
}

/* Appending buffer for the ~0.6 MB body. */
typedef struct { char *s; size_t n, cap; int oom; } sbuf;
static void sb_put(sbuf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void sb_put(sbuf *b, const char *fmt, ...) {
  if (b->oom) return;
  for (;;) {
    va_list ap; va_start(ap, fmt);
    int w = vsnprintf(b->s ? b->s + b->n : NULL, b->s ? b->cap - b->n : 0, fmt, ap);
    va_end(ap);
    if (w < 0) { b->oom = 1; return; }
    if (b->s && b->n + (size_t)w < b->cap) { b->n += (size_t)w; return; }
    size_t nc = b->cap ? b->cap * 2 : 65536;
    while (nc < b->n + (size_t)w + 1) nc *= 2;
    char *ns = realloc(b->s, nc);
    if (!ns) { b->oom = 1; return; }
    b->s = ns; b->cap = nc;
  }
}
static void sb_tenths(sbuf *b, const char *key, const float *v, long n) {
  sb_put(b, ",\"%s\":[", key);
  for (long i = 0; i < n; i++)
    sb_put(b, i ? ",%ld" : "%ld", lround((double)v[i] * 10.0));
  sb_put(b, "]");
}

char *windapi_grib_to_json(const unsigned char *buf, size_t len,
                           const char *ref_time, const char *run_iso, int fh,
                           char *err, size_t errcap) {
  wind_grid g;
  if (decode_grib(buf, len, &g, err, errcap) != 0) { free(g.u); free(g.v); return NULL; }
  sbuf b = {0};
  sb_put(&b, "{\"refTime\":\"%s\",\"run\":\"%s\",\"fh\":%d,\"ni\":%ld,\"nj\":%ld,"
             "\"la1\":%.6g,\"lo1\":%.6g,\"dx\":%.6g,\"dy\":%.6g",
         ref_time ? ref_time : "", run_iso ? run_iso : "", fh, g.ni, g.nj,
         g.la1, g.lo1, g.di, g.dj);
  sb_tenths(&b, "u", g.u, g.nu);
  sb_tenths(&b, "v", g.v, g.nv);
  sb_put(&b, ",\"units\":\"0.1 m/s\",\"source\":\"NOAA GFS 1.0 deg 10 m wind (NOMADS)\"}");
  free(g.u); free(g.v);
  if (b.oom) { free(b.s); snprintf(err, errcap, "out of memory"); return NULL; }
  return b.s;
}

/* ── NOMADS + cache ────────────────────────────────────────────────────── */

typedef struct { time_t cycle; int fh; char *body; unsigned long used; } wfile;
static wfile g_files[WIND_MAX_FILES];
static unsigned long g_tick;
static time_t g_newest_run, g_newest_checked;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static char *cache_get(time_t cycle, int fh) {
  char *out = NULL;
  pthread_mutex_lock(&g_mu);
  for (int i = 0; i < WIND_MAX_FILES; i++)
    if (g_files[i].body && g_files[i].cycle == cycle && g_files[i].fh == fh) {
      g_files[i].used = ++g_tick;
      out = strdup(g_files[i].body);
      break;
    }
  pthread_mutex_unlock(&g_mu);
  return out;
}
static void cache_put(time_t cycle, int fh, const char *body) {
  char *copy = strdup(body);
  if (!copy) return;
  pthread_mutex_lock(&g_mu);
  int slot = -1;
  for (int i = 0; i < WIND_MAX_FILES; i++) {
    if (!g_files[i].body) { slot = i; break; }
    if (g_files[i].cycle == cycle && g_files[i].fh == fh) { slot = i; break; }
  }
  if (slot < 0) {
    slot = 0;
    for (int i = 1; i < WIND_MAX_FILES; i++) if (g_files[i].used < g_files[slot].used) slot = i;
  }
  free(g_files[slot].body);
  g_files[slot].cycle = cycle; g_files[slot].fh = fh;
  g_files[slot].body = copy; g_files[slot].used = ++g_tick;
  pthread_mutex_unlock(&g_mu);
}

/* The decoded body for (cycle, fh). Returns malloc'd JSON; NULL with
 * *absent=1 when NOMADS does not have the file (403/404), NULL with *absent=0
 * and `err` on any other failure. */
static char *gfs_file(time_t cycle, int fh, int *absent, char *err, size_t ec) {
  *absent = 0;
  char *hit = cache_get(cycle, fh);
  if (hit) return hit;
  struct tm tm; gmtime_r(&cycle, &tm);
  char ymd[16], hh[8];
  strftime(ymd, sizeof ymd, "%Y%m%d", &tm);
  strftime(hh, sizeof hh, "%H", &tm);
  char url[512];
  snprintf(url, sizeof url,
           "https://nomads.ncep.noaa.gov/cgi-bin/filter_gfs_1p00.pl"
           "?dir=%%2Fgfs.%s%%2F%s%%2Fatmos&file=gfs.t%sz.pgrb2.1p00.f%03d"
           "&var_UGRD=on&var_VGRD=on&lev_10_m_above_ground=on", ymd, hh, hh, fh);
  http_client *hc = http_client_new();
  if (!hc) { snprintf(err, ec, "no http client"); return NULL; }
  http_response r = {0};
  int rc = http_request(hc, "GET", url, NULL, NULL, 0, 30000, 1, &r);
  http_client_free(hc);
  if (rc != 0 || r.status == 0) {
    http_response_free(&r);
    snprintf(err, ec, "NOMADS transport failure"); return NULL;
  }
  if (r.status == 403 || r.status == 404) { http_response_free(&r); *absent = 1; return NULL; }
  if (r.status < 200 || r.status >= 300 || !r.body) {
    snprintf(err, ec, "NOMADS HTTP %ld", r.status);
    http_response_free(&r); return NULL;
  }
  /* A 200 that is not GRIB (an HTML error page) is a failed fetch. */
  if (r.body_len < 16 || memcmp(r.body, "GRIB", 4) != 0) {
    snprintf(err, ec, "NOMADS answered 200 with a non-GRIB body (%zu bytes)", r.body_len);
    http_response_free(&r); return NULL;
  }
  char ref[40], run[40];
  iso_of(cycle + (time_t)fh * HOUR, ref, sizeof ref);
  iso_of(cycle, run, sizeof run);
  char *body = windapi_grib_to_json((const unsigned char *)r.body, r.body_len,
                                    ref, run, fh, err, ec);
  http_response_free(&r);
  if (body) cache_put(cycle, fh, body);
  return body;
}

/* Newest cycle NOMADS already serves (f000 present), cached 30 min. */
static time_t newest_run(char *err, size_t ec) {
  time_t now = time(NULL);
  pthread_mutex_lock(&g_mu);
  time_t have = g_newest_run, at = g_newest_checked;
  pthread_mutex_unlock(&g_mu);
  if (have && now - at < WIND_RUN_TTL) return have;
  time_t start = ((now - 5 * HOUR) / (6 * HOUR)) * 6 * HOUR;
  time_t found = 0;
  for (int i = 0; i < 3 && !found; i++) {
    time_t run = start - (time_t)i * 6 * HOUR;
    if (have && run <= have) { found = have; break; }
    int absent = 0;
    char *b = gfs_file(run, 0, &absent, err, ec);
    if (b) { free(b); found = run; }
  }
  if (!found) found = have;            /* keep the last known run on a failed probe */
  if (found) {
    pthread_mutex_lock(&g_mu);
    g_newest_run = found; g_newest_checked = now;
    pthread_mutex_unlock(&g_mu);
  } else if (!err[0]) {
    snprintf(err, ec, "no GFS run available on NOMADS");
  }
  return found;
}

char *windapi_index(int *status) {
  char err[256] = {0};
  time_t run = newest_run(err, sizeof err);
  if (!run) { *status = 502; return dupf("{\"error\":\"Wind data unavailable\",\"detail\":\"%s\"}", err); }
  sbuf b = {0};
  char iso[40];
  iso_of(run, iso, sizeof iso);
  sb_put(&b, "{\"run\":\"%s\",\"times\":[", iso);
  int first = 1;
  for (int h = -WIND_PAST_H; h <= WIND_AHEAD_H; h += WIND_STEP_H) {
    iso_of(run + (time_t)h * HOUR, iso, sizeof iso);
    sb_put(&b, first ? "\"%s\"" : ",\"%s\"", iso);
    first = 0;
  }
  sb_put(&b, "],\"stepHours\":%d,\"source\":\"NOAA GFS 1.0 deg 10 m wind (NOMADS)\"}", WIND_STEP_H);
  if (b.oom) { free(b.s); *status = 500; return strdup("{\"error\":\"out of memory\"}"); }
  *status = 200;
  return b.s;
}

char *windapi_at(const char *run_iso, const char *time_iso, int *status) {
  char err[256] = {0};
  time_t t = iso_parse(time_iso);
  if (t < 0) { *status = 400; return strdup("{\"error\":\"Not a wind time\"}"); }
  time_t newest = newest_run(err, sizeof err);
  if (!newest) { *status = 502; return dupf("{\"error\":\"Wind data unavailable\",\"detail\":\"%s\"}", err); }
  time_t base = newest;
  if (run_iso && *run_iso) {
    base = iso_parse(run_iso);
    if (base < 0 || base % (6 * HOUR) != 0 || base > newest) {
      *status = 400; return strdup("{\"error\":\"Not a GFS run\"}");
    }
  }
  time_t lo = base - (time_t)WIND_PAST_H * HOUR, hi = base + (time_t)WIND_AHEAD_H * HOUR;
  if (t < lo - HOUR || t > hi + HOUR) { *status = 400; return strdup("{\"error\":\"Not a wind time\"}"); }
  long step = WIND_STEP_H * HOUR;
  double k = round((double)(t - base) / (double)step);
  time_t snap = base + (time_t)k * step;
  if (snap < lo) snap = lo;
  if (snap > hi) snap = hi;
  time_t cycle = snap >= base ? base : (snap / (6 * HOUR)) * 6 * HOUR;
  int fh = (int)((snap - cycle) / HOUR);
  if (cycle < time(NULL) - WIND_KEEP_S) { *status = 404; return strdup("{\"error\":\"Older than NOMADS keeps\"}"); }
  int absent = 0;
  char *body = gfs_file(cycle, fh, &absent, err, sizeof err);
  if (!body && absent) body = gfs_file(cycle - 6 * HOUR, fh + 6, &absent, err, sizeof err);
  if (!body) {
    if (absent) { *status = 404; return strdup("{\"error\":\"Not on NOMADS\"}"); }
    *status = 502;
    return dupf("{\"error\":\"Wind data unavailable\",\"detail\":\"%s\"}", err);
  }
  *status = 200;
  return body;
}
