/* collectors/health/sources/mhlw_ndb.c
 *
 * MHLW NDB Open Data — exhaustive file catalogue across every round.
 *
 * The National Database of Health Insurance Claims and Specific Health
 * Checkups (NDB) Open Data is published by MHLW as an index page linking to
 * per-round pages, and each round page links directly to its published
 * .xlsx / .xls / .zip / .csv files (round-specific /content/12400000/... and
 * /file/06-Seisakujouhou-12400000-Hokenkyoku/... URLs).
 *
 * Measured live 2026-12-24:
 *   - index page: 12 round pages (第1回–第12回) plus 1 direct .xlsx link;
 *   - round pages: 2,350 unique file URLs — R1–R9: 1,895 .xlsx,
 *     R10: 408 .xlsx + 6 .zip, R11: 17 .zip, R12: 24 .zip;
 *   - raw anchor occurrences: 2,358 (8 duplicate links on R4–R6, including
 *     CMS wrapper links with empty text), so URLs are deduplicated per round;
 *   - ~305 MB compressed in total; one R12 zip holds ~60 xlsx.
 *
 * Downloading and parsing every workbook is impractical in one scheduled run
 * (multi-row merged headers, 60+ MB totals), so this collector is an honest
 * exhaustive CATALOGUE of the published files: one record per downloadable
 * file per round, with its round page, resolved direct URL, filename,
 * extension and link text. It never claims to have read workbook contents and
 * never downloads the bulk archives. Absolute links are resolved with a basic
 * RFC 3986 resolver against the round page URL; anchors come from the tree's
 * one scanner (html_anchor_next in lib/htmlparse.h). */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/htmlparse.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NDB_INDEX_URL \
  "https://www.mhlw.go.jp/stf/seisakunitsuite/bunya/0000177182.html"
#define NDB_INDEX_ROUND_LABEL "NDB Open Data index"
#define NDB_INDEX_ROUND_KEY   "index"
#define NDB_FETCH_TIMEOUT_MS  30000

/* ───────────────────────────── small string helpers ───────────────────── */

static char *ndb_strdup(const char *s) {
  if (!s) return NULL;
  size_t n = strlen(s);
  char *o = malloc(n + 1);
  if (!o) return NULL;
  memcpy(o, s, n + 1);
  return o;
}

static char *ndb_strndup(const char *s, size_t n) {
  if (!s) return NULL;
  char *o = malloc(n + 1);
  if (!o) return NULL;
  if (n) memcpy(o, s, n);
  o[n] = 0;
  return o;
}

/* Concatenate NUL-terminated parts into one malloc'd string. */
static char *ndb_cat(const char *const *parts, int n) {
  size_t total = 0;
  for (int i = 0; i < n; i++)
    if (parts[i]) total += strlen(parts[i]);
  char *o = malloc(total + 1);
  if (!o) return NULL;
  size_t w = 0;
  for (int i = 0; i < n; i++) {
    if (!parts[i]) continue;
    size_t L = strlen(parts[i]);
    if (L) memcpy(o + w, parts[i], L);
    w += L;
  }
  o[w] = 0;
  return o;
}

/* Concatenate parts with explicit byte lengths (for URL assembly). */
static char *ndb_join_lens(const char *const *parts, const size_t *lens, int n) {
  size_t total = 0;
  for (int i = 0; i < n; i++)
    if (parts[i]) total += lens[i];
  char *o = malloc(total + 1);
  if (!o) return NULL;
  size_t w = 0;
  for (int i = 0; i < n; i++) {
    if (!parts[i] || !lens[i]) continue;
    memcpy(o + w, parts[i], lens[i]);
    w += lens[i];
  }
  o[w] = 0;
  return o;
}

