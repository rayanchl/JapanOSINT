/* core/localgeo.c — see localgeo.h. Index schema: localgeo_build.c. */
#include "localgeo.h"
#include "localgeo_db.h"
#include "recgeo.h"
#include "../third_party/sqlite3.h"
#include "../lib/joenv.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <regex.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

/* bounded copy; truncates on a UTF-8 boundary-agnostic byte limit, always NUL-terminates */
/* snprintf whose truncation is intended (a bounded field): the result is
 * read, which is what -Wformat-truncation asks of a deliberate cut */
__attribute__((format(printf, 3, 4)))
static void SNPF(char *d, size_t cap, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(d, cap, fmt, ap);
  va_end(ap);
}

static void scpy(char *d, size_t cap, const char *s) {
  if (!cap) return;
  size_t n = s ? strlen(s) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(d, s, n);
  d[n] = 0;
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── names ─────────────────────────────────────────────────────────────── */
const char *localgeo_precision_name(lg_precision p) {
  switch (p) {
    case LG_P_ADDRESS: return "address";
    case LG_P_BLOCK: return "block";
    case LG_P_TOWN: return "town";
    case LG_P_CITY: return "city";
    case LG_P_POSTCODE: return "postcode";
    case LG_P_ADMIN: return "admin";
    case LG_P_COUNTRY: return "country";
    default: return "none";
  }
}
const char *localgeo_status_name(int st) {
  switch (st) {
    case LG_OK: return "ok";
    case LG_MISS: return "no_match";
    case LG_AMBIGUOUS: return "ambiguous";
    case LG_CONFLICT: return "conflict";
    case LG_NO_COUNTRY: return "no_country";
    case LG_NO_INDEX: return "no_index";
    case LG_NO_FIELDS: return "no_fields";
    case LG_OWNER_ADDRESS: return "owner_address";
    case LG_SOURCE_REFUSED: return "address_fields_disagree";
  }
  return "unknown";
}

static double km_between(double la1, double lo1, double la2, double lo2) {
  const double R = 6371.0, D = M_PI / 180.0;
  double dla = (la2 - la1) * D, dlo = (lo2 - lo1) * D;
  double a = sin(dla / 2) * sin(dla / 2) +
             cos(la1 * D) * cos(la2 * D) * sin(dlo / 2) * sin(dlo / 2);
  return 2 * R * atan2(sqrt(a), sqrt(1 - a));
}

/* ── UTF-8 ─────────────────────────────────────────────────────────────── */
static int u8_dec(const unsigned char *s, unsigned *cp) {
  unsigned c = s[0];
  if (c < 0x80) { *cp = c; return c ? 1 : 0; }
  if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
    *cp = ((c & 0x1F) << 6) | (s[1] & 0x3F); return 2; }
  if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
    *cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); return 3; }
  if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
      (s[3] & 0xC0) == 0x80) {
    *cp = ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    return 4; }
  *cp = 0xFFFD; return 1;
}
static size_t u8_enc(unsigned cp, char *o) {
  if (cp < 0x80) { o[0] = (char)cp; return 1; }
  if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
  if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    o[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
  o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}

int lg_has_cjk(const char *s) {
  const unsigned char *p = (const unsigned char *)(s ? s : "");
  while (*p) {
    unsigned cp; int n = u8_dec(p, &cp);
    if (!n) break;
    if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x9FFF) ||
        (cp >= 0xF900 && cp <= 0xFAFF)) return 1;
    p += n;
  }
  return 0;
}

/* ── Latin folding ─────────────────────────────────────────────────────── */
static const char L1[] =   /* U+00C0..U+00FF */
  "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty";
static const char LA[] =   /* U+0100..U+017F */
  "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

static const char *fold_cp(unsigned cp, char *buf) {
  if (cp >= 0xFF01 && cp <= 0xFF5E) { buf[0] = (char)(cp - 0xFEE0); buf[1] = 0; return buf; }
  if (cp == 0xC6 || cp == 0xE6) return "ae";
  if (cp == 0xDF) return "ss";
  if (cp == 0x132 || cp == 0x133) return "ij";
  if (cp == 0x152 || cp == 0x153) return "oe";
  if (cp >= 0xC0 && cp <= 0xFF) { buf[0] = L1[cp - 0xC0]; buf[1] = 0; return buf; }
  if (cp >= 0x100 && cp <= 0x17F) { buf[0] = LA[cp - 0x100]; buf[1] = 0; return buf; }
  if (cp == 0x218 || cp == 0x219) return "s";
  if (cp == 0x21A || cp == 0x21B) return "t";
  if (cp >= 0x300 && cp <= 0x36F) return "";           /* combining marks */
  if ((cp >= 0x2010 && cp <= 0x2015) || cp == 0x2018 || cp == 0x2019 ||
      cp == 0x201C || cp == 0x201D || cp == 0x3000 || cp == 0xA0) return " ";
  return NULL;                                            /* keep as is */
}

void lg_norm_latin(const char *in, char *out, size_t cap) {
  if (!cap) return;
  char tmp[1024];
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)(in ? in : "");
  while (*p && o + 5 < sizeof tmp) {
    unsigned cp; int n = u8_dec(p, &cp);
    if (!n) break;
    char b[4];
    const char *f = fold_cp(cp, b);
    if (f) {
      for (; *f && o + 1 < sizeof tmp; f++) {
        unsigned char c = (unsigned char)*f;
        tmp[o++] = isalnum(c) ? (char)tolower(c) : ' ';
      }
    } else if (cp < 0x80) {
      tmp[o++] = isalnum((unsigned char)cp) ? (char)tolower((int)cp) : ' ';
    } else {
      memcpy(tmp + o, p, (size_t)n); o += (size_t)n;
    }
    p += n;
  }
  tmp[o] = 0;
  /* tokens, with the abbreviations folded both ways */
  size_t w = 0;
  char *save = NULL;
  for (char *t = strtok_r(tmp, " ", &save); t; t = strtok_r(NULL, " ", &save)) {
    const char *r = t;
    if (!strcmp(t, "st")) r = "saint";
    else if (!strcmp(t, "ste")) r = "sainte";
    else if (!strcmp(t, "mt")) r = "mount";
    else if (!strcmp(t, "ft")) r = "fort";
    size_t L = strlen(r);
    if (w + L + 2 > cap) break;
    if (w) out[w++] = ' ';
    memcpy(out + w, r, L); w += L;
  }
  out[w] = 0;
}

/* ── Japanese ──────────────────────────────────────────────────────────── */
static int kanji_digit(unsigned cp) {
  switch (cp) {
    case 0x3007: return 0;  /* 〇 */ case 0x96F6: return 0; /* 零 */
    case 0x4E00: return 1; case 0x4E8C: return 2; case 0x4E09: return 3;
    case 0x56DB: return 4; case 0x4E94: return 5; case 0x516D: return 6;
    case 0x4E03: return 7; case 0x516B: return 8; case 0x4E5D: return 9;
  }
  return -1;
}
static int kanji_unit(unsigned cp) {
  if (cp == 0x5341) return 10;     /* 十 */
  if (cp == 0x767E) return 100;    /* 百 */
  if (cp == 0x5343) return 1000;   /* 千 */
  return 0;
}

long lg_kanji_num(const char *s, size_t *used) {
  const unsigned char *p = (const unsigned char *)s;
  long total = 0, cur = -1;
  int any = 0, positional = 1;
  size_t u = 0;
  long digits = 0;
  for (;;) {
    unsigned cp; int n = u8_dec(p + u, &cp);
    if (!n) break;
    int d = kanji_digit(cp), un = kanji_unit(cp);
    if (d >= 0) {
      /* 二十三: a digit after a unit is the next term; 二〇: place value */
      cur = positional ? (cur < 0 ? 0 : cur) * 10 + d : d;
      digits = digits * 10 + d;
      any = 1;
    } else if (un) {
      total += (cur < 0 ? 1 : cur) * un;
      cur = -1;
      any = 1;
      positional = 0;
    } else break;
    u += (size_t)n;
  }
  if (!any) { if (used) *used = 0; return -1; }
  if (used) *used = u;
  if (positional) return digits;           /* 二〇 style */
  return total + (cur < 0 ? 0 : cur);
}

/* does `p` start with the UTF-8 literal `lit` */
static int starts(const char *p, const char *lit) {
  return strncmp(p, lit, strlen(lit)) == 0;
}

#define U_CHOME "\xe4\xb8\x81\xe7\x9b\xae"          /* 丁目 */
#define U_BANCHI "\xe7\x95\xaa\xe5\x9c\xb0"         /* 番地 */
#define U_BAN "\xe7\x95\xaa"                        /* 番 */
#define U_GOU "\xe5\x8f\xb7"                        /* 号 */
#define U_CHIWARI "\xe5\x9c\xb0\xe5\x89\xb2"        /* 地割 */
#define U_OOAZA "\xe5\xa4\xa7\xe5\xad\x97"          /* 大字 */
#define U_NO "\xe3\x81\xae"                         /* の */

void lg_norm_jp(const char *in, char *out, size_t cap) {
  if (!cap) return;
  /* pass 1: width, spaces, dashes, kana variants, 大字 */
  char a[1024];
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)(in ? in : "");
  while (*p && o + 5 < sizeof a) {
    unsigned cp; int n = u8_dec(p, &cp);
    if (!n) break;
    if (starts((const char *)p, U_OOAZA)) { p += 6; continue; }
    if (cp == ' ' || cp == '\t' || cp == 0x3000 || cp == 0xA0) { p += n; continue; }
    if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;
    if ((cp >= 0x2010 && cp <= 0x2015) || cp == 0x2212 || cp == 0x2501 ||
        cp == 0xFF70 || cp == 0x30FC) {
      /* a long-vowel mark is a dash only after a digit (住所の 1ー2) */
      int after_digit = o > 0 && isdigit((unsigned char)a[o - 1]);
      if (cp == 0x30FC || cp == 0xFF70) cp = after_digit ? '-' : 0x30FC;
      else cp = '-';
    }
    if (cp == 0x30F6 || cp == 0x30F5 || cp == 0x304C) cp = 0x30B1;  /* ヶヵが -> ケ */
    if (cp == 0x30CE) cp = 0x306E;                                 /* ノ -> の */
    if (cp < 0x80) a[o++] = (char)tolower((int)cp);
    else o += u8_enc(cp, a + o);
    p += n;
  }
  a[o] = 0;
  /* pass 2: kanji numerals before 丁目/番/号/地割; 番地/番/号/の -> '-' */
  size_t w = 0;
  const char *q = a;
  while (*q && w + 8 < cap) {
    size_t used = 0;
    long v = lg_kanji_num(q, &used);
    if (v >= 0 && used &&
        (starts(q + used, U_CHOME) || starts(q + used, U_BAN) ||
         starts(q + used, U_GOU) || starts(q + used, U_CHIWARI))) {
      w += (size_t)snprintf(out + w, cap - w, "%ld", v);
      q += used;
      continue;
    }
    int prev_digit = w > 0 && isdigit((unsigned char)out[w - 1]);
    if (prev_digit) {
      if (starts(q, U_BANCHI)) { out[w++] = '-'; q += 6; continue; }
      if (starts(q, U_BAN)) { out[w++] = '-'; q += 3; continue; }
      if (starts(q, U_GOU)) { out[w++] = '-'; q += 3; continue; }
      if (starts(q, U_NO) && isdigit((unsigned char)q[3])) { out[w++] = '-'; q += 3; continue; }
    }
    out[w++] = *q++;
  }
  while (w > 0 && out[w - 1] == '-') w--;
  out[w] = 0;
}

