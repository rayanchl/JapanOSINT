/* derive_pivot.c — see derive_pivot.h. */
#include "derive_pivot.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int has(const char *h, const char *n) { return h && strstr(h, n) != NULL; }

static int ihas(const char *h, const char *n) {
  size_t ln = strlen(n);
  for (; h && *h; h++) {
    size_t i = 0;
    while (i < ln && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)n[i])) i++;
    if (i == ln) return 1;
  }
  return 0;
}

/* "/wfs" not followed by a letter or digit (the Python rule's \b). */
static int ihas_word(const char *h, const char *n) {
  size_t ln = strlen(n);
  for (const char *p = h; p && *p; p++) {
    size_t i = 0;
    while (i < ln && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)n[i])) i++;
    if (i == ln && !isalnum((unsigned char)p[ln]) && p[ln] != '_') return 1;
  }
  return 0;
}

/* A query key as the server reads it: %24offset is $offset. */
static void key_decode(const char *k, size_t n, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap; i++) {
    if (k[i] == '%' && i + 2 < n && isxdigit((unsigned char)k[i + 1]) &&
        isxdigit((unsigned char)k[i + 2])) {
      char hx[3] = { k[i + 1], k[i + 2], 0 };
      out[o++] = (char)strtol(hx, NULL, 16);
      i += 2;
    } else out[o++] = k[i];
  }
  out[o] = 0;
}

static int in_list(const char *k, const char *const *list) {
  for (; list && *list; list++) if (!strcmp(k, *list)) return 1;
  return 0;
}

/* Is query key `key` present (decoded comparison)? */
static int q_has(const char *url, const char *key) {
  const char *q = strchr(url, '?');
  if (!q) return 0;
  q++;
  while (*q && *q != '#') {
    const char *e = q;
    while (*e && *e != '&' && *e != '#') e++;
    const char *eq = memchr(q, '=', (size_t)(e - q));
    size_t kl = (size_t)((eq ? eq : e) - q);
    char k[128];
    key_decode(q, kl, k, sizeof k);
    if (!strcmp(k, key)) return 1;
    q = *e == '&' ? e + 1 : e;
  }
  return 0;
}

/* The row's URL with `key` set to `val` (appended last) and every key in
 * `drop` removed. Other parameters are kept byte for byte — re-encoding them
 * is how a validated URL becomes an unvalidated one. */
static size_t q_set(const char *url, const char *key, const char *val,
                    const char *const *drop, char *out, size_t cap) {
  const char *qm = strchr(url, '?');
  const char *hash = strchr(url, '#');
  if (hash && qm && hash < qm) qm = NULL;
  size_t baselen = qm ? (size_t)(qm - url) : hash ? (size_t)(hash - url) : strlen(url);
  size_t o = 0;
  int first = 1;
#define PUT(s, n) do { size_t _n = (n); if (o + _n + 1 > cap) return 0; \
                       memcpy(out + o, (s), _n); o += _n; } while (0)
  PUT(url, baselen);
  char dkey[128];
  key_decode(key, strlen(key), dkey, sizeof dkey);
  if (qm) {
    const char *q = qm + 1;
    while (*q && *q != '#') {
      const char *e = q;
      while (*e && *e != '&' && *e != '#') e++;
      if (e > q) {
        const char *eq = memchr(q, '=', (size_t)(e - q));
        char k[128];
        key_decode(q, (size_t)((eq ? eq : e) - q), k, sizeof k);
        if (strcmp(k, dkey) && !in_list(k, drop)) {
          PUT(first ? "?" : "&", 1);
          first = 0;
          PUT(q, (size_t)(e - q));
        }
      }
      q = *e == '&' ? e + 1 : e;
    }
  }
  PUT(first ? "?" : "&", 1);
  PUT(key, strlen(key));
  PUT("=", 1);
  PUT(val, strlen(val));
  if (hash) PUT(hash, strlen(hash));
#undef PUT
  out[o] = 0;
  return o;
}

static size_t put(char *out, size_t cap, const char *s) {
  size_t n = strlen(s);
  if (n + 1 > cap) return 0;
  memcpy(out, s, n + 1);
  return n;
}

/* path of `url` (no query, no fragment) into buf; returns pointer to the
 * start of the path inside url (after scheme://host). */
static const char *path_start(const char *url) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  while (*p && *p != '/' && *p != '?' && *p != '#') p++;
  return p;
}

static size_t path_len(const char *p) {
  size_t n = 0;
  while (p[n] && p[n] != '?' && p[n] != '#') n++;
  return n;
}

/* A WordPress feed path: /feed, /feed/, /feed/rss2, /feed/atom/ … at the END
 * of the path. Returns the offset of "/feed" in the path, or -1. */