static int ndb_ascii_low(int c) {
  return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static int ndb_ci_eq_n(const char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (ndb_ascii_low((unsigned char)a[i]) !=
        ndb_ascii_low((unsigned char)b[i])) return 0;
  return 1;
}

static int ndb_starts_ci(const char *s, const char *pre) {
  size_t n = strlen(pre);
  for (size_t i = 0; i < n; i++) {
    if (!s[i]) return 0;
    if (ndb_ascii_low((unsigned char)s[i]) !=
        ndb_ascii_low((unsigned char)pre[i])) return 0;
  }
  return 1;
}

static int ndb_hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static char *ndb_trim_inplace(char *s) {
  if (!s) return NULL;
  char *b = s;
  while (*b == ' ' || *b == '\t' || *b == '\n' || *b == '\r' ||
         *b == '\f' || *b == '\v') b++;
  size_t L = strlen(b);
  while (L && (b[L - 1] == ' ' || b[L - 1] == '\t' || b[L - 1] == '\n' ||
               b[L - 1] == '\r' || b[L - 1] == '\f' || b[L - 1] == '\v')) L--;
  if (b != s) memmove(s, b, L);
  s[L] = 0;
  return s;
}

/* Decode the basic HTML character references MHLW link text/hrefs carry.
 * Entities only shrink or keep length, so n+1 bytes is always enough. */
static char *ndb_decode_html(const char *s) {
  if (!s) return NULL;
  size_t n = strlen(s);
  char *out = malloc(n + 1);
  if (!out) return NULL;
  size_t w = 0;
  for (size_t i = 0; i < n; ) {
    if (s[i] == '&') {
      if (strncmp(s + i, "&amp;", 5) == 0)  { out[w++] = '&'; i += 5; continue; }
      if (strncmp(s + i, "&lt;", 4) == 0)   { out[w++] = '<'; i += 4; continue; }
      if (strncmp(s + i, "&gt;", 4) == 0)   { out[w++] = '>'; i += 4; continue; }
      if (strncmp(s + i, "&quot;", 6) == 0) { out[w++] = '"'; i += 6; continue; }
      if (strncmp(s + i, "&#39;", 5) == 0)  { out[w++] = '\''; i += 5; continue; }
      if (strncmp(s + i, "&apos;", 6) == 0) { out[w++] = '\''; i += 6; continue; }
      if (strncmp(s + i, "&nbsp;", 6) == 0) { out[w++] = ' '; i += 6; continue; }
    }
    out[w++] = s[i++];
  }
  out[w] = 0;
  return out;
}

/* ───────────────────────────── URL helpers ────────────────────────────── */

/* Path component of an absolute or root-relative URL (no query/fragment). */
static int ndb_url_path(const char *url, const char **path, size_t *plen) {
  if (!url || !*url) return 0;
  const char *p = strstr(url, "://");
  if (p) {
    p += 3;
    const char *slash = strpbrk(p, "/?#");
    if (!slash || *slash != '/') {
      *path = "";
      *plen = 0;
      return 0;
    }
    p = slash;
  } else {
    p = url;
  }
  const char *e = p;
  while (*e && *e != '?' && *e != '#') e++;
  *path = p;
  *plen = (size_t)(e - p);
  return 1;
}

/* Lower-cased extension when the URL path ends in xlsx/xls/zip/csv. */
static int ndb_url_ext(const char *url, char *ext, size_t extcap) {
  const char *path;
  size_t plen;
  if (!ndb_url_path(url, &path, &plen) || plen == 0 || extcap < 2) return 0;
  size_t start = plen;
  while (start > 0 && path[start - 1] != '/') start--;
  size_t dot = plen;
  for (size_t i = plen; i > start; i--) {
    if (path[i - 1] == '.') { dot = i - 1; break; }
  }
  if (dot >= plen) return 0;
  size_t elen = plen - dot - 1;
  if (elen == 0 || elen >= extcap) return 0;
  for (size_t i = 0; i < elen; i++)
    ext[i] = (char)ndb_ascii_low((unsigned char)path[dot + 1 + i]);
  ext[elen] = 0;
  return strcmp(ext, "xlsx") == 0 || strcmp(ext, "xls") == 0 ||
         strcmp(ext, "zip") == 0  || strcmp(ext, "csv") == 0;
}

/* Basename of the URL path, with safe %XX decoding (never emits '/', '\'
 * or control bytes). Caller frees. */
static char *ndb_basename_dup(const char *url) {
  const char *path;
  size_t plen;
  if (!ndb_url_path(url, &path, &plen) || plen == 0) return NULL;
  size_t start = plen;
  while (start > 0 && path[start - 1] != '/') start--;
  size_t len = plen - start;
  if (len == 0) return NULL;
  char *out = malloc(len + 1);
  if (!out) return NULL;
  size_t w = 0;
  for (size_t i = start; i < plen; i++) {
    unsigned char c = (unsigned char)path[i];
    if (c == '%' && i + 2 < plen) {
      int hi = ndb_hexval(path[i + 1]);
      int lo = ndb_hexval(path[i + 2]);
      if (hi >= 0 && lo >= 0) {
        unsigned char d = (unsigned char)((hi << 4) | lo);
        if (d >= 0x20 && d != 0x7f && d != '/' && d != '\\') {
          out[w++] = (char)d;
          i += 2;
          continue;
        }
      }
    }
    out[w++] = (char)c;
  }
  out[w] = 0;
  return out;
}

/* Remove RFC 3986 dot-segments ('.', '..') from a path. The merged path is
 * absolute (leading '/'), as it always is for an http(s) base authority. */
static char *ndb_remove_dot_segments(const char *path) {
  size_t n = strlen(path);
  char *out = malloc(n + 2);
  size_t *starts = malloc((n + 2) * sizeof *starts);
  if (!out || !starts) { free(out); free(starts); return NULL; }
  size_t w = 0, nst = 0;
  const char *p = path;
  int leading = (*p == '/');
  if (leading) p++;
  for (;;) {
    const char *slash = strchr(p, '/');
    size_t sl = slash ? (size_t)(slash - p) : strlen(p);
    int is_last = (slash == NULL);
    if (sl == 1 && p[0] == '.') {
      /* current-directory segment: drop */
    } else if (sl == 2 && p[0] == '.' && p[1] == '.') {
      if (nst > 0) w = starts[--nst];
    } else {
      starts[nst++] = w;
      out[w++] = '/';
      if (sl) { memcpy(out + w, p, sl); w += sl; }
    }
    if (is_last) break;
    p = slash + 1;
  }
  if (w == 0 && leading) out[w++] = '/';
  out[w] = 0;
  free(starts);
  return out;
}

/* Basic RFC 3986 reference resolution against `base`. Returns a malloc'd
 * absolute http(s) URL (fragment stripped), or NULL for empty/non-http refs. */
static char *ndb_resolve_url(const char *base, const char *ref) {
  if (!base || !ref) return NULL;
  while (*ref == ' ' || *ref == '\t' || *ref == '\n' || *ref == '\r') ref++;
  if (!*ref) return NULL;
  char *r = ndb_strndup(ref, strcspn(ref, "#"));
  if (!r) return NULL;
  ndb_trim_inplace(r);
  if (!*r) { free(r); return NULL; }

  if (ndb_starts_ci(r, "http://") || ndb_starts_ci(r, "https://")) return r;

  /* Any other scheme (javascript:, mailto:, data:, ...) is not a URL we
   * catalogue or fetch. Scheme-relative "//host/..." has no ':' before '/'. */
  const char *colon = strchr(r, ':');
  const char *slash = strchr(r, '/');
  if (colon && (!slash || colon < slash)) {
    int is_scheme = ((r[0] >= 'A' && r[0] <= 'Z') ||
                     (r[0] >= 'a' && r[0] <= 'z'));
    for (const char *c = r + 1; is_scheme && c < colon; c++) {
      if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') ||
            (*c >= '0' && *c <= '9') || *c == '+' || *c == '-' || *c == '.'))
        is_scheme = 0;
    }
    if (is_scheme) { free(r); return NULL; }
  }

  const char *bs = strstr(base, "://");
  if (!bs) { free(r); return NULL; }
  size_t schemelen = (size_t)(bs - base);
  const char *auth = bs + 3;
  const char *auth_end = auth;
  while (*auth_end && *auth_end != '/' && *auth_end != '?' && *auth_end != '#')
    auth_end++;
  size_t authlen = (size_t)(auth_end - auth);
  if (authlen == 0) { free(r); return NULL; }

  if (r[0] == '/' && r[1] == '/') {
    const char *parts[3] = { base, ":", r };
    size_t lens[3] = { schemelen, 1, strlen(r) };
    char *out = ndb_join_lens(parts, lens, 3);
    free(r);
    return out;
  }

  const char *bpath = (*auth_end == '/') ? auth_end : "";
  size_t bplen = 0;
  while (bpath[bplen] && bpath[bplen] != '?' && bpath[bplen] != '#') bplen++;

  if (r[0] == '?') {
    const char *parts[5] = { base, "://", auth, bpath, r };
    size_t lens[5] = { schemelen, 3, authlen, bplen, strlen(r) };
    char *out = ndb_join_lens(parts, lens, 5);
    free(r);
    return out;
  }

  const char *q = strchr(r, '?');
  size_t rplen = q ? (size_t)(q - r) : strlen(r);
  const char *suffix = q ? q : "";
  char *merged = NULL;
  if (r[0] == '/') {
    char *sub = ndb_strndup(r, rplen);
    if (sub) {
      merged = ndb_remove_dot_segments(sub);
      free(sub);
    }
  } else {
    size_t dir = bplen;
    while (dir > 0 && bpath[dir - 1] != '/') dir--;
    if (bplen == 0) dir = 0;
    char *comb = malloc(dir + rplen + 1);
    if (comb) {
      if (dir) memcpy(comb, bpath, dir);
      if (rplen) memcpy(comb + dir, r, rplen);
      comb[dir + rplen] = 0;
      merged = ndb_remove_dot_segments(comb);
      free(comb);
    }
  }
  if (!merged) { free(r); return NULL; }
  const char *parts[5] = { base, "://", auth, merged, suffix };
  size_t lens[5] = { schemelen, 3, authlen, strlen(merged), strlen(suffix) };
  char *out = ndb_join_lens(parts, lens, 5);
  free(merged);
  free(r);
  return out;
}