void lg_key(const char *in, char *out, size_t cap) {
  if (lg_has_cjk(in)) lg_norm_jp(in, out, cap);
  else lg_norm_latin(in, out, cap);
}

static const char *JP_PREFS[47] = {
  "北海道", "青森県", "岩手県", "宮城県", "秋田県", "山形県", "福島県",
  "茨城県", "栃木県", "群馬県", "埼玉県", "千葉県", "東京都", "神奈川県",
  "新潟県", "富山県", "石川県", "福井県", "山梨県", "長野県", "岐阜県",
  "静岡県", "愛知県", "三重県", "滋賀県", "京都府", "大阪府", "兵庫県",
  "奈良県", "和歌山県", "鳥取県", "島根県", "岡山県", "広島県", "山口県",
  "徳島県", "香川県", "愛媛県", "高知県", "福岡県", "佐賀県", "長崎県",
  "熊本県", "大分県", "宮崎県", "鹿児島県", "沖縄県" };

int lg_jp_split_pref(const char *addr, char *pref, size_t pcap,
                     char *rest, size_t rcap) {
  char n[1024];
  lg_norm_jp(addr, n, sizeof n);
  const char *s = n;
  /* a leading 〒 / postcode and a leading 日本 / 日本国 are not the address */
  if (starts(s, "\xe3\x80\x92")) s += 3;                 /* 〒 */
  while (*s && (isdigit((unsigned char)*s) || *s == '-')) s++;
  if (starts(s, "\xe6\x97\xa5\xe6\x9c\xac\xe5\x9b\xbd")) s += 9;  /* 日本国 */
  else if (starts(s, "\xe6\x97\xa5\xe6\x9c\xac")) s += 6;          /* 日本 */
  if (pref && pcap) pref[0] = 0;
  for (int i = 0; i < 47; i++) {
    if (starts(s, JP_PREFS[i])) {
      if (pref) scpy(pref, pcap, JP_PREFS[i]);
      if (rest) scpy(rest, rcap, s + strlen(JP_PREFS[i]));
      return 1;
    }
  }
  if (rest) scpy(rest, rcap, s);
  return 0;
}

/* ── the index handle (one per thread, read-only) ──────────────────────── */
static pthread_mutex_t g_path_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_path[1024];
static char g_dir[1024];
static int g_path_set;
static unsigned g_path_gen = 1;

static void path_init_locked(void) {
  if (g_path_set) return;
  const char *e = jo_env_str("JO_LOCALGEO_DB", NULL);
  if (e && *e) {
    scpy(g_path, sizeof g_path, e);
    scpy(g_dir, sizeof g_dir, e);
    char *sl = strrchr(g_dir, '/');
    if (sl) *sl = 0; else SNPF(g_dir, sizeof g_dir, ".");
  } else {
    const char *db = jo_env_str("JO_DB", NULL);
    char base[1024];
    if (db && *db) {
      scpy(base, sizeof base, db);
      char *sl = strrchr(base, '/');
      if (sl) *sl = 0; else SNPF(base, sizeof base, ".");
    } else {
#ifdef JO_REPO_ROOT
      SNPF(base, sizeof base, "%s/data", JO_REPO_ROOT);
#else
      SNPF(base, sizeof base, "data");
#endif
    }
    SNPF(g_dir, sizeof g_dir, "%s/localgeo", base);
    SNPF(g_path, sizeof g_path, "%s/localgeo.db", g_dir);
  }
  g_path_set = 1;
}

const char *localgeo_db_path(void) {
  pthread_mutex_lock(&g_path_mu);
  path_init_locked();
  pthread_mutex_unlock(&g_path_mu);
  return g_path;
}
const char *localgeo_dir(void) {
  pthread_mutex_lock(&g_path_mu);
  path_init_locked();
  pthread_mutex_unlock(&g_path_mu);
  return g_dir;
}
void localgeo_set_path(const char *path) {
  pthread_mutex_lock(&g_path_mu);
  if (path) {
    scpy(g_path, sizeof g_path, path);
    scpy(g_dir, sizeof g_dir, path);
    char *sl = strrchr(g_dir, '/');
    if (sl) *sl = 0; else SNPF(g_dir, sizeof g_dir, ".");
    g_path_set = 1;
  } else g_path_set = 0;
  g_path_gen++;
  pthread_mutex_unlock(&g_path_mu);
}

#define NSTMT 24
typedef struct {
  sqlite3 *h;
  unsigned gen;
  time_t checked, mtime;
  ino_t ino;
  const char *sql[NSTMT];
  sqlite3_stmt *st[NSTMT];
} lg_conn;

static pthread_key_t g_key;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void conn_close(lg_conn *c) {
  if (!c) return;
  for (int i = 0; i < NSTMT; i++) if (c->st[i]) sqlite3_finalize(c->st[i]);
  memset(c->st, 0, sizeof c->st);
  memset(c->sql, 0, sizeof c->sql);
  if (c->h) sqlite3_close(c->h);
  c->h = NULL;
}
static void conn_free(void *v) { lg_conn *c = v; conn_close(c); free(c); }
static void key_make(void) { pthread_key_create(&g_key, conn_free); }

void localgeo_reopen(void) {
  pthread_once(&g_once, key_make);
  lg_conn *c = pthread_getspecific(g_key);
  if (c) conn_close(c);
}

static lg_conn *conn_get(void) {
  pthread_once(&g_once, key_make);
  lg_conn *c = pthread_getspecific(g_key);
  if (!c) {
    c = calloc(1, sizeof *c);
    if (!c) return NULL;
    pthread_setspecific(g_key, c);
  }
  const char *path = localgeo_db_path();
  time_t now = time(NULL);
  if (c->h && (c->gen != g_path_gen || now - c->checked >= 30)) {
    struct stat sb;
    c->checked = now;
    if (c->gen != g_path_gen || stat(path, &sb) != 0 ||
        sb.st_mtime != c->mtime || sb.st_ino != c->ino)
      conn_close(c);                       /* swapped by the builder: reopen */
  }
  if (!c->h) {
    struct stat sb;
    if (stat(path, &sb) != 0) { c->checked = now; return NULL; }
    if (sqlite3_open_v2(path, &c->h, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX,
                        NULL) != SQLITE_OK) {
      if (c->h) sqlite3_close(c->h);
      c->h = NULL;
      return NULL;
    }
    /* read-only file of its own, replaced by rename: no writer to wait for */
    /* a half-built or foreign file is not an index */
    sqlite3_stmt *s = NULL;
    int ok = sqlite3_prepare_v2(c->h, "SELECT v FROM meta WHERE k='schema'", -1, &s, NULL) == SQLITE_OK &&
             sqlite3_step(s) == SQLITE_ROW &&
             sqlite3_column_int(s, 0) == LOCALGEO_SCHEMA_VERSION;
    sqlite3_finalize(s);
    if (!ok) { sqlite3_close(c->h); c->h = NULL; return NULL; }
    c->gen = g_path_gen; c->checked = now;
    c->mtime = sb.st_mtime; c->ino = sb.st_ino;
  }
  return c;
}

static sqlite3_stmt *stq(lg_conn *c, const char *sql) {
  int free_slot = -1;
  for (int i = 0; i < NSTMT; i++) {
    if (c->sql[i] == sql) { sqlite3_reset(c->st[i]); sqlite3_clear_bindings(c->st[i]); return c->st[i]; }
    if (!c->sql[i] && free_slot < 0) free_slot = i;
  }
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(c->h, sql, -1, &s, NULL) != SQLITE_OK) return NULL;
  if (free_slot >= 0) { c->sql[free_slot] = sql; c->st[free_slot] = s; }
  return s;                 /* when the cache is full the caller leaks one: NSTMT covers every query below */
}

int localgeo_available(void) { return conn_get() != NULL; }

static void bind_t(sqlite3_stmt *s, int i, const char *v) {
  sqlite3_bind_text(s, i, v ? v : "", -1, SQLITE_TRANSIENT);
}
static const char *col_t(sqlite3_stmt *s, int i) {
  const unsigned char *t = sqlite3_column_text(s, i);
  return t ? (const char *)t : "";
}

/* ── country ───────────────────────────────────────────────────────────── */
static const char *SQL_CNAME = "SELECT cc FROM cname WHERE key=?1";
static const char *SQL_CREGEX = "SELECT postal_regex, name FROM country WHERE cc=?1";

/* text -> cc through the index's country names (names, ISO2/3, GeoNames
 * alternate names of the country features). "" when none or more than one. */
static int country_of(lg_conn *c, const char *text, char cc[3]) {
  char k[256];
  lg_key(text, k, sizeof k);
  cc[0] = 0;
  if (!k[0]) return 0;
  sqlite3_stmt *s = stq(c, SQL_CNAME);
  if (!s) return 0;
  bind_t(s, 1, k);
  int n = 0;
  char first[3] = "";
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *v = col_t(s, 0);
    if (!n) scpy(first, sizeof first, v);
    else if (strcmp(first, v)) { n = 2; break; }
    n = 1;
  }
  if (n != 1) return 0;
  scpy(cc, 3, first);
  return 1;
}

/* the country's own postal-code pattern (GeoNames countryInfo), POSIX'd */
static int postcode_valid(lg_conn *c, const char *cc, const char *code) {
  sqlite3_stmt *s = stq(c, SQL_CREGEX);
  if (!s) return 1;
  bind_t(s, 1, cc);
  if (sqlite3_step(s) != SQLITE_ROW) return 1;
  const char *re = col_t(s, 0);
  if (!*re) return 1;                       /* no pattern published: accept */
  char px[512];
  size_t o = 0;
  for (const char *p = re; *p && o + 8 < sizeof px; p++) {
    if (p[0] == '\\' && p[1] == 'd') { memcpy(px + o, "[0-9]", 5); o += 5; p++; }
    else if (p[0] == '\\' && p[1] == 's') { memcpy(px + o, "[ ]", 3); o += 3; p++; }
    else if (p[0] == '\\' && p[1] == 'w') { memcpy(px + o, "[A-Za-z0-9_]", 12); o += 12; p++; }
    else px[o++] = *p;
  }
  px[o] = 0;
  regex_t rx;
  if (regcomp(&rx, px, REG_EXTENDED | REG_NOSUB | REG_ICASE) != 0) return 1;
  int ok = regexec(&rx, code, 0, NULL, 0) == 0;
  regfree(&rx);
  return ok;
}

static void postcode_key(const char *in, char *out, size_t cap) {
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)(in ? in : "");
  while (*p && o + 1 < cap) {
    unsigned cp; int n = u8_dec(p, &cp);
    if (!n) break;
    if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;
    if (cp < 0x80 && isalnum((int)cp)) out[o++] = (char)toupper((int)cp);
    p += n;
  }
  out[o] = 0;
}

/* ── admin resolution ──────────────────────────────────────────────────── */
static const char *SQL_ADMIN =
  "SELECT DISTINCT code FROM admin_name WHERE cc=?1 AND level=?2 AND key=?3";
static const char *SQL_ADMIN2_IN =
  "SELECT DISTINCT code FROM admin_name WHERE cc=?1 AND level=2 AND key=?2"
  " AND code LIKE ?3 || '.%'";