static long wp_feed_at(const char *path, size_t n) {
  static const char *tails[] = { "", "/", "rss", "rss/", "rss2", "rss2/", "atom", "atom/",
                                 "/rss", "/rss/", "/rss2", "/rss2/", "/atom", "/atom/", NULL };
  for (long i = (long)n - 5; i >= 0; i--) {
    if (strncmp(path + i, "/feed", 5)) continue;
    size_t tl = n - (size_t)i - 5;
    for (int t = 0; tails[t]; t++)
      if (strlen(tails[t]) == tl && !strncmp(path + i + 5, tails[t], tl)) return i;
    return -1;                         /* the last "/feed" decides */
  }
  return -1;
}

static int socrata_resource(const char *url) {
  const char *p = url;
  while ((p = strstr(p, "/resource/")) != NULL) {
    const char *r = p + 10;
    int ok = 1;
    for (int i = 0; i < 9 && ok; i++) {
      char c = r[i];
      if (i == 4) ok = c == '-';
      else ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    }
    if (ok) return 1;
    p = r;
  }
  return 0;
}

static int arcgis_query(const char *url) {
  const char *f[] = { "/FeatureServer/", "/MapServer/", NULL };
  for (int k = 0; f[k]; k++) {
    const char *p = strstr(url, f[k]);
    if (!p) continue;
    p += strlen(f[k]);
    if (!isdigit((unsigned char)*p)) continue;
    while (isdigit((unsigned char)*p)) p++;
    if (!strncmp(p, "/query", 6)) return 1;
  }
  return 0;
}

/* A query parameter that already carries a literal search VALUE: a pivot
 * frozen at authoring time (rule 4d's d-portal case). Not enabled: measured
 * 4 honour, 1 ignore — it needs a per-row reading. */
static const char *frozen_key(const char *url) {
  static const char *keys[] = { "q", "query", "keyword", "keywords", "search", "searchterm",
                                "searchTerm", "SearchTerm", "term", "text", "name", "title",
                                "kw", NULL };
  const char *q = strchr(url, '?');
  if (!q) return NULL;
  q++;
  while (*q && *q != '#') {
    const char *e = q;
    while (*e && *e != '&' && *e != '#') e++;
    const char *eq = memchr(q, '=', (size_t)(e - q));
    if (eq && eq + 1 < e) {
      char k[64];
      key_decode(q, (size_t)(eq - q), k, sizeof k);
      size_t vl = (size_t)(e - eq - 1);
      int star = (vl == 1 && eq[1] == '*') || (vl == 3 && !strncmp(eq + 1, "*:*", 3));
      int tok = memchr(eq + 1, '{', vl) != NULL;
      for (int i = 0; keys[i]; i++)
        if (!strcmp(k, keys[i]) && !star && !tok) return keys[i];
    }
    q = *e == '&' ? e + 1 : e;
  }
  return NULL;
}