static int ndb_path_ends_with_ci(const char *url, const char *suffix) {
  const char *path;
  size_t plen;
  if (!ndb_url_path(url, &path, &plen)) return 0;
  size_t sl = strlen(suffix);
  if (plen < sl) return 0;
  return ndb_ci_eq_n(path + plen - sl, suffix, sl);
}

static int ndb_host_is_mhlw(const char *url) {
  const char *p = strstr(url, "://");
  if (!p) return 0;
  p += 3;
  const char *e = p;
  while (*e && *e != '/' && *e != ':' && *e != '?' && *e != '#') e++;
  size_t hl = (size_t)(e - p);
  if (hl == 10 && ndb_ci_eq_n(p, "mhlw.go.jp", 10)) return 1;
  if (hl > 10 && ndb_ci_eq_n(p + hl - 11, ".mhlw.go.jp", 11)) return 1;
  return 0;
}

/* Known round-page URL family: /stf/.../0000139390.html or 0000177221*.html. */
static int ndb_is_round_href(const char *url) {
  const char *path;
  size_t plen;
  if (!ndb_url_path(url, &path, &plen) || plen < 15) return 0;
  size_t bstart = plen;
  while (bstart > 0 && path[bstart - 1] != '/') bstart--;
  const char *bn = path + bstart;
  size_t bl = plen - bstart;
  if (bl < 15 || !ndb_ci_eq_n(bn + bl - 5, ".html", 5)) return 0;
  return strncmp(bn, "0000139390", 10) == 0 ||
         strncmp(bn, "0000177221", 10) == 0;
}