/* text -> admin code(s); returns count, the first in `code` */
static int admin_code(lg_conn *c, const char *cc, int level, const char *a1,
                      const char *text, char *code, size_t cap) {
  char k[256];
  lg_key(text, k, sizeof k);
  code[0] = 0;
  if (!k[0]) return 0;
  sqlite3_stmt *s = stq(c, (level == 2 && a1 && *a1) ? SQL_ADMIN2_IN : SQL_ADMIN);
  if (!s) return 0;
  bind_t(s, 1, cc);
  if (level == 2 && a1 && *a1) { bind_t(s, 2, k); bind_t(s, 3, a1); }
  else { sqlite3_bind_int(s, 2, level); bind_t(s, 3, k); }
  int n = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (!n) scpy(code, cap, col_t(s, 0));
    n++;
  }
  return n;
}

/* ── places ────────────────────────────────────────────────────────────── */
typedef struct {
  long id, pop;
  double lat, lon;
  char cc[3], fclass[2], fcode[12], a1[24], a2[48], name[160];
} prow;

static const char *SQL_PLACES =
  "SELECT p.id,p.cc,p.fclass,p.fcode,p.a1,p.a2,p.pop,p.lat,p.lon,p.name"
  " FROM pname n JOIN place p ON p.id=n.pid WHERE n.key=?1 AND n.cc=?2";
static const char *SQL_PLACES_ANY =
  "SELECT p.id,p.cc,p.fclass,p.fcode,p.a1,p.a2,p.pop,p.lat,p.lon,p.name"
  " FROM pname n JOIN place p ON p.id=n.pid WHERE n.key=?1 LIMIT 400";

static int read_places(sqlite3_stmt *s, prow *v, int max) {
  int n = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (n >= max) { n++; continue; }
    prow *r = &v[n++];
    memset(r, 0, sizeof *r);
    r->id = sqlite3_column_int64(s, 0);
    scpy(r->cc, sizeof r->cc, col_t(s, 1));
    scpy(r->fclass, sizeof r->fclass, col_t(s, 2));
    scpy(r->fcode, sizeof r->fcode, col_t(s, 3));
    scpy(r->a1, sizeof r->a1, col_t(s, 4));
    scpy(r->a2, sizeof r->a2, col_t(s, 5));
    r->pop = sqlite3_column_int64(s, 6);
    r->lat = sqlite3_column_double(s, 7);
    r->lon = sqlite3_column_double(s, 8);
    scpy(r->name, sizeof r->name, col_t(s, 9));
  }
  return n;
}

/* municipality-level: populated places and the admin levels that ARE
 * municipalities (ADM3-5: communes, Gemeinden, 市区町村 in some countries). */
static int is_locality(const prow *r) {
  if (!strcmp(r->fclass, "P")) {
    /* sections of a city and places that no longer exist are not localities */
    static const char *SKIP[] = { "PPLX", "PPLH", "PPLQ", "PPLW", "PPLCH", NULL };
    for (int i = 0; SKIP[i]; i++) if (!strcmp(r->fcode, SKIP[i])) return 0;
    return 1;
  }
  return !strcmp(r->fcode, "ADM3") || !strcmp(r->fcode, "ADM4") ||
         !strcmp(r->fcode, "ADM5") || !strcmp(r->fcode, "ADMD");
}

#define MAXC 256

/* choose ONE among candidates: the most populous, if every candidate lies
 * within `radius_km` of it; else ambiguous. Returns index or -1. */
static int pick_one(const prow *v, int n, double radius_km) {
  if (n <= 0) return -1;
  int best = 0;
  for (int i = 1; i < n; i++) {
    if (v[i].pop > v[best].pop) best = i;
    else if (v[i].pop == v[best].pop && !strcmp(v[i].fclass, "P") &&
             strcmp(v[best].fclass, "P")) best = i;
  }
  for (int i = 0; i < n; i++)
    if (km_between(v[i].lat, v[i].lon, v[best].lat, v[best].lon) > radius_km)
      return -1;
  return best;
}

static void hit_from_place(lg_hit *h, const prow *r, lg_precision pr, int ncand) {
  memset(h, 0, sizeof *h);
  h->lat = r->lat; h->lon = r->lon; h->precision = pr;
  scpy(h->cc, sizeof h->cc, r->cc);
  SNPF(h->dataset, sizeof h->dataset, "geonames");
  SNPF(h->matched, sizeof h->matched, "%s (%s %s%s%s, geonameid %ld)", r->name,
           r->cc, r->a1, r->a2[0] ? "." : "", r->a2, r->id);
  scpy(h->kind, sizeof h->kind, r->fcode);
  h->pop = r->pop;
  h->candidates = ncand;
}

/* places named `name` in cc, filtered to localities and admin codes. */
static int locality_cands(lg_conn *c, const char *cc, const char *name,
                          const char *a1, const char *a2, prow *out, int max) {
  char k[256];
  lg_key(name, k, sizeof k);
  if (!k[0]) return 0;
  sqlite3_stmt *s = stq(c, SQL_PLACES);
  if (!s) return 0;
  bind_t(s, 1, k); bind_t(s, 2, cc);
  prow *all = malloc(sizeof *all * MAXC);
  if (!all) return 0;
  int n = read_places(s, all, MAXC);
  if (n > MAXC) n = MAXC;
  int m = 0;
  for (int i = 0; i < n && m < max; i++) {
    if (!is_locality(&all[i])) continue;
    if (a1 && *a1 && strcmp(all[i].a1, a1)) continue;
    if (a2 && *a2 && strcmp(all[i].a2, a2)) continue;
    /* one place listed twice (its name and an alternate fold alike) */
    int dup = 0;
    for (int j = 0; j < m; j++) if (out[j].id == all[i].id) dup = 1;
    if (!dup) out[m++] = all[i];
  }
  free(all);
  return m;
}

/* ── postcodes ─────────────────────────────────────────────────────────── */
typedef struct {
  char cc[3], place[128], pkey[128], a1code[24], a1name[96], a2code[48];
  double lat, lon;
} pcrow;
static const char *SQL_POSTAL =
  "SELECT cc,place,pkey,a1code,a1name,a2code,lat,lon FROM postal WHERE key=?1 AND cc=?2";
static const char *SQL_POSTAL_ANY =
  "SELECT cc,place,pkey,a1code,a1name,a2code,lat,lon FROM postal WHERE key=?1 LIMIT 200";

static int postal_rows(lg_conn *c, const char *cc, const char *code, pcrow *v, int max) {
  char k[40];
  postcode_key(code, k, sizeof k);
  if (strlen(k) < 3) return 0;
  sqlite3_stmt *s = stq(c, cc && *cc ? SQL_POSTAL : SQL_POSTAL_ANY);
  if (!s) return 0;
  bind_t(s, 1, k);
  if (cc && *cc) bind_t(s, 2, cc);
  int n = 0;
  while (sqlite3_step(s) == SQLITE_ROW && n < max) {
    pcrow *r = &v[n++];
    memset(r, 0, sizeof *r);
    scpy(r->cc, sizeof r->cc, col_t(s, 0));
    scpy(r->place, sizeof r->place, col_t(s, 1));
    scpy(r->pkey, sizeof r->pkey, col_t(s, 2));
    scpy(r->a1code, sizeof r->a1code, col_t(s, 3));
    scpy(r->a1name, sizeof r->a1name, col_t(s, 4));
    scpy(r->a2code, sizeof r->a2code, col_t(s, 5));
    r->lat = sqlite3_column_double(s, 6);
    r->lon = sqlite3_column_double(s, 7);
    if (!isfinite(r->lat) || !isfinite(r->lon) || (r->lat == 0 && r->lon == 0)) n--;
  }
  return n;
}

static void hit_from_postal(lg_hit *h, const pcrow *r, const char *code, int ncand) {
  memset(h, 0, sizeof *h);
  h->lat = r->lat; h->lon = r->lon; h->precision = LG_P_POSTCODE;
  scpy(h->cc, sizeof h->cc, r->cc);
  SNPF(h->dataset, sizeof h->dataset, "geonames-postal");
  SNPF(h->matched, sizeof h->matched, "%s %s (%s%s%s)", r->cc, code, r->place,
           r->a1name[0] ? ", " : "", r->a1name);
  SNPF(h->kind, sizeof h->kind, "postcode");
  h->candidates = ncand;
}

/* ── Japan: 町字 / 街区 ─────────────────────────────────────────────────── */
static const char *SQL_JP_CITY_P = "SELECT city FROM jp_city WHERE pref=?1 AND ckey=?2";
static const char *SQL_JP_CITY_ANY = "SELECT pref, city FROM jp_city WHERE ckey=?1 LIMIT 8";
static const char *SQL_JP_TOWN =
  "SELECT town, lat, lon FROM jp_town WHERE pref=?1 AND city=?2 AND tkey=?3 LIMIT 2";
static const char *SQL_JP_KOAZA =
  "SELECT DISTINCT koaza FROM jp_block WHERE pref=?1 AND city=?2 AND tkey=?3 AND koaza<>''";
static const char *SQL_JP_BLOCK =
  "SELECT lat, lon, koaza FROM jp_block WHERE pref=?1 AND city=?2 AND tkey=?3 AND block=?4"
  " AND koaza=?5 LIMIT 3";

/* byte offsets of UTF-8 character boundaries of s (at most `max`) */
static int u8_bounds(const char *s, size_t *b, int max) {
  int n = 0;
  size_t i = 0;
  while (s[i] && n < max) {
    unsigned cp; int k = u8_dec((const unsigned char *)s + i, &cp);
    if (!k) break;
    i += (size_t)k;
    b[n++] = i;
  }
  return n;
}

typedef struct {
  char pref[32], city[96], town[128], tkey[128], koaza[96], block[32];
  double lat, lon;
  lg_precision pr;
  int towns_matched;
} jp_res;

/* Longest prefix of `s` that is a city of `pref` (or of any prefecture when
 * pref is ""). Fills r->pref/city, returns bytes consumed (0: none,
 * -1: the name is a city in more than one prefecture). */
static int jp_match_city(lg_conn *c, const char *pref, const char *s, jp_res *r) {
  size_t b[40];
  int nb = u8_bounds(s, b, 40);
  for (int i = nb - 1; i >= 0; i--) {
    char k[256];
    if (b[i] >= sizeof k) continue;
    memcpy(k, s, b[i]); k[b[i]] = 0;
    if (*pref) {
      sqlite3_stmt *st = stq(c, SQL_JP_CITY_P);
      if (!st) return 0;
      bind_t(st, 1, pref); bind_t(st, 2, k);
      if (sqlite3_step(st) == SQLITE_ROW) {
        scpy(r->pref, sizeof r->pref, pref);
        scpy(r->city, sizeof r->city, col_t(st, 0));
        return (int)b[i];
      }
    } else {
      sqlite3_stmt *st = stq(c, SQL_JP_CITY_ANY);
      if (!st) return 0;
      bind_t(st, 1, k);
      int n = 0;
      char p0[32] = "", c0[96] = "";
      while (sqlite3_step(st) == SQLITE_ROW) {
        if (!n) { scpy(p0, sizeof p0, col_t(st, 0)); scpy(c0, sizeof c0, col_t(st, 1)); }
        else if (strcmp(p0, col_t(st, 0))) { n = 2; break; }
        n = 1;
      }
      if (n == 2) return -1;
      if (n == 1) {
        scpy(r->pref, sizeof r->pref, p0);
        scpy(r->city, sizeof r->city, c0);
        return (int)b[i];
      }
    }
  }
  return 0;
}

static int jp_town_row(lg_conn *c, const jp_res *r, const char *tkey,
                       char *town, size_t tcap, double *lat, double *lon) {
  sqlite3_stmt *st = stq(c, SQL_JP_TOWN);
  if (!st) return 0;
  bind_t(st, 1, r->pref); bind_t(st, 2, r->city); bind_t(st, 3, tkey);
  if (sqlite3_step(st) != SQLITE_ROW) return 0;
  scpy(town, tcap, col_t(st, 0));
  if (sqlite3_column_type(st, 1) == SQLITE_NULL) { *lat = NAN; *lon = NAN; }
  else { *lat = sqlite3_column_double(st, 1); *lon = sqlite3_column_double(st, 2); }
  return 1;
}