size_t derive_pivot_url(const char *url, int is_post, char *out, size_t cap,
                        derive_info *di) {
  memset(di, 0, sizeof *di);
  if (cap) out[0] = 0;
  if (!url || strncmp(url, "http", 4)) return 0;
  size_t n = 0;
  const char *pth = path_start(url);
  size_t pl = path_len(pth);
#define FAM(name, on) do { di->family = (name); di->enabled = (on); } while (0)

  /* Order matters and mirrors the measured families: the first match wins. */
  if (has(url, "/action/datastore_search") && !has(url, "datastore_search_sql")) {
    FAM("ckan-datastore", 1);           /* 7 honoured, 0 ignored */
    static const char *const d[] = { "offset", NULL };
    n = q_set(url, "q", "{q}", d, out, cap);
  } else if (has(url, "/action/package_search")) {
    FAM("ckan-package-search", 1);      /* 11 honoured */
    static const char *const d[] = { "start", NULL };
    n = q_set(url, "q", "{q}", d, out, cap);
  } else if (has(url, "/action/current_package_list") || has(url, "/action/package_list")) {
    FAM("ckan-package-list", 1);        /* 4 honoured; the list itself takes no query */
    const char *a = strstr(url, "/action/");
    char base[2048];
    int bl = snprintf(base, sizeof base, "%.*s/action/package_search?q={q}&rows=100",
                      (int)(a - url), url);
    if (bl > 0 && (size_t)bl < sizeof base) n = put(out, cap, base);
    di->array_path = "result.results";
    di->id_keys = "id";
    di->title_keys = "title";
    di->page_param = "start";           /* package_search: start=offset */
    di->page_size = 100;
  } else if (has(url, "/api/explore/v2") && (has(url, "/records") || has(url, "/exports/"))) {
    FAM("ods-records", 1);              /* 8 honoured */
    static const char *const d[] = { "offset", NULL };
    if (!q_has(url, "where")) n = q_set(url, "where", "%22{q}%22", d, out, cap);
  } else if (has(url, "/api/explore/v2") && has(url, "/catalog/datasets")) {
    FAM("ods-catalog", 1);              /* 10 honoured */
    static const char *const d[] = { "offset", NULL };
    if (!q_has(url, "where")) n = q_set(url, "where", "%22{q}%22", d, out, cap);
  } else if (has(url, "/wp-json/wp/v2/")) {
    FAM("wp-rest", 1);                  /* 9 honoured */
    static const char *const d[] = { "page", "offset", NULL };
    n = q_set(url, "search", "{q}", d, out, cap);
  } else if (wp_feed_at(pth, pl) >= 0 || has(url, "feed=rss")) {
    FAM("wp-feed", 1);                  /* 11 honoured */
    long at = wp_feed_at(pth, pl);
    size_t keep = at >= 0 ? (size_t)at : pl;
    while (keep && pth[keep - 1] == '/') keep--;
    char base[2048];
    int bl = snprintf(base, sizeof base, "%.*s%.*s/?s={q}&feed=rss2",
                      (int)(pth - url), url, (int)keep, pth);
    if (bl > 0 && (size_t)bl < sizeof base) n = put(out, cap, base);
  } else if (has(url, "/feeds/posts/default")) {
    FAM("blogger", 0);                  /* 8 honour, 2 IGNORE: not enabled */
    n = q_set(url, "q", "{q}", NULL, out, cap);
  } else if (has(url, "jpsearch.go.jp/api/item/search")) {
    FAM("jps-cross", 1);                /* 1 honoured (one host serves the family) */
    static const char *const d[] = { "from", NULL };
    n = q_set(url, "keyword", "{q}", d, out, cap);
  } else if (socrata_resource(url)) {
    FAM("socrata-resource", 1);         /* 8 honoured */
    static const char *const d[] = { "$offset", NULL };
    n = q_set(url, has(url, "%24") ? "%24q" : "$q", "{q}", d, out, cap);
  } else if (has(url, "www.gov.uk/government/organisations/") && has(url, ".atom")) {
    /* 1 honoured, and the search API answers JSON where the row reads Atom:
     * a mode change the engine override does not carry. Not enabled. */
    FAM("govuk-org-atom", 0);
    const char *o = strstr(url, "/organisations/") + 15;
    size_t ol = strcspn(o, "/.?#");
    char base[1024];
    int bl = snprintf(base, sizeof base,
                      "https://www.gov.uk/api/search.json?q={q}&filter_organisations=%.*s&count=100",
                      (int)ol, o);
    if (bl > 0 && (size_t)bl < sizeof base) n = put(out, cap, base);
  } else if (has(url, "/api/records/1.0/search")) {
    FAM("ods-v1", 1);                   /* 4 honoured */
    static const char *const d[] = { "start", NULL };
    n = q_set(url, "q", "{q}", d, out, cap);
  } else if (has(url, "/api/records/")) {
    FAM("weko-records", 0);             /* no scheduled sample measured */
    static const char *const d[] = { "page", NULL };
    n = q_set(url, "q", "{q}", d, out, cap);
  } else if (has(url, "/server/api/discover/search/objects")) {
    FAM("dspace-discover", 0);          /* no scheduled sample measured */
    static const char *const d[] = { "page", NULL };
    n = q_set(url, "query", "{q}", d, out, cap);
  } else if (has(url, "/api.php") && has(url, "action=query")) {
    FAM("mediawiki", 1);                /* 5 honoured */
    char base[2048];
    int bl = snprintf(base, sizeof base,
                      "%.*s%.*s?action=query&list=search&srsearch={q}&format=json&srlimit=500",
                      (int)(pth - url), url, (int)pl, pth);
    if (bl > 0 && (size_t)bl < sizeof base) n = put(out, cap, base);
    di->array_path = "query.search";
    di->id_keys = "pageid";
    di->title_keys = "title";
    di->page_param = "sroffset";        /* list=search: sroffset=offset */
    di->page_size = 500;
  } else if (arcgis_query(url)) {
    FAM("arcgis-query", 0);             /* needs the layer's displayField */
  } else if (ihas(url, "service=wfs") || ihas_word(url, "/wfs") || ihas_word(url, "/ows")) {
    FAM("wfs", 0);
  } else if (has(url, "$filter") || has(url, "%24filter") || ihas(url, "/odata")) {
    FAM("odata", 0);
  } else if (has(url, "verb=ListRecords") || has(url, "verb=ListIdentifiers")) {
    FAM("oai-pmh", 0);
  } else if (ihas(url, "rss") || ihas(url, "atom") || ihas(url, "feed") ||
             ihas(url, ".xml") || ihas(url, "backend") || ihas(url, "rdf")) {
    FAM("feed", 0);
  } else {
    const char *k = frozen_key(url);
    if (k) {
      FAM("frozen-query", 0);           /* 4 honour, 1 ignore: per row */
      n = q_set(url, k, "{q}", NULL, out, cap);
    }
  }
#undef FAM
  if (is_post) { di->enabled = 0; if (cap) out[0] = 0; return 0; }
  if (!n && cap) out[0] = 0;
  return n;
}