/* Extract the round number from "第N回NDB..." (ASCII or full-width digits,
 * optional spaces around the marker, ASCII or full-width "NDB"). The
 * FAQ link's "第10回更新版" is deliberately NOT a round: "NDB" must follow
 * the 回 marker. Returns 0 when the text is not a round label. */
static int ndb_parse_round_no(const char *txt) {
  if (!txt) return 0;
  const char *p = txt;
  while ((p = strstr(p, "\xE7\xAC\xAC")) != NULL) { /* 第 */
    const unsigned char *q = (const unsigned char *)(p + 3);
    while (*q == ' ' || *q == '\t') q++;
    long val = 0;
    int nd = 0;
    for (;;) {
      if (*q >= '0' && *q <= '9') {
        val = val * 10 + (long)(*q - '0');
        q++;
        nd++;
      } else if (q[0] == 0xEF && q[1] == 0xBC &&
                 q[2] >= 0x90 && q[2] <= 0x99) {          /* full-width digit */
        val = val * 10 + (long)(q[2] - 0x90);
        q += 3;
        nd++;
      } else {
        break;
      }
      if (nd > 4) break;
    }
    while (*q == ' ' || *q == '\t') q++;
    if (nd > 0 && nd <= 4 &&
        q[0] == 0xE5 && q[1] == 0x9B && q[2] == 0x9E) {  /* 回 */
      q += 3;
      while (*q == ' ' || *q == '\t') q++;
      if ((q[0] == 'N' || q[0] == 'n') &&
          (q[1] == 'D' || q[1] == 'd') &&
          (q[2] == 'B' || q[2] == 'b'))
        return (int)val;
      if (q[0] == 0xEF && q[1] == 0xBC && q[2] == 0xAE &&
          q[3] == 0xEF && q[4] == 0xBC && q[5] == 0xA4 &&
          q[6] == 0xEF && q[7] == 0xBC && q[8] == 0xA2)  /* full-width ＮＤＢ */
        return (int)val;
    }
    p += 3;
  }
  return 0;
}