/* After the city: the longest 町字 prefix, then 「N丁目」 for a bare number
 * ("永田町1-7" -> 永田町1丁目), then 小字, then the 街区 / 地番 number. */
static void jp_match_rest(lg_conn *c, const char *s, jp_res *r) {
  size_t b[64];
  int nb = u8_bounds(s, b, 64);
  int used = 0;
  for (int i = nb - 1; i >= 0; i--) {
    char k[256], town[128];
    double la, lo;
    if (b[i] >= sizeof k) continue;
    memcpy(k, s, b[i]); k[b[i]] = 0;
    if (jp_town_row(c, r, k, town, sizeof town, &la, &lo)) {
      scpy(r->tkey, sizeof r->tkey, k);
      scpy(r->town, sizeof r->town, town);
      r->lat = la; r->lon = lo;
      used = (int)b[i];
      r->towns_matched = 1;
      break;
    }
  }
  if (!r->towns_matched) {
    /* "永田町1-6-1": the town exists only as 永田町N丁目, so no prefix of the
     * text is a town; the number after the name is its 丁目 */
    const char *d = s;
    while (*d && !isdigit((unsigned char)*d)) d++;
    if (*d && d > s) {
      const char *e = d;
      while (isdigit((unsigned char)*e)) e++;
      if (*e == '-' || !*e) {
        char k[256], town[128];
        double la, lo;
        SNPF(k, sizeof k, "%.*s%.*s" U_CHOME, (int)(d - s), s, (int)(e - d), d);
        if (jp_town_row(c, r, k, town, sizeof town, &la, &lo)) {
          scpy(r->tkey, sizeof r->tkey, k);
          scpy(r->town, sizeof r->town, town);
          r->lat = la; r->lon = lo;
          used = (int)(e - s) + (*e == '-' ? 1 : 0);
          r->towns_matched = 1;
        }
      }
    }
  }
  if (!r->towns_matched) return;
  const char *q = s + used;
  /* 永田町 + "1-7-1" or "1丁目": try the 丁目 town */
  if (isdigit((unsigned char)*q) && !strstr(r->tkey, U_CHOME)) {
    const char *e = q;
    while (isdigit((unsigned char)*e)) e++;
    if (*e == '-' || !*e || starts(e, U_CHOME)) {
      char k[256], town[128];
      double la, lo;
      SNPF(k, sizeof k, "%s%.*s" U_CHOME, r->tkey, (int)(e - q), q);
      if (jp_town_row(c, r, k, town, sizeof town, &la, &lo)) {
        scpy(r->tkey, sizeof r->tkey, k);
        scpy(r->town, sizeof r->town, town);
        r->lat = la; r->lon = lo;
        q = e;
        if (starts(q, U_CHOME)) q += 6;
        if (*q == '-') q++;
      }
    }
  } else if (starts(q, U_CHOME)) q += 6;
  if (*q == '-') q++;
  if (isfinite(r->lat)) r->pr = LG_P_TOWN;
  /* 小字 (when this town has any) */
  if (starts(q, "\xe5\xad\x97")) q += 3;                    /* 字 */
  {
    sqlite3_stmt *st = stq(c, SQL_JP_KOAZA);
    if (st) {
      bind_t(st, 1, r->pref); bind_t(st, 2, r->city); bind_t(st, 3, r->tkey);
      size_t best = 0;
      while (sqlite3_step(st) == SQLITE_ROW) {
        const char *kz = col_t(st, 0);
        size_t L = strlen(kz);
        if (L > best && !strncmp(q, kz, L)) { best = L; scpy(r->koaza, sizeof r->koaza, kz); }
      }
      q += best;
    }
  }
  /* 街区 / 地番 */
  if (isdigit((unsigned char)*q)) {
    const char *e = q;
    while (isdigit((unsigned char)*e)) e++;
    SNPF(r->block, sizeof r->block, "%.*s", (int)(e - q), q);
    sqlite3_stmt *st = stq(c, SQL_JP_BLOCK);
    if (st) {
      bind_t(st, 1, r->pref); bind_t(st, 2, r->city); bind_t(st, 3, r->tkey);
      bind_t(st, 4, r->block); bind_t(st, 5, r->koaza);
      int n = 0;
      double la = 0, lo = 0;
      while (sqlite3_step(st) == SQLITE_ROW) {
        if (!n) { la = sqlite3_column_double(st, 0); lo = sqlite3_column_double(st, 1); }
        n++;
      }
      if (n == 1) { r->lat = la; r->lon = lo; r->pr = LG_P_BLOCK; }
    }
  }
}

/* GeoNames point of a Japanese municipality (or prefecture when city is
 * NULL), matched by its Japanese name inside the prefecture. */
static int jp_geonames(lg_conn *c, const char *pref, const char *city, prow *out) {
  char a1[24] = "";
  if (pref && *pref) admin_code(c, "JP", 1, NULL, pref, a1, sizeof a1);
  prow *v = malloc(sizeof *v * MAXC);
  if (!v) return 0;
  int n = 0, ok = 0;
  if (city && *city) {
    n = locality_cands(c, "JP", city, a1[0] ? a1 : NULL, NULL, v, MAXC);
    if (n == 0) {                        /* municipality as ADM2 */
      char k[256];
      lg_key(city, k, sizeof k);
      sqlite3_stmt *s = stq(c, SQL_PLACES);
      if (s) {
        bind_t(s, 1, k); bind_t(s, 2, "JP");
        prow *all = malloc(sizeof *all * MAXC);
        if (all) {
          int m = read_places(s, all, MAXC);
          if (m > MAXC) m = MAXC;
          for (int i = 0; i < m && n < MAXC; i++)
            if (!strcmp(all[i].fcode, "ADM2") && (!a1[0] || !strcmp(all[i].a1, a1)))
              v[n++] = all[i];
          free(all);
        }
      }
    }
    int i = pick_one(v, n, 15);
    if (i >= 0) { *out = v[i]; ok = 1; }
  } else if (a1[0]) {
    char k[256];
    lg_key(pref, k, sizeof k);
    sqlite3_stmt *s = stq(c, SQL_PLACES);
    if (s) {
      bind_t(s, 1, k); bind_t(s, 2, "JP");
      n = read_places(s, v, MAXC);
      if (n > MAXC) n = MAXC;
      for (int i = 0; i < n; i++)
        if (!strcmp(v[i].fcode, "ADM1")) { *out = v[i]; ok = 1; break; }
    }
  }
  free(v);
  return ok;
}

/* Japanese one-line address. Returns LG_OK with the deepest level found. */
static int jp_lookup(lg_conn *c, const char *text, int allow_admin, lg_hit *out) {
  char pref[32], rest[1024];
  lg_jp_split_pref(text, pref, sizeof pref, rest, sizeof rest);
  jp_res r;
  memset(&r, 0, sizeof r);
  r.lat = r.lon = NAN;
  int used = jp_match_city(c, pref, rest, &r);
  if (used < 0) return LG_AMBIGUOUS;
  if (used > 0) {
    jp_match_rest(c, rest + used, &r);
    if (r.pr == LG_P_BLOCK || r.pr == LG_P_TOWN) {
      memset(out, 0, sizeof *out);
      out->lat = r.lat; out->lon = r.lon; out->precision = r.pr;
      SNPF(out->cc, sizeof out->cc, "JP");
      SNPF(out->dataset, sizeof out->dataset, r.pr == LG_P_BLOCK ? "mlit-isj-a" : "mlit-isj-b");
      SNPF(out->matched, sizeof out->matched, "%s%s%s%s%s%s",
               r.pref, r.city, r.town, r.koaza, r.pr == LG_P_BLOCK ? " " : "",
               r.pr == LG_P_BLOCK ? r.block : "");
      scpy(out->kind, sizeof out->kind, r.pr == LG_P_BLOCK ? "block" : "town");
      out->candidates = 1;
      return LG_OK;
    }
  }
  prow p;
  if (r.city[0] && jp_geonames(c, r.pref, r.city, &p)) {
    hit_from_place(out, &p, LG_P_CITY, 1);
    SNPF(out->matched + strlen(out->matched),
             sizeof out->matched - strlen(out->matched), " = %s%s", r.pref, r.city);
    return LG_OK;
  }
  if (!r.city[0] && *rest) {
    /* no city list hit: a municipality GeoNames knows (政令市 without ward) */
    size_t b[40];
    int nb = u8_bounds(rest, b, 40);
    for (int i = nb - 1; i >= 1; i--) {
      char k[256];
      if (b[i] >= sizeof k) continue;
      memcpy(k, rest, b[i]); k[b[i]] = 0;
      if (jp_geonames(c, pref, k, &p)) {
        hit_from_place(out, &p, LG_P_CITY, 1);
        return LG_OK;
      }
    }
  }
  if (allow_admin && pref[0] && jp_geonames(c, pref, NULL, &p)) {
    hit_from_place(out, &p, LG_P_ADMIN, 1);
    return LG_OK;
  }
  return LG_MISS;
}

/* ── one-line generic address: "..., City, ST 12345[, Country]" ───────── */
static void trim(char *s) {
  size_t L = strlen(s);
  while (L && (s[L - 1] == ' ' || s[L - 1] == ',' || s[L - 1] == '\t')) s[--L] = 0;
  size_t i = 0;
  while (s[i] == ' ' || s[i] == '\t' || s[i] == ',') i++;
  if (i) memmove(s, s + i, L - i + 1);
}

/* The last comma-separated components of `text`: an optional country, a
 * "<region> <postcode>" or "<postcode>" component, then the locality. Fills
 * only what is empty in q. Returns 1 when it found a locality or postcode. */
static int parse_line(lg_conn *c, const char *text, lg_query *q) {
  char buf[400];
  scpy(buf, sizeof buf, text);
  char *comp[12];
  int n = 0;
  char *save = NULL;
  for (char *t = strtok_r(buf, ",;\n", &save); t && n < 12; t = strtok_r(NULL, ",;\n", &save)) {
    trim(t);
    if (*t) comp[n++] = t;
  }
  if (n < 2) return 0;              /* a bare street line names no place */
  int i = n - 1;
  char cc[3];
  if (country_of(c, comp[i], cc)) {
    if (!q->cc[0]) { scpy(q->cc, sizeof q->cc, cc);
                     SNPF(q->cc_basis, sizeof q->cc_basis, "address-text"); }
    i--;
  }
  if (i < 1) return 0;
  /* "<words> <postcode>" — the postcode is the trailing token(s) with a digit */
  char *last = comp[i];
  char *sp = strrchr(last, ' ');
  int found = 0;
  if (sp && strpbrk(sp + 1, "0123456789")) {
    char pc[32];
    scpy(pc, sizeof pc, sp + 1);
    *sp = 0;
    trim(last);
    /* a two-token postcode (GB "SW1A 1AA", CA "K1A 0B1") */
    char *sp2 = strrchr(last, ' ');
    if (sp2 && strpbrk(sp2 + 1, "0123456789") && strlen(sp2 + 1) <= 4) {
      char pc2[40];
      SNPF(pc2, sizeof pc2, "%s %s", sp2 + 1, pc);
      scpy(pc, sizeof pc, pc2);
      *sp2 = 0; trim(last);
    }
    if (!q->postcode[0]) scpy(q->postcode, sizeof q->postcode, pc);
    if (*last && !q->admin1[0]) scpy(q->admin1, sizeof q->admin1, last);
    found = 1;
    i--;
  } else if (strpbrk(last, "0123456789") && !strchr(last, ' ')) {
    if (!q->postcode[0]) scpy(q->postcode, sizeof q->postcode, last);
    found = 1;
    i--;
  } else if (n >= 3 && i >= 2) {
    /* "City, Region" */
    if (!q->admin1[0]) scpy(q->admin1, sizeof q->admin1, last);
    i--;
  }
  if (i >= 1 || (found && i >= 0)) {
    if (i >= 0 && !strpbrk(comp[i], "0123456789") && !q->locality[0]) {
      scpy(q->locality, sizeof q->locality, comp[i]);
      found = 1;
    }
  }
  return found;
}