/* ───────────────────────────── page model ────────────────────────────── */

typedef struct {
  char *url;
  char *label;      /* cleaned anchor text, "" when the page gave none */
  int   truncated;  /* the chosen anchor label was cut by html_anchor_next */
} ndb_file;

typedef struct {
  ndb_file *v;
  int n, cap;
  seen_set seen;    /* URL dedupe per page/round */
} ndb_file_list;

typedef struct {
  char *url;
  char *label;
  char *key;        /* stable short token used in remote_key: R1..R12 */
  int   number;     /* parsed 第N回 number, 0 if unknown */
} ndb_round;

typedef struct {
  ndb_round *v;
  int n, cap;
  seen_set seen;
} ndb_round_list;

static void ndb_file_list_free(ndb_file_list *fl) {
  if (!fl) return;
  for (int i = 0; i < fl->n; i++) {
    free(fl->v[i].url);
    free(fl->v[i].label);
  }
  free(fl->v);
  seen_free(&fl->seen);
  memset(fl, 0, sizeof *fl);
}

static void ndb_file_list_add(ndb_file_list *fl, const char *url,
                              const char *label, int truncated) {
  if (!fl || !url || !*url) return;
  if (seen_has(&fl->seen, url)) {
    for (int i = 0; i < fl->n; i++) {
      if (strcmp(fl->v[i].url, url) != 0) continue;
      if (label && *label && strlen(label) > strlen(fl->v[i].label)) {
        char *nl = ndb_strdup(label);
        if (nl) {
          free(fl->v[i].label);
          fl->v[i].label = nl;
          fl->v[i].truncated = truncated;
        }
      }
      return;
    }
    return;
  }
  if (fl->n == fl->cap) {
    int nc = fl->cap ? fl->cap * 2 : 64;
    ndb_file *nv = realloc(fl->v, (size_t)nc * sizeof *nv);
    if (!nv) return;
    fl->v = nv;
    fl->cap = nc;
  }
  char *u = ndb_strdup(url);
  char *l = ndb_strdup(label ? label : "");
  if (!u || !l) { free(u); free(l); return; }
  fl->v[fl->n].url = u;
  fl->v[fl->n].label = l;
  fl->v[fl->n].truncated = truncated;
  fl->n++;
  seen_add(&fl->seen, url);
}

static void ndb_round_list_free(ndb_round_list *rl) {
  if (!rl) return;
  for (int i = 0; i < rl->n; i++) {
    free(rl->v[i].url);
    free(rl->v[i].label);
    free(rl->v[i].key);
  }
  free(rl->v);
  seen_free(&rl->seen);
  memset(rl, 0, sizeof *rl);
}

static void ndb_round_list_add(ndb_round_list *rl, const char *url,
                               const char *label, int number) {
  if (!rl || !url || !*url) return;
  if (seen_has(&rl->seen, url)) {
    for (int i = 0; i < rl->n; i++) {
      if (strcmp(rl->v[i].url, url) != 0) continue;
      if (number > 0 && rl->v[i].number == 0) rl->v[i].number = number;
      if (label && *label &&
          (!rl->v[i].label || strlen(label) > strlen(rl->v[i].label))) {
        char *nl = ndb_strdup(label);
        if (nl) { free(rl->v[i].label); rl->v[i].label = nl; }
      }
      return;
    }
    return;
  }
  if (rl->n == rl->cap) {
    int nc = rl->cap ? rl->cap * 2 : 16;
    ndb_round *nv = realloc(rl->v, (size_t)nc * sizeof *nv);
    if (!nv) return;
    rl->v = nv;
    rl->cap = nc;
  }
  char *u = ndb_strdup(url);
  char *l = ndb_strdup(label ? label : "");
  if (!u || !l) { free(u); free(l); return; }
  rl->v[rl->n].url = u;
  rl->v[rl->n].label = l;
  rl->v[rl->n].key = NULL;
  rl->v[rl->n].number = number;
  rl->n++;
  seen_add(&rl->seen, url);
}

static void ndb_round_list_finalize(ndb_round_list *rl) {
  if (!rl) return;
  for (int i = 0; i < rl->n; i++) {
    ndb_round *r = &rl->v[i];
    if (!r->label || !*r->label) {
      char *base = ndb_basename_dup(r->url);
      char *fallback = base ? base : ndb_strdup("NDB Open Data round");
      if (fallback) { free(r->label); r->label = fallback; }
    }
    if (r->number > 0) {
      char kb[32];
      snprintf(kb, sizeof kb, "R%d", r->number);
      r->key = ndb_strdup(kb);
    } else {
      char *base = ndb_basename_dup(r->url);
      if (base) {
        size_t L = strlen(base);
        if (L > 5 && ndb_ci_eq_n(base + L - 5, ".html", 5)) base[L - 5] = 0;
        r->key = base;
      } else {
        r->key = ndb_strdup("round");
      }
    }
    if (!r->key) r->key = ndb_strdup("round");
    if (!r->label) r->label = ndb_strdup("NDB Open Data round");
  }
}

/* ───────────────────────────── scanning ──────────────────────────────── */

/* Index page: collect round-page links and any direct file links (currently
 * one .xlsx feedback-form template). Round links are URLs whose anchor text
 * names 第N回NDB... or whose href is in the known mhlw.go.jp round family. */
static void ndb_scan_index_page(const char *html, ndb_round_list *rounds,
                                ndb_file_list *index_files, int *anchors_out) {
  html_anchor a;
  const char *p = html;
  int anchors = 0;
  char ext[16];
  while ((p = html_anchor_next(p, &a)) != NULL) {
    anchors++;
    char *raw = ndb_strndup(a.href, a.href_len);
    if (!raw) continue;
    char *href = ndb_decode_html(raw);
    free(raw);
    if (!href) continue;
    ndb_trim_inplace(href);
    if (href[0] && href[0] != '#') {
      char *url = ndb_resolve_url(NDB_INDEX_URL, href);
      if (url) {
        if (ndb_url_ext(url, ext, sizeof ext)) {
          char *label = ndb_decode_html(a.text);
          if (label) {
            ndb_trim_inplace(label);
            ndb_file_list_add(index_files, url, label, a.text_truncated);
            free(label);
          } else {
            ndb_file_list_add(index_files, url, "", a.text_truncated);
          }
        } else {
          int rn = ndb_parse_round_no(a.text);
          if ((rn > 0 || ndb_is_round_href(url)) &&
              ndb_path_ends_with_ci(url, ".html") && ndb_host_is_mhlw(url)) {
            char *label = ndb_decode_html(a.text);
            if (label) {
              ndb_trim_inplace(label);
              ndb_round_list_add(rounds, url, label, rn);
              free(label);
            } else {
              ndb_round_list_add(rounds, url, "", rn);
            }
          }
        }
        free(url);
      }
    }
    free(href);
  }
  *anchors_out = anchors;
}

/* A round page: collect every anchor whose resolved path ends in an allowed
 * file extension. URLs are deduplicated per round; when the same URL is
 * linked more than once (CMS wrapper anchors with empty text, or a split
 * label), the longest non-empty link text is kept. */
static void ndb_scan_round_html(const char *html, const char *page_url,
                                ndb_file_list *files, int *anchors_out) {
  html_anchor a;
  const char *p = html;
  int anchors = 0;
  char ext[16];
  while ((p = html_anchor_next(p, &a)) != NULL) {
    anchors++;
    char *raw = ndb_strndup(a.href, a.href_len);
    if (!raw) continue;
    char *href = ndb_decode_html(raw);
    free(raw);
    if (!href) continue;
    ndb_trim_inplace(href);
    if (href[0] && href[0] != '#') {
      char *url = ndb_resolve_url(page_url, href);
      if (url) {
        if (ndb_url_ext(url, ext, sizeof ext)) {
          char *label = ndb_decode_html(a.text);
          if (label) {
            ndb_trim_inplace(label);
            ndb_file_list_add(files, url, label, a.text_truncated);
            free(label);
          } else {
            ndb_file_list_add(files, url, "", a.text_truncated);
          }
        }
        free(url);
      }
    }
    free(href);
  }
  *anchors_out = anchors;
}