/* ── strict lookup ─────────────────────────────────────────────────────── */
static int is_boolish(const char *v) {
  static const char *B[] = { "y", "n", "yes", "no", "true", "false", "0", "1",
                             "none", "null", "unknown", "n/a", "na", "-", NULL };
  for (int i = 0; B[i]; i++) if (!strcasecmp(v, B[i])) return 1;
  return 0;
}

int localgeo_lookup(const lg_query *qin, lg_hit *out) {
  lg_conn *c = conn_get();
  if (!c) return LG_NO_INDEX;
  lg_query qq = *qin, *q = &qq;
  memset(out, 0, sizeof *out);

  /* Japanese text goes through the 町字/街区 matcher */
  if ((!q->cc[0] || !strcmp(q->cc, "JP")) &&
      (lg_has_cjk(q->text) || lg_has_cjk(q->locality))) {
    char line[700];
    SNPF(line, sizeof line, "%s%s%s%s", q->admin1, q->admin2,
             lg_has_cjk(q->locality) && !strstr(q->text, q->locality) ? q->locality : "",
             q->text);
    int st = jp_lookup(c, line, 0, out);
    if (st == LG_OK) return LG_OK;
    if (st == LG_AMBIGUOUS) return st;
    /* fall through to the JP postcode */
    if (!q->cc[0] && lg_has_cjk(line)) { SNPF(q->cc, sizeof q->cc, "JP");
      SNPF(q->cc_basis, sizeof q->cc_basis, "japanese-address-text"); }
  }
  if (q->text[0] && !q->locality[0] && !q->postcode[0] && !lg_has_cjk(q->text))
    parse_line(c, q->text, q);

  /* INSEE commune code (France): a code lookup, not a name match */
  if (q->insee[0] && (!q->cc[0] || !strcmp(q->cc, "FR"))) {
    sqlite3_stmt *s = stq(c, "SELECT p.id,p.cc,p.fclass,p.fcode,p.a1,p.a2,p.pop,p.lat,p.lon,p.name"
                             " FROM place p WHERE p.cc='FR' AND p.fcode='ADM4' AND p.a4=?1");
    if (s) {
      bind_t(s, 1, q->insee);
      prow r[4];
      int n = read_places(s, r, 4);
      if (n == 1) { hit_from_place(out, &r[0], LG_P_CITY, 1); return LG_OK; }
    }
  }

  int saw_ambiguous = 0;
  prow *v = malloc(sizeof *v * MAXC);
  if (!v) return LG_MISS;
  int result = LG_MISS;

  /* resolve admin1 / admin2 codes inside a known country */
  char a1[24] = "", a2[48] = "";
  if (q->cc[0] && q->admin1[0] && !is_boolish(q->admin1))
    if (admin_code(c, q->cc, 1, NULL, q->admin1, a1, sizeof a1) > 1) a1[0] = 0;
  if (q->cc[0] && q->admin2[0] && !is_boolish(q->admin2)) {
    char full[64];
    if (a1[0]) {
      if (admin_code(c, q->cc, 2, a1, q->admin2, full, sizeof full) == 1) {
        const char *dot = strrchr(full, '.');
        scpy(a2, sizeof a2, dot ? dot + 1 : full);
      }
    } else if (!q->admin1[0] && admin_code(c, q->cc, 2, NULL, q->admin2, full, sizeof full) == 1) {
      /* a second-level name unique in its country (a French département)
       * names its first level too: "76.30" */
      const char *dot = strchr(full, '.');
      if (dot) {
        SNPF(a1, sizeof a1, "%.*s", (int)(dot - full), full);
        scpy(a2, sizeof a2, dot + 1);
      }
    }
  }

  /* locality candidates (only inside an established country) */
  int nloc = 0;
  if (q->locality[0] && !is_boolish(q->locality) && q->cc[0])
    nloc = locality_cands(c, q->cc, q->locality, a1[0] ? a1 : NULL, a2[0] ? a2 : NULL, v, MAXC);

  /* postcode; a US ZIP+4 written without its dash ("330124925") is the
   * ZIP 33012 plus a delivery segment the postal file does not carry */
  if (!strcmp(q->cc, "US") && strlen(q->postcode) == 9 &&
      strspn(q->postcode, "0123456789") == 9)
    q->postcode[5] = 0;
  if (q->postcode[0]) {
    pcrow pr[64];
    int np = 0;
    if (q->cc[0]) {
      if (postcode_valid(c, q->cc, q->postcode)) np = postal_rows(c, q->cc, q->postcode, pr, 64);
    } else if (q->locality[0]) {
      /* no country: a postcode + locality pair agreeing in exactly ONE country */
      pcrow all[64];
      int na = postal_rows(c, NULL, q->postcode, all, 64);
      char lk[256];
      lg_key(q->locality, lk, sizeof lk);
      char agree[3] = "";
      int ncc = 0;
      for (int i = 0; i < na; i++) {
        int ok = !strcmp(all[i].pkey, lk);
        if (!ok) {
          prow lv[16];
          int m = locality_cands(c, all[i].cc, q->locality, NULL, NULL, lv, 16);
          for (int j = 0; j < m && !ok; j++)
            if (km_between(lv[j].lat, lv[j].lon, all[i].lat, all[i].lon) <= 30) ok = 1;
        }
        if (!ok) continue;
        if (strcmp(agree, all[i].cc)) { ncc++; scpy(agree, sizeof agree, all[i].cc); }
        if (np < 64) pr[np++] = all[i];
      }
      if (ncc != 1) np = 0;
      else {
        scpy(q->cc, sizeof q->cc, agree);
        SNPF(q->cc_basis, sizeof q->cc_basis, "postcode+locality agree");
      }
    }
    if (np > 0) {
      /* the rows naming the locality, when one is given and some do */
      int sel[64], ns = 0;
      if (q->locality[0]) {
        char lk[256];
        lg_key(q->locality, lk, sizeof lk);
        for (int i = 0; i < np; i++) if (!strcmp(pr[i].pkey, lk)) sel[ns++] = i;
      }
      if (!ns) for (int i = 0; i < np; i++) sel[ns++] = i;
      int ok = 1;
      for (int i = 1; i < ns; i++)
        if (km_between(pr[sel[0]].lat, pr[sel[0]].lon, pr[sel[i]].lat, pr[sel[i]].lon) > 10) ok = 0;
      if (ok) {
        /* a locality that exists in the country but nowhere near: conflict */
        if (nloc > 0) {
          int near = 0;
          for (int j = 0; j < nloc; j++)
            if (km_between(v[j].lat, v[j].lon, pr[sel[0]].lat, pr[sel[0]].lon) <= 50) near = 1;
          if (!near) { free(v); return LG_CONFLICT; }
        }
        hit_from_postal(out, &pr[sel[0]], q->postcode, np);
        free(v);
        return LG_OK;
      }
      saw_ambiguous = 1;
    }
  }

  if (!q->cc[0] && (q->locality[0] || q->admin2[0])) { free(v); return LG_NO_COUNTRY; }

  if (nloc > 0) {
    int i = pick_one(v, nloc, 25);
    if (i >= 0) { hit_from_place(out, &v[i], LG_P_CITY, nloc); free(v); return LG_OK; }
    saw_ambiguous = 1;
  } else if (q->cc[0] && q->locality[0] && !a1[0] && q->admin1[0]) {
    /* the admin1 text did not resolve: do not drop the constraint silently */
  }

  /* county / district alone: its own GeoNames point, admin precision */
  if (result != LG_OK && q->cc[0] && a1[0] && a2[0] && !q->locality[0]) {
    sqlite3_stmt *s = stq(c, "SELECT p.id,p.cc,p.fclass,p.fcode,p.a1,p.a2,p.pop,p.lat,p.lon,p.name"
                             " FROM place p WHERE p.cc=?1 AND p.fcode='ADM2' AND p.a1=?2 AND p.a2=?3");
    if (s) {
      bind_t(s, 1, q->cc); bind_t(s, 2, a1); bind_t(s, 3, a2);
      prow r[4];
      int n = read_places(s, r, 4);
      if (n == 1) { hit_from_place(out, &r[0], LG_P_ADMIN, 1); free(v); return LG_OK; }
    }
  }
  free(v);
  return saw_ambiguous ? LG_AMBIGUOUS : result;
}

/* ── search box ────────────────────────────────────────────────────────── */
static lg_precision prec_of_place(const prow *r) {
  if (!strncmp(r->fcode, "PCL", 3)) return LG_P_COUNTRY;
  if (!strcmp(r->fcode, "ADM1") || !strcmp(r->fcode, "ADM2")) return LG_P_ADMIN;
  return LG_P_CITY;
}

/* search ranking: the most populous first (Paris FR before Paris TX); a
 * place GeoNames gives no population sorts after every populated one */
static int rank_cmp(const void *a, const void *b) {
  const lg_hit *x = a, *y = b;
  if (x->pop != y->pop) return x->pop < y->pop ? 1 : -1;
  return (int)y->precision - (int)x->precision;
}

static int add_hit(lg_hit *hits, int n, int max, const lg_hit *h) {
  for (int i = 0; i < n; i++)
    if (km_between(hits[i].lat, hits[i].lon, h->lat, h->lon) < 0.05) return n;
  if (n < max) hits[n++] = *h;
  return n;
}