/* ───────────────────────────── emission ──────────────────────────────── */

static int ndb_emit_file(intel_sink *sink, const char *round_key,
                         const char *round_label, int round_no,
                         const char *page_url, const char *file_url,
                         const char *link_text, int text_truncated,
                         seen_set *names) {
  if (!sink || !sink->emit || !round_key || !round_label || !page_url ||
      !file_url) return 0;
  char ext[16];
  if (!ndb_url_ext(file_url, ext, sizeof ext)) return 0;

  char *filename = ndb_basename_dup(file_url);
  if (!filename) filename = ndb_strdup("download");
  char *key = NULL, *title = NULL, *summary = NULL, *pj = NULL;
  cJSON *p = NULL;
  int rc = 0;
  if (!filename) goto done;

  if (!names || seen_add(names, filename)) {
    const char *parts[3] = { round_key, "|", filename };
    key = ndb_cat(parts, 3);
  } else {
    const char *hp[1] = { file_url };
    char h[21];
    feed_hash_key(h, hp, 1);
    const char *parts[5] = { round_key, "|", filename, "|", h };
    key = ndb_cat(parts, 5);
  }

  if (link_text && *link_text && strcmp(link_text, filename) != 0) {
    const char *parts[6] = { round_label, " ", link_text, " (", filename, ")" };
    title = ndb_cat(parts, 6);
  } else {
    const char *parts[3] = { round_label, " ", filename };
    title = ndb_cat(parts, 3);
  }

  int has_label = (link_text && *link_text);
  const char *sp[12] = {
    "MHLW NDB Open Data file ", filename, " (", ext, ") from ", round_label,
    has_label ? ", labelled \"" : "", has_label ? link_text : "",
    has_label ? "\"" : "", ". Direct download: ", file_url,
    ". Catalogue record for the published file; workbook/archive contents "
    "are not ingested."
  };
  summary = ndb_cat(sp, 12);

  if (!key || !title || !summary) goto done;
  p = cJSON_CreateObject();
  if (!p) goto done;
  cJSON_AddStringToObject(p, "round", round_label);
  if (round_no > 0)
    cJSON_AddNumberToObject(p, "round_number", (double)round_no);
  cJSON_AddStringToObject(p, "page_url", page_url);
  cJSON_AddStringToObject(p, "file_url", file_url);
  cJSON_AddStringToObject(p, "filename", filename);
  cJSON_AddStringToObject(p, "extension", ext);
  cJSON_AddStringToObject(p, "link_text", link_text ? link_text : "");
  if (text_truncated)
    cJSON_AddBoolToObject(p, "link_text_truncated", 1);
  pj = cJSON_PrintUnformatted(p);
  if (!pj) goto done;

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = summary;
  it.link            = file_url;
  it.lang            = "ja";
  it.published_at    = NULL;
  it.record_type     = "ndb-open-data-file";
  it.properties_json = pj;
  it.tags_json       = "[\"japan\",\"mhlw\",\"ndb\",\"open-data\",\"health\",\"catalogue\"]";
  rc = sink->emit(sink, &it) >= 0 ? 1 : 0;

done:
  cJSON_Delete(p);
  free(pj);
  free(summary);
  free(title);
  free(key);
  free(filename);
  return rc;
}

/* ───────────────────────────── run ───────────────────────────────────── */

static int run(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);
  int total = 0;

  char *index_html = feed_get_text(ctx->http, NDB_INDEX_URL,
                                   NDB_FETCH_TIMEOUT_MS);
  long st = feed_last_json_status();
  if (!index_html || !*index_html || !feed_body_is_html(index_html)) {
    if (index_html && *index_html)
      jo_failset_note(&fs, NDB_INDEX_URL, 0, FEED_ST_UNPARSED,
                      "HTTP 2xx body was not an HTML page");
    else
      jo_failset_note(&fs, NDB_INDEX_URL, 0, st, NULL);
    free(index_html);
    fprintf(stderr, "[mhlw-ndb-open-data] index page unavailable\n");
    jo_failset_flush(&fs, sink, ctx->source_id, "NDB Open Data files", 0);
    return -1;
  }
  jo_failset_note(&fs, NDB_INDEX_URL, 1, st, NULL);

  ndb_round_list rounds = {0};
  ndb_file_list index_files = {0};
  int index_anchors = 0;
  ndb_scan_index_page(index_html, &rounds, &index_files, &index_anchors);
  free(index_html);
  ndb_round_list_finalize(&rounds);

  fprintf(stderr, "[mhlw-ndb-open-data] index: %d round page(s), "
                  "%d direct file(s) from %d anchor(s)\n",
          rounds.n, index_files.n, index_anchors);

  if (rounds.n == 0) {
    fprintf(stderr, "[mhlw-ndb-open-data] no round pages parsed from index\n");
    jo_failset_note(&fs, NDB_INDEX_URL, 0, FEED_ST_UNPARSED,
                    "index page carried no round-page links");
  }

  {
    seen_set names = {0};
    for (int i = 0; i < index_files.n; i++) {
      int ok = ndb_emit_file(sink, NDB_INDEX_ROUND_KEY,
                             NDB_INDEX_ROUND_LABEL, 0, NDB_INDEX_URL,
                             index_files.v[i].url, index_files.v[i].label,
                             index_files.v[i].truncated, &names);
      if (ok > 0) total++;
    }
    seen_free(&names);
  }
  ndb_file_list_free(&index_files);

  for (int i = 0; i < rounds.n; i++) {
    ndb_round *r = &rounds.v[i];
    char *body = feed_get_text(ctx->http, r->url, NDB_FETCH_TIMEOUT_MS);
    long rst = feed_last_json_status();
    if (!body || !*body || !feed_body_is_html(body)) {
      if (body && *body)
        jo_failset_note(&fs, r->url, 0, FEED_ST_UNPARSED,
                        "HTTP 2xx body was not an HTML page");
      else
        jo_failset_note(&fs, r->url, 0, rst, NULL);
      free(body);
      fprintf(stderr, "[mhlw-ndb-open-data] round %s (%s) fetch failed\n",
              r->key, r->label);
      continue;
    }

    ndb_file_list files = {0};
    int anchors = 0;
    ndb_scan_round_html(body, r->url, &files, &anchors);
    free(body);

    if (files.n == 0) {
      jo_failset_note(&fs, r->url, 0, FEED_ST_UNPARSED,
                      anchors == 0 ? "round page had no anchors"
                                   : "round page yielded no downloadable files");
    } else {
      jo_failset_note(&fs, r->url, 1, rst, NULL);
    }

    int got = 0;
    seen_set names = {0};
    for (int j = 0; j < files.n; j++) {
      int ok = ndb_emit_file(sink, r->key, r->label, r->number, r->url,
                             files.v[j].url, files.v[j].label,
                             files.v[j].truncated, &names);
      if (ok > 0) { got++; total++; }
    }
    seen_free(&names);
    ndb_file_list_free(&files);
    fprintf(stderr, "[mhlw-ndb-open-data] round %s (%s): %d unique file(s) "
                    "from %d anchor(s)\n", r->key, r->label, got, anchors);
  }

  ndb_round_list_free(&rounds);

  fprintf(stderr, "[mhlw-ndb-open-data] emitted %d catalogue record(s)\n",
          total);
  if (total <= 0) {
    jo_failset_flush(&fs, sink, ctx->source_id, "NDB Open Data files", 0);
    return -1;
  }
  jo_failset_flush(&fs, sink, ctx->source_id, "NDB Open Data files", total);
  return jo_failset_rc(&fs, total);
}

static const source_def mhlw_ndb_open_data_def = {
  .id = "mhlw-ndb-open-data",
  .collector = "health",
  .name = "MHLW NDB Open Data — file catalogue",
  .name_ja = "厚生労働省 NDBオープンデータ ファイル目録",
  .category = "health",
  .type = "dataset",
  .url = NDB_INDEX_URL,
  .description = "Exhaustive catalogue of MHLW NDB Open Data (National Database "
    "of Health Insurance Claims and Specific Health Checkups) rounds: every "
    ".xlsx/.xls/.zip/.csv file linked from the index page and each round page "
    "(第1回–第12回 measured 2026-12-24), one record per downloadable file per "
    "round with round, page URL, direct download URL, filename, extension and "
    "link text. Workbook/archive contents are not downloaded; bulk files total "
    "~305 MB compressed, so this is a file catalogue, not workbook data.",
  .free_tier = 1,
  .update_interval_sec = 604800,
  .run = run,
};
REGISTER_SOURCE(mhlw_ndb_open_data_def)