int localgeo_search(const char *text, lg_hit *hits, int max) {
  lg_conn *c = conn_get();
  if (!c || !text || max <= 0) return 0;
  int n = 0;
  char t[400];
  scpy(t, sizeof t, text);
  trim(t);
  if (!t[0]) return 0;

  if (lg_has_cjk(t)) {
    lg_hit h;
    if (jp_lookup(c, t, 1, &h) == LG_OK) n = add_hit(hits, n, max, &h);
  }
  /* a postcode alone */
  {
    char k[40];
    postcode_key(t, k, sizeof k);
    int digits = 0;
    for (const char *p = k; *p; p++) if (isdigit((unsigned char)*p)) digits++;
    if (digits >= 3 && strlen(t) <= 12 && !lg_has_cjk(t)) {
      pcrow pr[32];
      int np = postal_rows(c, NULL, t, pr, 32);
      for (int i = 0; i < np; i++) {
        lg_hit h;
        hit_from_postal(&h, &pr[i], t, np);
        n = add_hit(hits, n, max, &h);
      }
      if (n) return n;
    }
  }
  /* the whole text as a name, then "<name>, <filters...>" */
  prow *v = malloc(sizeof *v * 400);
  if (!v) return n;
  char first[200] = "", cc[3] = "", a1[24] = "";
  {
    char buf[400];
    scpy(buf, sizeof buf, t);
    char *save = NULL;
    char *tok = strtok_r(buf, ",", &save);
    if (tok) { scpy(first, sizeof first, tok); trim(first); }
    for (char *f = strtok_r(NULL, ",", &save); f; f = strtok_r(NULL, ",", &save)) {
      trim(f);
      char x[3];
      if (!cc[0] && country_of(c, f, x)) { scpy(cc, sizeof cc, x); continue; }
      if (cc[0] && !a1[0]) admin_code(c, cc, 1, NULL, f, a1, sizeof a1);
      else if (!a1[0]) {
        /* "Portland, OR": the region code names the country when it is unique */
        sqlite3_stmt *s = stq(c, "SELECT DISTINCT cc, code FROM admin_name WHERE level=1 AND key=?1 LIMIT 3");
        char k[200];
        lg_key(f, k, sizeof k);
        if (s) {
          bind_t(s, 1, k);
          int m = 0;
          char c0[3] = "", a0[24] = "";
          while (sqlite3_step(s) == SQLITE_ROW) {
            if (!m) { scpy(c0, sizeof c0, col_t(s, 0)); scpy(a0, sizeof a0, col_t(s, 1)); }
            m++;
          }
          if (m == 1) { scpy(cc, sizeof cc, c0); scpy(a1, sizeof a1, a0); }
        }
      }
    }
  }
  /* "Lyon France" with no comma: a trailing country word */
  if (!cc[0] && !strchr(t, ',')) {
    char *sp = strrchr(first, ' ');
    char x[3];
    if (sp && country_of(c, sp + 1, x)) { scpy(cc, sizeof cc, x); *sp = 0; trim(first); }
  }
  char k[256];
  lg_key(first, k, sizeof k);
  if (k[0]) {
    sqlite3_stmt *s = stq(c, cc[0] ? SQL_PLACES : SQL_PLACES_ANY);
    if (s) {
      bind_t(s, 1, k);
      if (cc[0]) bind_t(s, 2, cc);
      int m = read_places(s, v, 400);
      if (m > 400) m = 400;
      lg_hit tmp[64];
      int nt = 0;
      for (int i = 0; i < m && nt < 64; i++) {
        prow *r = &v[i];
        int ok = is_locality(r) || !strncmp(r->fcode, "PCL", 3) ||
                 !strcmp(r->fcode, "ADM1") || !strcmp(r->fcode, "ADM2");
        if (!ok) continue;
        if (a1[0] && strcmp(r->a1, a1)) continue;
        lg_hit h;
        hit_from_place(&h, r, prec_of_place(r), m);
        scpy(h.matched, sizeof h.matched, r->name);
        if (r->a1[0] || r->cc[0]) {
          size_t L = strlen(h.matched);
          SNPF(h.matched + L, sizeof h.matched - L, ", %s%s%s", r->a1,
                   r->a1[0] ? ", " : "", r->cc);
        }
        int dup = 0;
        for (int j = 0; j < nt; j++)
          if (km_between(tmp[j].lat, tmp[j].lon, h.lat, h.lon) < 1) {
            dup = 1;
            if (h.pop > tmp[j].pop) tmp[j] = h;
          }
        if (!dup) tmp[nt++] = h;
      }
      qsort(tmp, (size_t)nt, sizeof *tmp, rank_cmp);
      for (int i = 0; i < nt; i++) n = add_hit(hits, n, max, &tmp[i]);
    }
  }
  free(v);
  /* a one-line street address: what parse_line + the strict lookup find */
  if (n == 0 && !lg_has_cjk(t)) {
    lg_query q;
    memset(&q, 0, sizeof q);
    scpy(q.text, sizeof q.text, t);
    if (cc[0]) scpy(q.cc, sizeof q.cc, cc);
    lg_hit h;
    if (localgeo_lookup(&q, &h) == LG_OK) n = add_hit(hits, n, max, &h);
  }
  return n;
}

char *localgeo_search_json(const char *q) {
  lg_hit hits[8];
  int n = localgeo_search(q, hits, 8);
  if (n <= 0) return NULL;
  cJSON *o = cJSON_CreateObject(), *arr = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    cJSON *h = cJSON_CreateObject();
    cJSON_AddNumberToObject(h, "lat", hits[i].lat);
    cJSON_AddNumberToObject(h, "lon", hits[i].lon);
    cJSON_AddStringToObject(h, "display_name", hits[i].matched);
    cJSON_AddStringToObject(h, "type", hits[i].kind);
    char src[40];
    SNPF(src, sizeof src, "local:%s", hits[i].dataset);
    cJSON_AddStringToObject(h, "source", src);
    cJSON_AddStringToObject(h, "precision", localgeo_precision_name(hits[i].precision));
    cJSON_AddStringToObject(h, "dataset", hits[i].dataset);
    if (hits[i].cc[0]) cJSON_AddStringToObject(h, "country", hits[i].cc);
    cJSON_AddItemToArray(arr, h);
  }
  cJSON_AddItemToObject(o, "results", arr);
  char prov[40];
  SNPF(prov, sizeof prov, "local:%s", hits[0].dataset);
  cJSON_AddStringToObject(o, "provider", prov);
  char *j = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return j;
}

/* ── record fields -> query ────────────────────────────────────────────── */
enum { R_NONE, R_LOC, R_POST, R_A1, R_A2, R_CC, R_INSEE, R_TEXT };

typedef struct { const char *word; int role; } roleword;
/* suffixes of a normalised (lower-case, alphanumeric) key; longest first
 * within a role is not needed — the first suffix that matches wins, and the
 * table lists the compound words before their tails. */
static const roleword ROLES[] = {
  { "codecommuneinsee", R_INSEE }, { "codedelacommune", R_INSEE },
  { "codecommune", R_INSEE }, { "codcommune", R_INSEE }, { "inseecode", R_INSEE },
  { "codeinsee", R_INSEE }, { "insee", R_INSEE },
  { "libelledelacommune", R_LOC }, { "libellecommune", R_LOC },
  { "libcommune", R_LOC }, { "nomcommune", R_LOC }, { "communenom", R_LOC },
  { "commune", R_LOC }, { "municipality", R_LOC }, { "municipalite", R_LOC },
  { "municipio", R_LOC }, { "comune", R_LOC }, { "gemeindename", R_LOC },
  { "gemeinde", R_LOC }, { "cityname", R_LOC }, { "townname", R_LOC },
  { "citytown", R_LOC }, { "placename", R_LOC }, { "locality", R_LOC },
  { "localite", R_LOC }, { "stadt", R_LOC }, { "suburb", R_LOC },
  { "city", R_LOC }, { "town", R_LOC }, { "ort", R_LOC },
  { "\xe5\xb8\x82\xe5\x8c\xba\xe7\x94\xba\xe6\x9d\x91", R_LOC },   /* 市区町村 */
  { "\xe5\xb8\x82\xe7\x94\xba\xe6\x9d\x91", R_LOC },               /* 市町村 */
  { "zipcode", R_POST }, { "zipcd", R_POST }, { "zip5", R_POST }, { "zip", R_POST },
  { "postalcode", R_POST }, { "postcode", R_POST }, { "codepostal", R_POST },
  { "postnummer", R_POST }, { "postnr", R_POST }, { "plz", R_POST },
  { "\xe9\x83\xb5\xe4\xbe\xbf\xe7\x95\xaa\xe5\x8f\xb7", R_POST },   /* 郵便番号 */
  { "stateprovince", R_A1 }, { "stateabbr", R_A1 }, { "stateabr", R_A1 },
  { "statealpha", R_A1 }, { "statecode", R_A1 }, { "statename", R_A1 },
  { "state", R_A1 }, { "province", R_A1 }, { "provincia", R_A1 },
  { "prefecture", R_A1 },
  { "\xe9\x83\xbd\xe9\x81\x93\xe5\xba\x9c\xe7\x9c\x8c", R_A1 },     /* 都道府県 */
  { "countyname", R_A2 }, { "county", R_A2 }, { "departement", R_A2 },
  { "landkreis", R_A2 }, { "kreis", R_A2 },
  { "countrycode", R_CC }, { "countryname", R_CC }, { "countryiso2", R_CC },
  { "countryiso", R_CC }, { "country", R_CC }, { "pays", R_CC },
  { "fulladdress", R_TEXT }, { "streetaddress", R_TEXT }, { "siteaddress", R_TEXT },
  { "situsaddress", R_TEXT }, { "displayaddress", R_TEXT }, { "address", R_TEXT },
  { "adresse", R_TEXT }, { "addr", R_TEXT },
  { "\xe4\xbd\x8f\xe6\x89\x80", R_TEXT },                           /* 住所 */
  { "\xe6\x89\x80\xe5\x9c\xa8\xe5\x9c\xb0", R_TEXT },               /* 所在地 */
  { NULL, 0 } };

/* address groups that never stand for the record's location */
static int group_class(const char *g) {
  static const char *OWNER[] = { "owner", "own", "ownr", "taxpay", "taxpayer",
    "deed", "grantee", "grantor", "billing", "bill", "email", "domain", "ip",
    "mac", "web", "url", "birth", "residence", "residence", NULL };
  static const char *MAIL[] = { "mail", "mailing", "postal", "pstl", "po", "mailto", NULL };
  static const char *SITE[] = { "site", "situs", "phy", "physical", "prop",
    "property", "premise", "premises", "loc", "location", "facility", "fac", NULL };
  for (int i = 0; OWNER[i]; i++) if (!strncmp(g, OWNER[i], strlen(OWNER[i]))) return 3;
  for (int i = 0; MAIL[i]; i++) if (!strncmp(g, MAIL[i], strlen(MAIL[i]))) return 2;
  for (int i = 0; SITE[i]; i++) if (!strncmp(g, SITE[i], strlen(SITE[i]))) return 0;
  return 1;                                                /* neutral */
}

typedef struct {
  char name[32];
  int cls;
  char v[8][384];
  char key[8][96];
  int have;
} agroup;

/* The last segment of a flattened key, lower-cased alphanumerics, with
 * bnd[i] = 1 where a WORD starts (after _ - . space, at a lower->Upper or
 * digit->letter change). A role word must start on a word boundary or follow
 * a known address-group prefix: "VELOCITY", "capacity" and "ethnicity" end in
 * "city" and are not cities; "SITUSCITY" and "MAILCITY" are. */
static void key_split(const char *k, char *out, unsigned char *bnd, size_t cap) {
  const char *dot = strrchr(k, '.');
  const char *last = dot ? dot + 1 : k;
  size_t o = 0;
  int newword = 1;
  unsigned char prev = 0;
  for (const unsigned char *p = (const unsigned char *)last; *p && o + 1 < cap; p++) {
    if (*p >= 0x80) { bnd[o] = (unsigned char)newword; out[o++] = (char)*p; newword = 0; prev = *p; continue; }
    if (!isalnum(*p)) { newword = 1; prev = *p; continue; }
    int b = newword || (islower(prev) && isupper(*p)) || (isdigit(prev) && isalpha(*p));
    bnd[o] = (unsigned char)b;
    out[o++] = (char)tolower(*p);
    newword = 0;
    prev = *p;
  }
  out[o] = 0;
  /* CITY1, ADDRESS_2: the ordinal is not part of the role (ZIP5 keeps it) */
  if (!(o >= 4 && !strcmp(out + o - 4, "zip5")))
    while (o > 0 && isdigit((unsigned char)out[o - 1])) out[--o] = 0;
}

static int group_known(const char *g) {
  static const char *G[] = { "site", "situs", "phy", "physical", "prop", "property",
    "premise", "loc", "location", "facility", "fac", "mail", "mailing", "postal",
    "pstl", "po", "owner", "own", "ownr", "taxpay", "taxpayer", "deed", "vendor",
    "client", "business", "bus", "office", "home", "project", "permit", "incident",
    "store", "company", "agency", "provider", "school", "hospital", "full",
    "street", "primary", "physicaladdress", "postaladdress", "mailaddress",
    "siteaddress", "applicant", "licensee", "contractor", "registrant", "employer",
    "plnpermit", "member", "candidate", "contributor", "payee", "recipient",
    "kctp", "lib", "nom", "code", "cod", "libelle", "usps", "billing", NULL };
  for (int i = 0; G[i]; i++) if (!strcmp(g, G[i])) return 1;
  return 0;
}

static int value_text(const cJSON *v, char *out, size_t cap) {
  if (cJSON_IsString(v) && v->valuestring) {
    scpy(out, cap, v->valuestring);
    trim(out);
    return out[0] != 0;
  }
  if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    if (d == floor(d) && fabs(d) < 1e12) SNPF(out, cap, "%.0f", d);
    else return 0;
    return 1;
  }
  return 0;
}

/* tags that spell a country code or name but say something else on a row:
 * English two-letter words, and names shared with a US state or a city */
static const char *STOP_TAGS[] = { "it", "in", "no", "is", "be", "to", "do",
  "me", "my", "am", "an", "as", "at", "by", "go", "he", "hi", "id", "if", "of",
  "on", "or", "so", "up", "ai", "ad", "tv", "fm", "ml", "ms", "pr", "gis",
  "georgia", "jersey", "victoria", "washington", "jordan", "chad", "guinea",
  NULL };

static void cc_from_host(const char *url, char *cc, char *basis, size_t bcap) {
  cc[0] = 0;
  if (!url) return;
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  char host[256];
  size_t i = 0;
  while (h[i] && h[i] != '/' && h[i] != ':' && h[i] != '?' && i + 1 < sizeof host) {
    host[i] = (char)tolower((unsigned char)h[i]); i++;
  }
  host[i] = 0;
  const char *tld = strrchr(host, '.');
  if (!tld) return;
  tld++;
  static const char *GENERIC[] = { "io", "co", "tv", "me", "ai", "fm", "ly",
    "cc", "ws", "to", "gg", "sh", "ac", "la", "nu", "tk", "ml", "ga", "cf",
    "gq", "eu", "su", "app", "dev", NULL };
  for (int k = 0; GENERIC[k]; k++) if (!strcmp(tld, GENERIC[k])) return;
  if (!strcmp(tld, "gov") || !strcmp(tld, "mil") || !strcmp(tld, "us")) {
    SNPF(cc, 3, "US");
  } else if (strlen(tld) == 2) {
    if (!strcmp(tld, "uk")) SNPF(cc, 3, "GB");
    else { cc[0] = (char)toupper((unsigned char)tld[0]); cc[1] = (char)toupper((unsigned char)tld[1]); cc[2] = 0; }
  } else return;
  SNPF(basis, bcap, "host-tld:.%s", tld);
}

int localgeo_query_from_props(const cJSON *flat, const char *tags_json,
                              const char *record_type, const char *endpoint,
                              lg_query *q) {
  memset(q, 0, sizeof *q);
  if (!flat) return 0;
  agroup *g = calloc(12, sizeof *g);
  if (!g) return 0;
  int ng = 0, has_owner_key = 0;
  char ccfield[64] = "", ccfield_key[96] = "";
  char insee3[8] = "", insee3_key[96] = "", dept[8] = "", dept_key[96] = "";
  const cJSON *it;
  cJSON_ArrayForEach(it, flat) {
    if (!it->string) continue;
    /* the engine's own keys are not the record's */
    if (!strncmp(it->string, "geo_", 4) || !strcmp(it->string, "endpoint") ||
        !strcmp(it->string, "service") || !strcmp(it->string, "source_id") ||
        !strcmp(it->string, "query")) continue;
    char kn[96];
    unsigned char bnd[96];
    key_split(it->string, kn, bnd, sizeof kn);
    size_t kl = strlen(kn);
    if (strstr(kn, "owner") || strstr(kn, "ownr") || strstr(kn, "taxpayer") ||
        strstr(kn, "careof") || strstr(kn, "grantee") || !strncmp(kn, "own", 3))
      has_owner_key = 1;
    int role = R_NONE;
    size_t wl = 0;
    for (int i = 0; ROLES[i].word; i++) {
      wl = strlen(ROLES[i].word);
      if (kl < wl || strcmp(kn + kl - wl, ROLES[i].word)) continue;
      size_t at = kl - wl;
      char pre[96];
      memcpy(pre, kn, at); pre[at] = 0;
      if (at == 0 || bnd[at] || group_known(pre)) { role = ROLES[i].role; break; }
    }
    if (role == R_NONE) continue;
    char val[384];
    if (!value_text(it, val, sizeof val)) continue;
    if (strchr(val, '@') || strstr(val, "http") || is_boolish(val)) continue;
    char gname[32];
    size_t gl = kl - wl;
    if (gl >= sizeof gname) gl = sizeof gname - 1;
    memcpy(gname, kn, gl); gname[gl] = 0;
    /* "_" glue words of the group: client_, vendor_, mailing_ ... */
    if (role == R_CC) {
      if (group_class(gname) == 3) continue;
      if (!ccfield[0] && (!gname[0] || group_class(gname) <= 1)) {
        scpy(ccfield, sizeof ccfield, val);
        scpy(ccfield_key, sizeof ccfield_key, it->string);
      }
      continue;
    }
    if (role == R_INSEE) {
      size_t L = strlen(val);
      int ok = L == 5;
      for (size_t i = 0; ok && i < L; i++)
        if (!isdigit((unsigned char)val[i]) && !(i == 1 && (val[i] == 'A' || val[i] == 'B'))) ok = 0;
      if (!ok) {
        /* "code_de_la_commune":"009" beside "code_du_departement":"30" is
         * INSEE 30009, split in two columns: kept for the join below */
        if (L == 3 && isdigit((unsigned char)val[0]) && isdigit((unsigned char)val[1]) &&
            isdigit((unsigned char)val[2]) && !insee3[0]) {
          scpy(insee3, sizeof insee3, val);
          scpy(insee3_key, sizeof insee3_key, it->string);
        }
        continue;
      }
    }
    if (role == R_A2 && !dept[0] && strlen(val) == 2 &&
        ((isdigit((unsigned char)val[0]) && isdigit((unsigned char)val[1])) ||
         !strcmp(val, "2A") || !strcmp(val, "2B"))) {
      scpy(dept, sizeof dept, val);
      scpy(dept_key, sizeof dept_key, it->string);
      continue;                    /* a department CODE is not a name to match */
    }
    if (role == R_LOC || role == R_A1 || role == R_A2) {
      int letters = 0;
      for (const unsigned char *p = (const unsigned char *)val; *p; p++) if (isalpha(*p) || *p >= 0x80) letters++;
      if (letters < 2) continue;
    }
    int gi = -1;
    for (int i = 0; i < ng; i++) if (!strcmp(g[i].name, gname)) gi = i;
    if (gi < 0) {
      if (ng >= 12) continue;
      gi = ng++;
      scpy(g[gi].name, sizeof g[gi].name, gname);
      g[gi].cls = group_class(gname);
    }
    if (!g[gi].v[role][0]) {
      scpy(g[gi].v[role], sizeof g[gi].v[role], val);
      scpy(g[gi].key[role], sizeof g[gi].key[role], it->string);
      g[gi].have++;
    }
  }
  /* the group: site/neutral with the most parts; mailing only where it can
   * stand for the record (not a GIS feature, parcel or address point) */
  int gis = record_type && (strstr(record_type, "gis") || strstr(record_type, "parcel") ||
                            strstr(record_type, "address-point") || strstr(record_type, "feature") ||
                            strstr(record_type, "boundary"));
  /* 1. the SITE groups (situs, site, phy, location ...) together: a parcel
   *    table spells its site address SITUS_CITY + SITE_ZIP */
  int best = -1;
  {
    agroup site;
    memset(&site, 0, sizeof site);
    scpy(site.name, sizeof site.name, "site");
    for (int i = 0; i < ng; i++) {
      if (g[i].cls != 0) continue;
      for (int r = R_LOC; r <= R_TEXT; r++)
        if (!site.v[r][0] && g[i].v[r][0]) {
          scpy(site.v[r], sizeof site.v[r], g[i].v[r]);
          scpy(site.key[r], sizeof site.key[r], g[i].key[r]);
          site.have++;
        }
    }
    if (site.v[R_LOC][0] || site.v[R_POST][0] || site.v[R_INSEE][0] || site.v[R_TEXT][0]) {
      if (ng < 12) { g[ng] = site; best = ng++; }
    }
  }
  /* 2. otherwise the neutral group with the most parts — except in a GIS
   *    record that names an OWNER: there an unprefixed CITY/ZIP is, as
   *    measured on parcel layers, the owner's mailing address, not the
   *    feature's (2026-12-09: 115 of 4,175 ArcGIS rows whose own point is
   *    known landed >50 km from it on such fields). */
  int owner_refusal = 0;
  if (best < 0) {
    /* a group naming a PLACE (locality, postcode, code, address line) before
     * one that only names a region; then the one with more parts */
    #define PLACEY(x) ((x).v[R_LOC][0] || (x).v[R_POST][0] || (x).v[R_INSEE][0] || (x).v[R_TEXT][0])
    for (int i = 0; i < ng; i++) {
      if (g[i].cls != 1) continue;
      if (best < 0 || PLACEY(g[i]) > PLACEY(g[best]) ||
          (PLACEY(g[i]) == PLACEY(g[best]) && g[i].have > g[best].have)) best = i;
    }
    #undef PLACEY
    if (best >= 0 && gis && has_owner_key) { best = -1; owner_refusal = 1; }
  }
  /* 3. a mailing address, only where it can stand for the record */
  if (best < 0 && !gis) {
    for (int i = 0; i < ng; i++) {
      if (g[i].cls != 2) continue;
      if (best < 0 || g[i].have > g[best].have) best = i;
    }
  }
  if (owner_refusal) scpy(q->refusal, sizeof q->refusal, "owner_address");
  /* parts shared across groups: a county/state named once for the row */
  int got = 0;
  if (best >= 0) {
    agroup *b = &g[best];
    scpy(q->group, sizeof q->group, b->name);
    scpy(q->locality, sizeof q->locality, b->v[R_LOC]);
    scpy(q->postcode, sizeof q->postcode, b->v[R_POST]);
    scpy(q->admin1, sizeof q->admin1, b->v[R_A1]);
    scpy(q->admin2, sizeof q->admin2, b->v[R_A2]);
    scpy(q->insee, sizeof q->insee, b->v[R_INSEE]);
    scpy(q->text, sizeof q->text, b->v[R_TEXT]);
    for (int r = R_LOC; r <= R_TEXT; r++) {
      if (!b->key[r][0]) continue;
      size_t L = strlen(q->fields);
      SNPF(q->fields + L, sizeof q->fields - L, "%s%s", L ? "," : "", b->key[r]);
    }
    for (int i = 0; i < ng; i++) {
      if (i == best || g[i].cls >= 2) continue;
      for (int r = R_A1; r <= R_A2; r++) {
        char *dst = r == R_A1 ? q->admin1 : q->admin2;
        size_t cap = r == R_A1 ? sizeof q->admin1 : sizeof q->admin2;
        if (!dst[0] && g[i].v[r][0]) {
          scpy(dst, cap, g[i].v[r]);
          size_t L = strlen(q->fields);
          SNPF(q->fields + L, sizeof q->fields - L, ",%s", g[i].key[r]);
        }
      }
    }
    if (!q->insee[0] && insee3[0] && dept[0]) {
      SNPF(q->insee, sizeof q->insee, "%s%s", dept, insee3);
      size_t L = strlen(q->fields);
      SNPF(q->fields + L, sizeof q->fields - L, "%s%s+%s", L ? "," : "", dept_key, insee3_key);
    }
    got = q->locality[0] || q->postcode[0] || q->insee[0] || q->text[0] || q->admin2[0];
  } else if (insee3[0] && dept[0]) {
    SNPF(q->insee, sizeof q->insee, "%s%s", dept, insee3);
    SNPF(q->fields, sizeof q->fields, "%s+%s", dept_key, insee3_key);
    got = 1;
  }
  free(g);
  if (!got) return 0;

  /* country evidence: a field, then the host, then a country tag */
  lg_conn *c = conn_get();
  if (ccfield[0] && c) {
    char cc[3];
    if (country_of(c, ccfield, cc)) {
      scpy(q->cc, sizeof q->cc, cc);
      SNPF(q->cc_basis, sizeof q->cc_basis, "field:%s", ccfield_key);
      size_t L = strlen(q->fields);
      SNPF(q->fields + L, sizeof q->fields - L, ",%s", ccfield_key);
    }
  }
  if (!q->cc[0]) cc_from_host(endpoint, q->cc, q->cc_basis, sizeof q->cc_basis);
  cJSON *tags = tags_json ? cJSON_Parse(tags_json) : NULL;
  if (tags && c) {
    const cJSON *t;
    cJSON_ArrayForEach(t, tags) {
      if (!cJSON_IsString(t) || !t->valuestring) continue;
      const char *tv = t->valuestring;
      int stop = 0;
      for (int i = 0; STOP_TAGS[i]; i++) if (!strcasecmp(tv, STOP_TAGS[i])) stop = 1;
      if (stop) continue;
      char cc[3];
      if (!q->cc[0]) {
        if (!strcasecmp(tv, "usa") || !strcasecmp(tv, "us")) SNPF(cc, 3, "US");
        else if (!strcasecmp(tv, "uk")) SNPF(cc, 3, "GB");
        else if (!country_of(c, tv, cc)) continue;
        scpy(q->cc, sizeof q->cc, cc);
        SNPF(q->cc_basis, sizeof q->cc_basis, "tag:%s", tv);
      }
    }
    /* a region tag inside the established country (data.oregon.gov rows tag
     * "oregon"): only when the row names no region itself */
    if (q->cc[0] && !q->admin1[0]) {
      cJSON_ArrayForEach(t, tags) {
        if (!cJSON_IsString(t) || !t->valuestring || strlen(t->valuestring) < 4) continue;
        char code[24];
        if (admin_code(c, q->cc, 1, NULL, t->valuestring, code, sizeof code) == 1) {
          scpy(q->admin1, sizeof q->admin1, t->valuestring);
          size_t L = strlen(q->fields);
          SNPF(q->fields + L, sizeof q->fields - L, ",tag:%s", t->valuestring);
          break;
        }
      }
    }
  }
  cJSON_Delete(tags);
  /* a US state government host names the state: data.ct.gov, data.oregon.gov,
   * arcgis.deq.state.or.us (the label before .gov / .us, when it is a state) */
  if (c && !strcmp(q->cc, "US") && !q->admin1[0] && endpoint) {
    const char *h = strstr(endpoint, "://");
    h = h ? h + 3 : endpoint;
    char host[256];
    size_t i = 0;
    while (h[i] && h[i] != '/' && h[i] != ':' && h[i] != '?' && i + 1 < sizeof host) {
      host[i] = (char)tolower((unsigned char)h[i]); i++;
    }
    host[i] = 0;
    char *tld = strrchr(host, '.');
    if (tld && (!strcmp(tld, ".gov") || !strcmp(tld, ".us"))) {
      *tld = 0;
      char *lab = strrchr(host, '.');
      lab = lab ? lab + 1 : host;
      char code[24];
      if (strlen(lab) >= 2 && admin_code(c, "US", 1, NULL, lab, code, sizeof code) == 1) {
        scpy(q->admin1, sizeof q->admin1, code);
        size_t L = strlen(q->fields);
        SNPF(q->fields + L, sizeof q->fields - L, ",host:%s", lab);
      }
    }
  }
  return 1;
}

/* ── placement (ingest + backfill) ─────────────────────────────────────── */
static void flatten_into(cJSON *dst, const cJSON *src, const char *prefix) {
  const cJSON *it;
  int idx = 0;
  cJSON_ArrayForEach(it, src) {
    char k[256];
    if (cJSON_IsArray(src)) SNPF(k, sizeof k, "%s%s%d", prefix, *prefix ? "." : "", idx);
    else SNPF(k, sizeof k, "%s%s%s", prefix, *prefix ? "." : "", it->string ? it->string : "");
    idx++;
    if (cJSON_IsObject(it) || cJSON_IsArray(it)) {
      if (strlen(k) < 200) flatten_into(dst, it, k);
    } else if (!cJSON_GetObjectItemCaseSensitive(dst, k)) {
      cJSON_AddItemToObject(dst, k, cJSON_Duplicate(it, 0));
    }
  }
}

int localgeo_ingest_enabled(void) {
  return jo_env_int("JO_LOCALGEO_INGEST", 1, 0, 1);
}

static void set_str(cJSON *o, const char *k, const char *v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddStringToObject(o, k, v);
}

/* ── per-source refusal (the backfill's address check) ─────────────────── */
static pthread_mutex_t g_ref_mu = PTHREAD_MUTEX_INITIALIZER;
static char **g_ref;
static int g_nref;

void localgeo_set_source_refused(const char *sid, int refused) {
  if (!sid) return;
  pthread_mutex_lock(&g_ref_mu);
  int at = -1;
  for (int i = 0; i < g_nref; i++) if (!strcmp(g_ref[i], sid)) at = i;
  if (refused && at < 0) {
    char **nv = realloc(g_ref, sizeof *nv * (size_t)(g_nref + 1));
    if (nv) { g_ref = nv; g_ref[g_nref] = strdup(sid); if (g_ref[g_nref]) g_nref++; }
  } else if (!refused && at >= 0) {
    free(g_ref[at]);
    g_ref[at] = g_ref[--g_nref];
  }
  pthread_mutex_unlock(&g_ref_mu);
}
int localgeo_source_refused(const char *sid) {
  if (!sid) return 0;
  int r = 0;
  pthread_mutex_lock(&g_ref_mu);
  for (int i = 0; i < g_nref && !r; i++) if (!strcmp(g_ref[i], sid)) r = 1;
  pthread_mutex_unlock(&g_ref_mu);
  return r;
}

static int place_impl(const char *props_json, const char *tags_json,
                      const char *record_type, const char *source_id,
                      const char *fallback_url, int no_record_point, lg_place *out);

int localgeo_place_record(const char *props_json, const char *tags_json,
                          const char *record_type, const char *source_id,
                          const char *fallback_url, lg_place *out) {
  return place_impl(props_json, tags_json, record_type, source_id, fallback_url, 0, out);
}

int localgeo_check_pair(const char *props_json, const char *tags_json,
                        const char *record_type, const char *fallback_url,
                        double *km) {
  lg_place a, b;
  int ra = place_impl(props_json, tags_json, record_type, NULL, fallback_url, 0, &a);
  if (!ra || strcmp(a.geom_source, "record-crs")) { free(a.props); return 0; }
  int rb = place_impl(props_json, tags_json, record_type, NULL, fallback_url, 1, &b);
  int ok = rb && !strcmp(b.geom_source, "localgeo");
  if (ok && km) *km = km_between(a.lat, a.lon, b.lat, b.lon);
  free(a.props); free(b.props);
  return ok;
}

static int place_impl(const char *props_json, const char *tags_json,
                      const char *record_type, const char *source_id,
                      const char *fallback_url, int no_record_point, lg_place *out) {
  memset(out, 0, sizeof *out);
  out->status = LG_NO_FIELDS;
  if (!props_json) return 0;
  cJSON *p = cJSON_Parse(props_json);
  if (!p || !cJSON_IsObject(p)) { cJSON_Delete(p); return 0; }
  /* never over a coordinate the record already has or a previous decision */
  const cJSON *ep = cJSON_GetObjectItemCaseSensitive(p, "endpoint");
  const char *endpoint = (ep && cJSON_IsString(ep) && ep->valuestring && *ep->valuestring)
                           ? ep->valuestring : fallback_url;
  int nested = 0;
  const cJSON *it;
  cJSON_ArrayForEach(it, p) if (cJSON_IsObject(it) || cJSON_IsArray(it)) { nested = 1; break; }
  cJSON *flat = p;
  if (nested) { flat = cJSON_CreateObject(); flatten_into(flat, p, ""); }

  int placed = 0;
  recgeo_hit rh;
  if (!no_record_point && recgeo_point(flat, endpoint, &rh)) {
    out->lat = rh.lat; out->lon = rh.lon;
    out->geom_source = "record-crs";
    out->status = LG_OK;
    out->precision = LG_P_NONE;
    set_str(p, "geo_from_fields", rh.fields);
    char crs[24];
    SNPF(crs, sizeof crs, "EPSG:%d", rh.epsg);
    set_str(p, "geo_crs", crs);
    set_str(p, "geo_basis", rh.basis);
    placed = 1;
  } else if (!no_record_point && recgeo_shape_point(flat, endpoint, &rh)) {
    /* The record's own line or polygon, in its declared CRS, reduced to one
     * point computed from that geometry (core/recgeo.h). geo_precision says
     * which point it is: a choice made here, not a reading. */
    out->lat = rh.lat; out->lon = rh.lon;
    out->geom_source = "record-crs";
    out->status = LG_OK;
    out->precision = LG_P_NONE;
    set_str(p, "geo_from_fields", rh.fields);
    char crs[24];
    SNPF(crs, sizeof crs, "EPSG:%d", rh.epsg);
    set_str(p, "geo_crs", crs);
    set_str(p, "geo_basis", rh.basis);
    set_str(p, "geo_precision", rh.precision);
    placed = 1;
  } else if (localgeo_source_refused(source_id)) {
    out->status = LG_SOURCE_REFUSED;
  } else {
    lg_query q;
    int have = localgeo_query_from_props(flat, tags_json, record_type, endpoint, &q);
    if (!have && !strcmp(q.refusal, "owner_address")) out->status = LG_OWNER_ADDRESS;
    if (have) {
      lg_hit h;
      int st = localgeo_lookup(&q, &h);
      out->status = st;
      if (st == LG_OK && h.precision != LG_P_COUNTRY) {
        out->lat = h.lat; out->lon = h.lon;
        out->geom_source = "localgeo";
        out->precision = h.precision;
        set_str(p, "geo_precision", localgeo_precision_name(h.precision));
        set_str(p, "geo_from_fields", q.fields);
        char prov[48];
        SNPF(prov, sizeof prov, "localgeo:%s", h.dataset);
        set_str(p, "geo_provenance", prov);
        set_str(p, "geo_dataset", h.dataset);
        set_str(p, "geo_matched", h.matched);
        if (q.cc_basis[0]) set_str(p, "geo_country_basis", q.cc_basis);
        placed = 1;
      } else if (st == LG_OK) out->status = LG_MISS;
    }
  }
  if (flat != p) cJSON_Delete(flat);
  if (placed) out->props = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  if (placed && !out->props) { out->status = LG_MISS; return 0; }
  return placed;
}
