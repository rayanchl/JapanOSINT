/* core/route_types.c — see route_types.h for why. */
#include "route_types.h"
#include "source_accepts.h"
#include "source_card.h"
#include "source_family.h"
#include "../source.h"
#include "../lib/hpengine.h"
#include "../lib/jpnorm.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *const RT_NAMES[RT_COUNT] = {
  "ip", "domain", "url", "email", "phone", "asn", "subnet", "hash", "cve",
  "mac", "coordinates", "crypto", "person", "company", "username", "address",
  "vessel", "flight", "tax_id", "vehicle", "document", "package", "security",
  "date", "country", "identifier" };

const char *route_type_name(int bit) {
  return (bit >= 0 && bit < RT_COUNT) ? RT_NAMES[bit] : NULL;
}

unsigned route_type_bit(const char *name) {
  if (!name) return 0;
  for (int i = 0; i < RT_COUNT; i++)
    if (!strcasecmp(RT_NAMES[i], name)) return 1u << i;
  return 0;
}

/* ---- shape ---------------------------------------------------------------- */

static int all_hex(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) if (!isxdigit((unsigned char)s[i])) return 0;
  return n > 0;
}
static int all_digits(const char *s) {
  if (!*s) return 0;
  for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
  return 1;
}

static int is_ipv4(const char *s) {
  int parts = 0;
  while (*s) {
    if (!isdigit((unsigned char)*s)) return 0;
    int v = 0, d = 0;
    while (isdigit((unsigned char)*s)) { v = v * 10 + (*s++ - '0'); if (++d > 3) return 0; }
    if (v > 255) return 0;
    parts++;
    if (*s == '.') { s++; if (!*s) return 0; }
    else if (*s) return 0;
  }
  return parts == 4;
}
static int is_ipv6(const char *s) {
  unsigned char buf[16];
  return strchr(s, ':') && inet_pton(AF_INET6, s, buf) == 1;
}
static int is_ip(const char *s) { return is_ipv4(s) || is_ipv6(s); }

static int is_email(const char *s) {
  const char *at = strchr(s, '@');
  if (!at || at == s || strchr(at + 1, '@')) return 0;
  const char *dot = strrchr(at, '.');
  if (!dot || dot == at + 1 || !dot[1]) return 0;
  for (const char *p = s; *p; p++)
    if (isspace((unsigned char)*p) || *p == '/' || *p == ',') return 0;
  return 1;
}

/* A hostname with at least one dot and an alphabetic TLD of two or more
 * letters. The TLD rule is what keeps "1.2.3" (a version), "e.g" and
 * "3.14" out; it does NOT keep "john.smith" or "report.pdf" out, which is
 * why a domain shape is never authoritative. */
static int is_domain(const char *s) {
  size_t n = strlen(s);
  if (n < 4 || n > 253) return 0;
  int labels = 0;
  const char *lab = s;
  for (const char *p = s;; p++) {
    if (*p == '.' || !*p) {
      size_t ll = (size_t)(p - lab);
      if (ll == 0 || ll > 63 || lab[0] == '-' || p[-1] == '-') return 0;
      labels++;
      if (!*p) {
        if (ll < 2) return 0;
        for (const char *q = lab; q < p; q++)
          if (!isalpha((unsigned char)*q)) return 0;
        break;
      }
      lab = p + 1;
    } else if (!(isalnum((unsigned char)*p) || *p == '-')) {
      return 0;
    }
  }
  return labels >= 2;
}

static int is_url(const char *s) {
  const char *c = strstr(s, "://");
  if (!c || c == s || !c[3]) return 0;
  for (const char *p = s; p < c; p++)
    if (!(isalpha((unsigned char)*p) || (p > s && (isdigit((unsigned char)*p) ||
          *p == '+' || *p == '.' || *p == '-')))) return 0;
  for (const char *p = c; *p; p++) if (isspace((unsigned char)*p)) return 0;
  return 1;
}

static int is_mac(const char *s) {
  if (strlen(s) != 17 || (s[2] != ':' && s[2] != '-')) return 0;
  char sep = s[2];
  for (int i = 0; i < 17; i++) {
    if (i % 3 == 2) { if (s[i] != sep) return 0; }
    else if (!isxdigit((unsigned char)s[i])) return 0;
  }
  return 1;
}

static int is_cve(const char *s) {
  if (strncasecmp(s, "CVE-", 4)) return 0;
  const char *p = s + 4;
  int y = 0, n = 0;
  while (isdigit((unsigned char)*p)) { p++; y++; }
  if (y != 4 || *p != '-') return 0;
  p++;
  while (isdigit((unsigned char)*p)) { p++; n++; }
  return n >= 4 && !*p;
}

/* "lat,lon" or "lat, lon": one comma, both halves numbers in range, at least
 * one with a decimal point — "1,2" is a pair of small integers, not evidence
 * of a coordinate. */
static int is_coordinates(const char *s) {
  const char *comma = strchr(s, ',');
  if (!comma || comma == s || strchr(comma + 1, ',')) return 0;
  char a[32], b[32];
  size_t al = (size_t)(comma - s);
  const char *r = comma + 1;
  while (*r == ' ') r++;
  if (al == 0 || al >= sizeof a || !*r || strlen(r) >= sizeof b) return 0;
  memcpy(a, s, al); a[al] = 0;
  while (al && a[al - 1] == ' ') a[--al] = 0;
  snprintf(b, sizeof b, "%s", r);
  for (const char *p = a; *p; p++)
    if (!(isdigit((unsigned char)*p) || *p == '.' || *p == '-' || *p == '+')) return 0;
  for (const char *p = b; *p; p++)
    if (!(isdigit((unsigned char)*p) || *p == '.' || *p == '-' || *p == '+')) return 0;
  char *ae = NULL, *be = NULL;
  double lat = strtod(a, &ae), lon = strtod(b, &be);
  if (!ae || *ae || !be || *be || ae == a || be == b) return 0;
  if (!strchr(a, '.') && !strchr(b, '.')) return 0;
  return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

/* A phone number is digits plus formatting, and so are a date, a Japanese
 * postcode and a 法人番号. The only signal is the formatting, so this is
 * deliberately narrow: 7–15 digits, nothing but phone punctuation, and
 * either a leading '+' or at least one separator. Bare digits are NOT a
 * phone here — thirteen bare digits in this product are a corporate number.
 * `2026-12-04` and `100-0001` are refused by pattern. Never authoritative. */
static int is_phone(const char *s) {
  int digits = 0, seps = 0;
  for (const char *p = s; *p; p++) {
    if (isdigit((unsigned char)*p)) digits++;
    else if (*p == '+' && p == s) continue;
    else if (*p == '-' || *p == ' ' || *p == '(' || *p == ')' || *p == '.') seps++;
    else return 0;
  }
  if (digits < 7 || digits > 15) return 0;
  if (s[0] != '+' && !seps) return 0;
  size_t n = strlen(s);
  /* yyyy-mm-dd / yyyy.mm.dd / yyyy mm dd */
  if (n >= 8 && n <= 10 && isdigit((unsigned char)s[0]) &&
      isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) &&
      isdigit((unsigned char)s[3]) &&
      (s[4] == '-' || s[4] == '.' || s[4] == ' ') && digits <= 8 && seps == 2) return 0;
  /* nnn-nnnn: a postcode */
  if (n == 8 && s[3] == '-' && digits == 7 && seps == 1) return 0;
  return 1;
}

/* "IMO 9074729": the seven digits a ship keeps for life. Only with the IMO
 * prefix: seven bare digits are anything. */
static int is_imo(const char *s) {
  if (strncasecmp(s, "IMO", 3)) return 0;
  const char *p = s + 3;
  while (*p == ' ' || *p == '-') p++;
  size_t n = strlen(p);
  return n == 7 && all_digits(p);
}

static int is_crypto(const char *s) {
  size_t n = strlen(s);
  if (n == 42 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && all_hex(s + 2, 40)) return 1;
  if (n >= 42 && n <= 62 && !strncasecmp(s, "bc1", 3)) {
    for (const char *p = s; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
    return 1;
  }
  if ((s[0] == '1' || s[0] == '3') && n >= 26 && n <= 35) {
    for (const char *p = s; *p; p++)
      if (!isalnum((unsigned char)*p) || *p == '0' || *p == 'O' || *p == 'I' || *p == 'l')
        return 0;
    return 1;
  }
  return 0;
}

static const char *shape_of(const char *v) {
  size_t n = strlen(v);
  if (is_email(v)) return "email";
  if (is_ip(v)) return "ip";
  const char *slash = strchr(v, '/');
  if (slash && slash != v && all_digits(slash + 1) && strlen(slash + 1) <= 3) {
    char head[64];
    size_t hl = (size_t)(slash - v);
    if (hl < sizeof head) {
      memcpy(head, v, hl); head[hl] = 0;
      if (is_ip(head)) return "subnet";
    }
  }
  if (n > 2 && (v[0] == 'A' || v[0] == 'a') && (v[1] == 'S' || v[1] == 's') &&
      all_digits(v + 2) && n <= 12) return "asn";
  if (is_cve(v)) return "cve";
  if ((n == 32 || n == 40 || n == 64) && all_hex(v, n)) return "hash";
  if (is_crypto(v)) return "crypto";
  if (is_url(v)) return "url";
  if (is_mac(v)) return "mac";
  if (is_coordinates(v)) return "coordinates";
  if (is_domain(v)) return "domain";
  if (is_phone(v)) return "phone";
  if (is_imo(v)) return "vessel";
  return NULL;
}

const char *route_shape_type(const char *value) {
  if (!value) return NULL;
  while (isspace((unsigned char)*value)) value++;
  size_t len = strlen(value);
  while (len > 0 && isspace((unsigned char)value[len - 1])) len--;
  if (len == 0 || len >= 512) return NULL;
  char buf[512];
  memcpy(buf, value, len);
  buf[len] = 0;
  return shape_of(buf);
}

int route_shape_authoritative(const char *shape) {
  static const char *const SURE[] = { "email", "ip", "cve", "asn", "subnet",
                                      "mac", "coordinates", NULL };
  if (!shape) return 0;
  for (int i = 0; SURE[i]; i++) if (!strcmp(SURE[i], shape)) return 1;
  return 0;
}

const char *route_shape_foreign(const char *value) {
  const char *sh = route_shape_type(value);
  if (!sh || !strcmp(sh, "phone")) return NULL;
  return sh;
}

int route_digits_exact(const char *value, int n, char *out, size_t cap) {
  if (out && cap) out[0] = 0;
  if (!value || n <= 0 || !out || cap < (size_t)n + 1) return 0;
  const char *p = value;
  while (*p == ' ') p++;
  int letters = 0;
  while (isalpha((unsigned char)p[letters])) letters++;
  if (letters > 3) return 0;
  p += letters;
  if (letters && (*p == '-' || *p == ' ')) p++;
  int nd = 0;
  for (; *p; p++) {
    if (isdigit((unsigned char)*p)) {
      if (nd >= n) return 0;
      out[nd++] = *p;
    } else if (*p == ' ' || *p == '-') {
      if (!nd) return 0;
    } else {
      return 0;
    }
  }
  out[nd] = 0;
  if (nd != n) { out[0] = 0; return 0; }
  return 1;
}

/* ---- the query ------------------------------------------------------------ */

static void q_add(route_query *q, const char *t) {
  if (!t) return;
  for (int i = 0; i < q->count; i++) if (!strcmp(q->types[i], t)) return;
  if (q->count < ROUTE_QTYPES_MAX) q->types[q->count++] = t;
}

/* A URL names a host, and the host has WHOIS, DNS and certificates. */
static void q_add_shape(route_query *q, const char *shape) {
  if (!shape) return;
  q_add(q, shape);
  if (!strcmp(shape, "url")) q_add(q, "domain");
}

/* Words a name does not contain and a question does. Short on purpose: the
 * cost of missing one is a few name pivots offered for a sentence, and the
 * similarity share of the menu is still there. */
static int is_function_word(const char *tok) {
  static const char *const W[] = {
    "in", "at", "on", "for", "of", "the", "a", "an", "to", "from", "by",
    "with", "about", "who", "whose", "what", "where", "when", "which", "how",
    "is", "are", "was", "does", "do", "did", "has", "have", "find", "check",
    "search", "lookup", "look", "get", "show", "list", "track", "near", "and",
    "or", "this", "that", "my", "any", "all", "recent", "latest", "news",
    "weather", NULL };
  for (int i = 0; W[i]; i++) if (!strcasecmp(tok, W[i])) return 1;
  return 0;
}

/* A query typed in Japanese spelling: "８．８．８．８", "０９０ー１２３４ー５６７８",
 * "ｊｏｈｎ．ｄｏｅ＠ｅｘａｍｐｌｅ．ｃｏｍ", or an entity inside Japanese text
 * ("example.orgのドメインの所有者は？"). The shapes are ASCII, so the query is
 * folded with lib/jpnorm (the fold the index uses) and judged again. Only a
 * SHAPE found this way is accepted: the fold also lower-cases and turns
 * katakana into hiragana, and a name must keep going through the unfolded
 * path below. Returns 1 when `out` was filled. */
static int fold_retry(const char *whole, route_query *out) {
  int high = 0;
  for (const char *p = whole; *p; p++) if ((unsigned char)*p >= 0x80) { high = 1; break; }
  if (!high) return 0;
  char *f = jpnorm_fold_dup(whole);
  if (!f) return 0;
  /* ー (U+30FC) between two digits is the hyphen of a phone number */
  for (char *p = f; *p; p++) {
    if (!strncmp(p, "\xE3\x83\xBC", 3) && p > f && isdigit((unsigned char)p[-1]) &&
        isdigit((unsigned char)p[3])) {
      *p = '-';
      memmove(p + 1, p + 3, strlen(p + 3) + 1);
    }
  }
  int done = 0;
  const char *sh = shape_of(f);
  if (sh) { q_add_shape(out, sh); out->bare = 1; done = 1; }
  else {
    /* ASCII runs inside the text: an entity glued to Japanese words */
    const char *p = f;
    while (*p) {
      while (*p && !((unsigned char)*p < 0x80 && (isalnum((unsigned char)*p) || *p == '+'))) p++;
      const char *s = p;
      while (*p && (unsigned char)*p < 0x80 && !isspace((unsigned char)*p) &&
             (isalnum((unsigned char)*p) || strchr("@._:/+-", *p))) p++;
      size_t n = (size_t)(p - s);
      if (n < 4 || n >= 256) continue;
      char run[256];
      memcpy(run, s, n); run[n] = 0;
      while (n && strchr(".-:", run[n - 1])) run[--n] = 0;
      q_add_shape(out, shape_of(run));
    }
    if (out->count > 0) done = 1;
  }
  free(f);
  return done;
}

void route_query_types(const char *query, route_query *out) {
  if (!out) return;
  memset(out, 0, sizeof *out);
  if (!query) return;
  while (isspace((unsigned char)*query)) query++;
  size_t len = strlen(query);
  while (len > 0 && isspace((unsigned char)query[len - 1])) len--;
  if (len == 0 || len >= 1024) return;

  char whole[1024];
  memcpy(whole, query, len);
  whole[len] = 0;

  /* The whole query first. */
  q_add_shape(out, shape_of(whole));
  if (out->count > 0) { out->bare = 1; return; }
  if (fold_retry(whole, out)) return;

  enum { MAXTOK = 48 };
  char copy[1024];
  memcpy(copy, whole, len + 1);
  char *toks[MAXTOK];
  int nt = 0, words = 0, plain = 1, sentence = 0, ascii_ident = 1;
  char *save = NULL;
  for (char *tok = strtok_r(copy, " \t\r\n", &save); tok;
       tok = strtok_r(NULL, " \t\r\n", &save)) {
    /* Strip the punctuation a sentence wraps around an entity. */
    while (*tok && strchr("\"'(<[", *tok)) tok++;
    size_t tl = strlen(tok);
    while (tl > 0 && strchr("\"').;:!?>]", tok[tl - 1])) tok[--tl] = 0;
    if (tl == 0) continue;
    words++;
    if (nt < MAXTOK) toks[nt++] = tok;
    if (is_function_word(tok)) sentence = 1;
    for (size_t i = 0; i < tl; i++) {
      unsigned char c = (unsigned char)tok[i];
      if (!(isalpha(c) || c == '\'' || c == '-' || c >= 0x80)) plain = 0;
      if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) ascii_ident = 0;
    }
  }
  for (int i = 0; i < nt; i++) {
    /* a trailing comma belongs to the sentence unless a number follows it */
    char one[256];
    snprintf(one, sizeof one, "%s", toks[i]);
    size_t ol = strlen(one);
    if (ol && one[ol - 1] == ',') one[ol - 1] = 0;
    /* "35.6812, 139.7671" inside a sentence: two tokens, one entity */
    if (i + 1 < nt) {
      char pair[256];
      snprintf(pair, sizeof pair, "%s %s", toks[i], toks[i + 1]);
      size_t pl = strlen(pair);
      if (pl && pair[pl - 1] == ',') pair[pl - 1] = 0;
      if (is_coordinates(pair)) { q_add(out, "coordinates"); i++; continue; }
    }
    /* "+81 90 1234 5678" inside a sentence: a run of digit groups */
    if (toks[i][0] == '+' || isdigit((unsigned char)toks[i][0])) {
      char run[256];
      size_t rl = 0;
      int j = i;
      for (; j < nt; j++) {
        const char *t = toks[j];
        int ok = *t != 0;
        for (const char *p = t; *p && ok; p++)
          ok = isdigit((unsigned char)*p) || *p == '-' || *p == '(' || *p == ')' ||
               (*p == '+' && p == t && j == i);
        if (!ok || rl + strlen(t) + 2 >= sizeof run) break;
        rl += (size_t)snprintf(run + rl, sizeof run - rl, "%s%s", j > i ? " " : "", t);
      }
      if (j - i >= 2 && is_phone(run)) { q_add(out, "phone"); i = j - 1; continue; }
    }
    q_add_shape(out, shape_of(one));
  }
  if (out->count > 0) {
    if (words == 1) out->bare = 1;
    return;
  }
  if (words == 0) return;

  /* No shape anywhere. One to four plain words with no function word is how
   * a name is typed — of a person, a company or an account. Longer than that
   * is a sentence, and a sentence is what similarity is good at. */
  if (plain && !sentence && words <= 4) {
    out->guessed = out->bare = 1;
    if (words == 1) q_add(out, "username");
    q_add(out, "person");
    q_add(out, "company");
    if (words > 1) q_add(out, "username");
  } else if (words == 1 && ascii_ident && !sentence) {
    /* john_doe99: one token of identifier characters is a handle */
    out->guessed = out->bare = 1;
    q_add(out, "username");
  }
}

/* ---- grounding ------------------------------------------------------------ */

static char *squash(const char *in) {
  size_t n = strlen(in);
  char *o = malloc(n + 1);
  if (!o) return NULL;
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)in[i];
    if (isspace(c) || c == '-' || c == '(' || c == ')') continue;
    o[j++] = (char)tolower(c);
  }
  o[j] = 0;
  return o;
}

int route_value_in_text(const char *value, const char *text) {
  if (!value || !text) return 0;
  char *v = squash(value), *t = squash(text);
  int found = v && t && *v && strstr(t, v) != NULL;
  free(v); free(t);
  return found;
}

/* ---- pivot labels --------------------------------------------------------- */

/* THE HAND TABLE. A hand-written pivot has no hpengine row, so nothing in
 * the registry declares what it takes; this does, one row each, and each row
 * restates what that pivot's OWN DESCRIPTION says (read off the registry on
 * 2026-12-04) — the same rule core/service_aliases.c is written to. Format:
 * "primary[,primary]|accepted[,accepted]"; `*` = a free-text search that
 * takes whatever it is given. ORDER MATTERS: within a type, the menu offers
 * these in this order when the query is a bare entity, so the canonical
 * service for a type comes first.
 *
 * tests/unit/test_route_types.c checks every id is a registered entity pivot
 * and that every (shaped type, service) pair grammars/fewshot_analysis.jsonl
 * teaches the model is accepted here — the gate must never refuse what the
 * examples recommend. */
static const struct { const char *id, *types, *sample; } RT_TABLE[] = {
  /* ip */
  { "IP_GEOLOCATION", "ip|domain", NULL },
  { "IP_REPUTATION", "ip|domain", NULL },
  { "ASN_LOOKUP", "ip", NULL },
  { "REVERSE_DNS", "ip", NULL },
  { "BGP_LOOKUP", "ip,asn", NULL },
  { "THREAT_INTEL", "ip|domain", NULL },
  { "SHODAN_SEARCH", "ip|domain", NULL },
  { "TOR_EXIT_CHECK", "ip", NULL },
  { "GREYNOISE_COMMUNITY", "ip", NULL },
  { "THREAT_FEED_LOOKUP", "ip|domain,url,hash", NULL },
  { "CENSYS_SEARCH", "ip|domain", NULL },
  { "SHODAN_INTERNETDB", "ip", NULL },
  { "STOPFORUMSPAM_IP", "ip", NULL },
  { "IPAPI_GLOBAL", "ip", NULL },
  { "IPQUERY_IP", "ip", NULL },
  { "RDAP_IP", "ip", NULL },
  { "IP_GUIDE", "ip", NULL },
  { "BGP_PREFIX_SEARCH", "ip|subnet", NULL },
  { "ABUSEIPDB_CHECK", "ip", NULL },
  { "IPINFO_LOOKUP", "ip", NULL },
  { "IPQUALITYSCORE_IP", "ip", NULL },
  { "ONYPHE_SUMMARY", "ip", NULL },
  { "BINARYEDGE_IP", "ip", NULL },
  { "CRIMINALIP_IP", "ip", NULL },
  { "BGPVIEW", "asn,ip", NULL },
  { "RIPESTAT_GLOBAL", "asn,ip", NULL },
  /* asn, prefix */
  { "RDAP_ASN", "asn", NULL },
  { "RIPE_WHOIS_SEARCH", "asn", NULL },
  { "BGP_RANKING_ASN", "asn", NULL },
  { "IRR_EXPLORER_PREFIX", "subnet", NULL },
  /* domain */
  { "DOMAIN_WHOIS", "domain", NULL },
  { "DNS_RECORDS", "domain", NULL },
  { "SUBDOMAIN_FINDER", "domain", NULL },
  { "CERTIFICATE_TRANSPARENCY", "domain", NULL },
  { "SSL_ANALYZER", "domain", NULL },
  { "DOMAIN_AGE", "domain", NULL },
  { "DOMAIN_HISTORY", "domain", NULL },
  { "HISTORICAL_WHOIS", "domain", NULL },
  { "TECH_STACK_DETECTION", "domain,url", NULL },
  { "EMAIL_HARVESTER", "domain", NULL },
  { "RDAP_LOOKUP", "domain", NULL },
  { "DOH_RESOLVE", "domain", NULL },
  { "CERTSPOTTER", "domain", NULL },
  { "URLSCAN_SEARCH", "domain", NULL },
  { "HACKERTARGET", "domain", NULL },
  { "CIRCL_PDNS", "domain", NULL },
  { "SUBDOMAIN_CENTER", "domain", NULL },
  { "DNSTWISTER_TYPOSQUAT", "domain", NULL },
  { "COMMONCRAWL_CDX", "domain", NULL },
  { "ARCHIVE_IT_TIMEMAP", "domain", NULL },
  { "DOH_ADGUARD", "domain", NULL },
  { "HOST_IO_FULL", "domain", NULL },
  { "FULLHUNT_DOMAIN", "domain", NULL },
  { "HUNTER_IO", "domain", NULL },
  { "PULSEDIVE_INDICATOR", "|domain,ip,url", NULL },
  { "VIRUSTOTAL_LOOKUP", "hash|domain,ip", NULL },
  /* url */
  { "URL_ANALYZER", "url", NULL },
  { "WAYBACK_MACHINE", "url", NULL },
  { "PDF_ANALYZER", "url", NULL },
  { "DOCUMENT_ANALYZER", "url", NULL },
  { "EXIF_EXTRACTOR", "url", NULL },
  /* email */
  { "SOCIAL_EMAIL", "email", NULL },
  { "BREACH_INDEX_EMAIL", "email", NULL },
  { "EMAILREP_LOOKUP", "email", NULL },
  { "GITHUB_COMMITS_BY_EMAIL", "email", NULL },
  { "GRAVATAR_GLOBAL", "email", "beau@dentedreality.com.au" },
  { "DEHASHED_SEARCH", "email|*", NULL },
  /* PASSWORD_CHECKER is not here (2026-12-07): its own description says it
   * takes a PASSWORD and checks it against Pwned Passwords. It carried
   * "|email", so an email address was accepted and checked AS a password —
   * which answers a question nobody asked, and the few-shot examples taught
   * the model to send every email there. No vocabulary type is a password,
   * so it is unlabelled: never offered by type, never refused. */
  { "DARK_WEB_MONITOR", "|email,*", NULL },
  { "PASTE_SITE_SEARCH", "|email,*", NULL },
  { "DATA_EXTRACTOR", "|email,*", NULL },
  /* phone */
  { "PHONE_LOOKUP", "phone", NULL },
  { "CARRIER_LOOKUP", "phone", NULL },
  { "PHONE_REPUTATION", "phone", NULL },
  { "NUMVERIFY_PHONE", "phone", NULL },
  { "BREACH_INDEX_PHONE", "phone", NULL },
  /* hash */
  { "HASH_LOOKUP", "hash", NULL },
  { "MALWARE_ANALYSIS", "hash|url,domain,ip", NULL },
  { "IOC_LOOKUP", "hash|ip,domain,url", NULL },
  { "HYBRIDANALYSIS_HASH", "hash", NULL },
  /* cve */
  { "cve-program-record-api", "cve", NULL },
  { "NVD_CVE", "cve|*", NULL },
  { "EPSS_SCORES", "cve", NULL },
  { "REDHAT_CVE", "cve", NULL },
  /* mac */
  { "MAC_VENDOR_LOOKUP", "mac", NULL },
  { "WIFI_LOOKUP", "mac", NULL },
  /* coordinates, address */
  { "REVERSE_GEOCODING", "coordinates|address", NULL },
  { "BIGDATACLOUD_REVERSE", "coordinates", NULL },
  { "MARINE_REGIONS_BY_COORD", "coordinates", NULL },
  { "WEATHER_SERVICE", "address|coordinates", NULL },
  { "GEOCODING", "address|coordinates", NULL },
  { "ADDRESS_RESOLVER", "address|coordinates", NULL },
  { "NOMINATIM_GLOBAL", "address", NULL },
  { "PHOTON_GEOCODE", "address", NULL },
  /* crypto */
  { "CRYPTO_TRACKER", "crypto", NULL },
  { "ETHERSCAN_BALANCE", "crypto", NULL },
  { "DEFI_TRACKER", "crypto", NULL },
  { "EXCHANGE_FLOW", "crypto", NULL },
  { "WHALE_ALERT", "crypto", NULL },
  /* person */
  { "PERSON_SEARCH", "person", NULL },
  { "SANCTIONS_CHECK", "person|company,*", NULL },
  { "PEP_CHECK", "person|company", NULL },
  { "WATCHLIST_CHECK_NEW", "person|company,*", NULL },
  { "OPENSANCTIONS", "person|company,*", NULL },
  { "COURT_RECORDS", "|person,company,*", NULL },
  { "LEGAL_SEARCH", "|person,company,*", NULL },
  { "CRIMINAL_RECORDS", "|person", NULL },
  { "ACADEMIC_SEARCH", "|person,*", NULL },
  { "FBI_WANTED", "|person", NULL },
  /* company */
  { "COMPANY_SEARCH", "company|person", NULL },
  { "COMPANY_LOOKUP", "company", NULL },
  { "LEI_SEARCH", "company", NULL },
  { "GBIZINFO", "company", NULL },
  { "OPENCORPORATES", "company", NULL },
  { "GLEIF_LEI", "company", NULL },
  { "SEC_EDGAR_SEARCH", "|company,person", NULL },
  /* a VAT NUMBER (EU VIES: two-letter country + digits), never a company
   * name: "Acme Corp" became country AC, number "meCorp". It was "|company"
   * before tax_id existed, which REFUSED the tax_id it is for. */
  { "VAT_VALIDATOR", "tax_id", "IE6388047V" },
  { "TRADEMARK_SEARCH", "|company,*", NULL },
  { "BANKRUPTCY_SEARCH", "|company,person", NULL },
  { "UFOCATCH", "|company", NULL },
  { "INVOICE_REGISTRY", "|company", NULL },
  { "CONSTRUCTION_LICENSE", "|company", NULL },
  { "FSA_FINBIZ_REGISTRY", "|company", NULL },
  { "NPO_PORTAL", "|company", NULL },
  /* username */
  { "SOCIAL_USERNAME", "username|person", NULL },
  { "WHATSMYNAME", "username", NULL },
  { "GITHUB_USER", "username", NULL },
  { "GITLAB_USER", "username", "gitlab-bot" },
  { "KEYBASE", "username", "malgorithms" },
  { "HN_USER", "username", NULL },
  { "BREACH_INDEX_USERNAME", "username", NULL },
  { "GITHUB_GISTS", "username", NULL },
  { "MASTODON_SEARCH", "|username", NULL },
  { "BLUESKY_ACTOR_SEARCH", "|username", NULL },
  { "GITHUB_CODE_SEARCH", "|username,*", NULL },
  { "CREDENTIAL_LEAK_SEARCH", "|username,*", NULL },
  /* vessel, aircraft */
  /* vehicle: its description is "Plate -> vehicle/owner" (2026-12-07) */
  { "LICENSE_PLATE_LOOKUP", "vehicle", NULL },
  { "VESSEL_TRACKER", "vessel", NULL },
  { "FLIGHT_TRACKER", "flight", NULL },
  { "ADSBDB_AIRCRAFT", "flight", "3c6444" },
  /* free text: labelled so they are never refused, listed for no type */
  { "NEWS_AGGREGATOR", "|person,company,*", NULL },
  { "NEWS_ARCHIVE", "|*", NULL },
  { "JP_CORPUS_LOOKUP", "|*", NULL },
  /* THE SECOND PART (2026-12-06): every pivot the first pivot sweep could not
   * get an answer from, labelled by reading its row — URL template, bound
   * parameter, description, collector — with a real public sample each.
   * Appended, so the canonical order above is untouched. */
#define RL(id, types, sample) { id, types, sample },
#include "route_labels.def"
#undef RL
};
#define RT_NTABLE ((int)(sizeof RT_TABLE / sizeof *RT_TABLE))

const char *route_table_row(int i, const char **types) {
  if (i < 0 || i >= RT_NTABLE) return NULL;
  if (types) *types = RT_TABLE[i].types;
  return RT_TABLE[i].id;
}

/* ---- THE parameter-name table (2026-12-13: one vocabulary) ----------------
 * The NAME an hpengine row binds its entity token to, and the router types
 * that name says the value is. Names are compared lower-cased with
 * everything but [a-z0-9] removed ("e-mail" → "email", "company_number" →
 * "companynumber", "probe_cc" → "probecc"). Only names that say WHAT the
 * value is: `id`, `number`, `registration`, `callsign` and `entity` are
 * deliberately absent, because each is used for more than one type in this
 * registry. A FREE-TEXT name (TXT) says what the row DOES with the value —
 * searches for it — not what it is: a row bound only to such names is `*`.
 *
 * Until 2026-12-13 there were two tables, this one and the card's
 * (core/source_card.c ET_PARAMS, ten coarse types); a name added to one
 * labelled a row in that system only. The card's names are folded in here,
 * each under the router type the old bridge gave it (place → address,
 * aircraft → flight, domain_ip → the precise type the name says), and the
 * card's mask is now DERIVED from the label (route_card_bits). Never add a
 * name from a source's id or description: only from what a row binds. */
#define TXT 0, 1
static const struct { const char *name; unsigned bits; int text; } RT_PARAMS[] = {
  { "domain", RT_DOMAIN, 0 }, { "domainname", RT_DOMAIN, 0 },
  { "hostname", RT_DOMAIN, 0 }, { "host", RT_DOMAIN, 0 }, { "fqdn", RT_DOMAIN, 0 },
  { "website", RT_DOMAIN, 0 }, { "site", RT_DOMAIN, 0 }, { "url", RT_URL, 0 },
  { "ip", RT_IP, 0 }, { "ipaddress", RT_IP, 0 }, { "ipaddr", RT_IP, 0 },
  { "asn", RT_ASN, 0 }, { "autnum", RT_ASN, 0 }, { "prefix", RT_SUBNET, 0 },
  { "resource", RT_IP | RT_ASN | RT_SUBNET, 0 },   /* RIPEstat */
  { "email", RT_EMAIL, 0 }, { "mail", RT_EMAIL, 0 }, { "emailaddress", RT_EMAIL, 0 },
  { "phone", RT_PHONE, 0 }, { "phonenumber", RT_PHONE, 0 }, { "msisdn", RT_PHONE, 0 },
  { "tel", RT_PHONE, 0 }, { "telephone", RT_PHONE, 0 }, { "mobile", RT_PHONE, 0 },
  { "imo", RT_VESSEL, 0 }, { "mmsi", RT_VESSEL, 0 }, { "vessel", RT_VESSEL, 0 },
  { "vesselname", RT_VESSEL, 0 }, { "ship", RT_VESSEL, 0 }, { "shipname", RT_VESSEL, 0 },
  { "icao24", RT_FLIGHT, 0 }, { "icao", RT_FLIGHT, 0 }, { "tail", RT_FLIGHT, 0 },
  { "tailnumber", RT_FLIGHT, 0 }, { "aircraft", RT_FLIGHT, 0 },
  { "lei", RT_COMPANY, 0 }, { "cik", RT_COMPANY, 0 }, { "siren", RT_COMPANY, 0 },
  { "siret", RT_COMPANY, 0 }, { "company", RT_COMPANY, 0 },
  { "companyname", RT_COMPANY, 0 }, { "companynumber", RT_COMPANY, 0 },
  { "corporate", RT_COMPANY, 0 }, { "corporatenumber", RT_COMPANY, 0 },
  { "firm", RT_COMPANY, 0 }, { "ticker", RT_COMPANY, 0 }, { "orgnr", RT_COMPANY, 0 },
  { "organisation", RT_COMPANY, 0 }, { "organization", RT_COMPANY, 0 },
  { "cnpj", RT_COMPANY, 0 }, { "krs", RT_COMPANY, 0 }, { "regon", RT_COMPANY, 0 },
  { "vat", RT_COMPANY, 0 }, { "vatnumber", RT_COMPANY, 0 }, { "ogrn", RT_COMPANY, 0 },
  { "houjinbangou", RT_COMPANY, 0 }, { "businessname", RT_COMPANY, 0 },
  { "person", RT_PERSON, 0 }, { "personname", RT_PERSON, 0 },
  { "surname", RT_PERSON, 0 }, { "lastname", RT_PERSON, 0 },
  { "familyname", RT_PERSON, 0 }, { "firstname", RT_PERSON, 0 },
  { "givenname", RT_PERSON, 0 }, { "fullname", RT_PERSON, 0 },
  { "author", RT_PERSON, 0 }, { "officer", RT_PERSON, 0 },
  { "officername", RT_PERSON, 0 }, { "director", RT_PERSON, 0 },
  { "politician", RT_PERSON, 0 }, { "candidate", RT_PERSON, 0 },
  { "lat", RT_COORDINATES, 0 }, { "latitude", RT_COORDINATES, 0 },
  { "lon", RT_COORDINATES, 0 }, { "lng", RT_COORDINATES, 0 },
  { "longitude", RT_COORDINATES, 0 },
  { "place", RT_ADDRESS, 0 }, { "placename", RT_ADDRESS, 0 }, { "city", RT_ADDRESS, 0 },
  { "address", RT_ADDRESS, 0 }, { "location", RT_ADDRESS, 0 },
  { "geocode", RT_ADDRESS, 0 }, { "postcode", RT_ADDRESS, 0 },
  { "postalcode", RT_ADDRESS, 0 }, { "zip", RT_ADDRESS, 0 },
  { "zipcode", RT_ADDRESS, 0 }, { "municipality", RT_ADDRESS, 0 },
  { "prefecture", RT_ADDRESS, 0 },
  /* 2026-12-06: the finer vocabulary (route_types.h) */
  { "doi", RT_DOCUMENT, 0 }, { "isbn", RT_DOCUMENT, 0 }, { "issn", RT_DOCUMENT, 0 },
  { "arxiv", RT_DOCUMENT, 0 }, { "arxivid", RT_DOCUMENT, 0 }, { "pmid", RT_DOCUMENT, 0 },
  { "isin", RT_SECURITY, 0 }, { "cusip", RT_SECURITY, 0 },
  { "package", RT_PACKAGE, 0 }, { "packagename", RT_PACKAGE, 0 }, { "pkg", RT_PACKAGE, 0 },
  { "crate", RT_PACKAGE, 0 }, { "module", RT_PACKAGE, 0 }, { "gem", RT_PACKAGE, 0 },
  { "vin", RT_VEHICLE, 0 }, { "make", RT_VEHICLE, 0 },
  /* country_code and probe_cc were spelled with their underscore until
   * 2026-12-13, which the normalised name never has: they matched nothing. */
  { "countrycode", RT_COUNTRY, 0 }, { "probecc", RT_COUNTRY, 0 },
  { "iso2", RT_COUNTRY, 0 }, { "iso3", RT_COUNTRY, 0 },
  { "cuit", RT_TAX_ID, 0 }, { "cui", RT_TAX_ID, 0 }, { "nip", RT_TAX_ID, 0 },
  { "oib", RT_TAX_ID, 0 }, { "ico", RT_TAX_ID, 0 }, { "ruc", RT_TAX_ID, 0 },
  { "rut", RT_TAX_ID, 0 }, { "inn", RT_TAX_ID, 0 }, { "abn", RT_TAX_ID, 0 },
  { "taxid", RT_TAX_ID, 0 }, { "tin", RT_TAX_ID, 0 }, { "ein", RT_TAX_ID, 0 },
  /* 2026-12-12: read off the names the router-unlabelled rows bind, each
   * kept only where the name alone says what the value is (as above). A
   * party, payee, beneficiary or sanctioned/excluded name is a person OR a
   * company: both, never a guess between them. */
  { "contributorname", RT_PERSON, 0 }, { "candidatename", RT_PERSON, 0 },
  { "lobbyistname", RT_PERSON, 0 }, { "namelast", RT_PERSON, 0 },
  { "namelasticontains", RT_PERSON, 0 }, { "personnamelasticontains", RT_PERSON, 0 },
  { "politicianlabelcn", RT_PERSON, 0 },
  { "companynameincludes", RT_COMPANY, 0 }, { "legalbusinessname", RT_COMPANY, 0 },
  { "contributoremployer", RT_COMPANY, 0 }, { "denominationunitelegale", RT_COMPANY, 0 },
  { "clientname", RT_COMPANY, 0 },
  { "registrantname", RT_PERSON | RT_COMPANY, 0 }, { "payeename", RT_PERSON | RT_COMPANY, 0 },
  { "exclusionname", RT_PERSON | RT_COMPANY, 0 },
  { "nomesancionado", RT_PERSON | RT_COMPANY, 0 },
  { "beneficiario", RT_PERSON | RT_COMPANY, 0 }, { "partyname", RT_PERSON | RT_COMPANY, 0 },
  { "party", RT_PERSON | RT_COMPANY, 0 }, { "parties", RT_PERSON | RT_COMPANY, 0 },
  { "pdefendant", RT_PERSON | RT_COMPANY, 0 },
  { "gstin", RT_TAX_ID, 0 }, { "nroruc", RT_TAX_ID, 0 }, { "prif", RT_TAX_ID, 0 },
  { "cnpjcontratada", RT_TAX_ID, 0 }, { "payeredrpou", RT_TAX_ID, 0 },
  { "edrpou", RT_TAX_ID, 0 }, { "slegalpersonidnumber", RT_TAX_ID, 0 },
  { "supplierbiin", RT_TAX_ID, 0 },
  { "cveid", RT_CVE, 0 }, { "cve", RT_CVE, 0 },
  { "flightiata", RT_FLIGHT, 0 }, { "username", RT_USERNAME, 0 },
  { "originasn", RT_ASN, 0 }, { "idlist", RT_DOCUMENT, 0 },
  /* not the bare `date`: a row binding it is asked the day, not a date to
   * look up (PL_VAT_BY_REGON bound its REGON to it until 2026-12-12) */
  { "datestart", RT_DATE, 0 }, { "dateend", RT_DATE, 0 },
  { "registrationdatestart", RT_DATE, 0 }, { "registrationdateend", RT_DATE, 0 },
  { "startperiod", RT_DATE, 0 },
  { "postnr", RT_ADDRESS, 0 }, { "postcodenumeriek", RT_ADDRESS, 0 },
  { "propertyaddresspostcode", RT_ADDRESS, 0 },
  /* the source's OWN record id: never offered by type, refused for a shape */
  { "station", RT_IDENTIFIER, 0 }, { "sta", RT_IDENTIFIER, 0 },
  { "corpcode", RT_IDENTIFIER, 0 }, { "companyid", RT_IDENTIFIER, 0 },
  { "licenceid", RT_IDENTIFIER, 0 }, { "geonameid", RT_IDENTIFIER, 0 },
  { "logindex", RT_IDENTIFIER, 0 }, { "disposerid", RT_IDENTIFIER, 0 },
  { "canonicalid", RT_IDENTIFIER, 0 }, { "referentiecoderdw", RT_IDENTIFIER, 0 },
  { "volgnummer", RT_IDENTIFIER, 0 },
  /* ---- folded in from the card's table (core/source_card.c ET_PARAMS,
   * 2026-12-06 .. 2026-12-10), each under the type the router's bridge gave
   * it. razón social: the registered legal name of a company. An
   * organisation's name: nazevOrg (cs "název organizace"), OBMENO (sk
   * "obchodné meno"), estName (establishment), nomeEntidade (pt), and the
   * firm / organisation fields of openFDA, PatentsView, Open Payments and
   * the Global Fund; an affiliation or ROR id is an institution. */
  { "razonsocial", RT_COMPANY, 0 }, { "organizationname", RT_COMPANY, 0 },
  { "organisationname", RT_COMPANY, 0 }, { "nazevorg", RT_COMPANY, 0 },
  { "obmeno", RT_COMPANY, 0 }, { "estname", RT_COMPANY, 0 },
  { "nomeentidade", RT_COMPANY, 0 }, { "businessaccountingno", RT_COMPANY, 0 },
  { "recallingfirm", RT_COMPANY, 0 }, { "manufacturername", RT_COMPANY, 0 },
  { "assigneeorganization", RT_COMPANY, 0 },
  { "teachinghospitalname", RT_COMPANY, 0 },
  { "amgpomakingpaymentname", RT_COMPANY, 0 },
  { "principalrecipientname", RT_COMPANY, 0 },
  { "affiliation", RT_COMPANY, 0 }, { "affil", RT_COMPANY, 0 },
  { "ror", RT_COMPANY, 0 }, { "rorid", RT_COMPANY, 0 },
  /* A person: ORCID iD; Open Payments' physician_last_name. */
  { "orcid", RT_PERSON, 0 }, { "physicianlastname", RT_PERSON, 0 },
  /* A place: a port's name; an Indian PIN code / post office. (Not
   * `rawaddr`: blockchain.info's raw wallet address.) */
  { "portname", RT_ADDRESS, 0 }, { "pincode", RT_ADDRESS, 0 },
  { "postoffice", RT_ADDRESS, 0 },
  /* A publication, patent or case document number. */
  { "pmcid", RT_DOCUMENT, 0 }, { "patent", RT_DOCUMENT, 0 },
  { "patentnumber", RT_DOCUMENT, 0 }, { "docket", RT_DOCUMENT, 0 },
  { "casenumber", RT_DOCUMENT, 0 }, { "document", RT_DOCUMENT, 0 },
  { "documentnumber", RT_DOCUMENT, 0 },
  /* FREE TEXT. `q`, `query`, `search`, `term` and `name` name no TYPE; they
   * do name what the row does with the value — search for it. `id`,
   * `number`, `registration`, `callsign` and `entity` stay absent: they look
   * a value UP rather than search for it. */
  { "q", TXT }, { "query", TXT }, { "search", TXT }, { "searchterm", TXT },
  { "searchtext", TXT }, { "searchword", TXT }, { "searchwords", TXT },
  { "keyword", TXT }, { "keywords", TXT }, { "kw", TXT }, { "kywd", TXT },
  { "term", TXT }, { "terms", TXT }, { "text", TXT }, { "fulltext", TXT },
  { "freetext", TXT }, { "srsearch", TXT }, { "suchworte", TXT },
  { "querystring", TXT }, { "word", TXT }, { "words", TXT }, { "title", TXT },
  { "name", TXT }, { "titel", TXT }, { "searchquery", TXT }, { "qs", TXT },
  { "s", TXT },
  /* The same two words in the registry's other languages (2026-12-06):
   * name — nome (pt/it), nom (fr), nombre (es), navn (no/da), naam (nl),
   * namn (sv), nimi (fi), nm; search — buscar/busqueda (es), texto (pt/es),
   * suche (de), recherche (fr), zoeken (nl), sok (sv); compound spellings. */
  { "nome", TXT }, { "nom", TXT }, { "nombre", TXT }, { "navn", TXT },
  { "naam", TXT }, { "namn", TXT }, { "nimi", TXT }, { "nm", TXT },
  { "buscar", TXT }, { "busqueda", TXT }, { "texto", TXT }, { "suche", TXT },
  { "recherche", TXT }, { "zoeken", TXT }, { "sok", TXT }, { "any", TXT },
  { "qterm", TXT }, { "searchvalue", TXT }, { "searchphrase", TXT },
  { "searchapifulltext", TXT }, { "namecontains", TXT }, { "entityname", TXT },
  { "querytext", TXT }, { "searchstring", TXT },
  { "queryparameterssearchterm", TXT }, { "filtertitle", TXT }, { "k", TXT },
  /* 2026-12-10: nazev cs, nazwa pl, nev hu, suchtext/suchbegriff de,
   * zoekwoorden nl, txtpesquisa pt, descripcion and denominacion es; NDL's
   * `anywhere=` index. */
  { "nazev", TXT }, { "nazwa", TXT }, { "nev", TXT }, { "suchtext", TXT },
  { "suchbegriff", TXT }, { "zoekwoorden", TXT }, { "txtpesquisa", TXT },
  { "descripcion", TXT }, { "denominacion", TXT }, { "keywordsearch", TXT },
  { "searchname", TXT }, { "searchentity", TXT }, { "filtersearchterm", TXT },
  { "queryterm", TXT }, { "searchqueries", TXT }, { "filterfulltext", TXT },
  { "patenttitle", TXT }, { "anywhere", TXT },
};
#undef TXT
#define RT_NPARAMS (sizeof RT_PARAMS / sizeof *RT_PARAMS)

int route_param_row(int i, const char **name, unsigned *bits, int *text) {
  if (i < 0 || (size_t)i >= RT_NPARAMS) return 0;
  if (name) *name = RT_PARAMS[i].name;
  if (bits) *bits = RT_PARAMS[i].bits;
  if (text) *text = RT_PARAMS[i].text;
  return 1;
}

/* ---- reading the name a token is bound to --------------------------------
 * Moved here from core/source_card.c (2026-12-13) with the table. */

static int is_entity_token(const char *t, size_t n) {
  static const char *const TOK[] = { "q", "Q", "qd", "qc", "qh", "qu", "ql",
                                     "qU", "qn", NULL };
  for (int i = 0; TOK[i]; i++)
    if (strlen(TOK[i]) == n && !strncmp(TOK[i], t, n)) return 1;
  return 0;
}

/* Append "what:v" to the comma list prov once. */
static void prov_add(char *prov, size_t cap, const char *what, const char *v) {
  if (!prov || !cap) return;
  char item[160];
  snprintf(item, sizeof item, "%s:%s", what, v);
  const char *p = prov;
  size_t il = strlen(item);
  while ((p = strstr(p, item))) {
    if ((p == prov || p[-1] == ',') && (p[il] == 0 || p[il] == ',')) return;
    p += il;
  }
  size_t len = strlen(prov);
  if (len + il + 2 > cap) return;
  snprintf(prov + len, cap - len, "%s%s", len ? "," : "", item);
}

/* The normalised name `{…}` at s[p] is bound to, into key (may be ""):
 * `?name={q}`, `/name/{q}`, `"name":"{Q}"`. */
static void bound_name(const char *s, size_t p, char *key, size_t cap) {
  key[0] = 0;
  if (p == 0) return;
  size_t e = p, b;
  char c = s[p - 1];
  if (c == '=') {                                   /* ?name={q} */
    e = p - 1; b = e;
    while (b > 0 && s[b - 1] != '?' && s[b - 1] != '&' && s[b - 1] != ';' &&
           s[b - 1] != '/') b--;
  } else if (c == '/') {                            /* /name/{q} */
    e = p - 1; b = e;
    while (b > 0 && s[b - 1] != '/') b--;
  } else if (c == '"' || c == ':' || c == ' ') {    /* "name":"{Q}" */
    size_t i = p;
    if (s[i - 1] == '"') i--;
    while (i > 0 && s[i - 1] == ' ') i--;
    if (i == 0 || s[i - 1] != ':') return;
    i--;
    while (i > 0 && s[i - 1] == ' ') i--;
    if (i == 0 || s[i - 1] != '"') return;
    e = i - 1; b = e;
    while (b > 0 && s[b - 1] != '"') b--;
  } else {
    return;
  }
  size_t k = 0;
  for (size_t i = b; i < e && k + 1 < cap; i++) {
    unsigned char ch = (unsigned char)s[i];
    if (isalnum(ch)) key[k++] = (char)tolower(ch);
  }
  key[k] = 0;
}

/* Names behind quotes, operators and functions (2026-12-10). bound_name()
 * reads `name={q}`, `/name/{q}` and `"name":"{Q}"`. Many query languages put
 * the token behind quotes or an operator instead; for those the name is
 * still in the template, only further back:
 *   field:%22{q}%22             Lucene / openFDA / Solr (last dotted part)
 *   name=%22{q}%22, '%{q}%'     quoted or wildcarded values
 *   %7B%22field%22%3A%22{q}     URL-encoded JSON
 *   field LIKE '%{q}%', UPPER(field) LIKE UPPER('%{q}%'), field eq {q}
 *   contains(field,'{q}'), suggest(field,"{q}"), substringof('{q}',field)
 *   search("{q}")               the function's own name
 *   conditions[0][property]=field&conditions[0][value]={q}   (DKAN)
 * The result is a NAME looked up in RT_PARAMS like any other; nothing is
 * read from the row's id or description. */
static size_t decode_ascii(const char *s, size_t n, char *out, size_t cap) {
  size_t k = 0;
  for (size_t i = 0; i < n && k + 1 < cap; i++) {
    if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) &&
        isxdigit((unsigned char)s[i + 2])) {
      char hx[3] = { s[i + 1], s[i + 2], 0 };
      long v = strtol(hx, NULL, 16);
      if (v >= 0x20 && v < 0x7f) { out[k++] = (char)v; i += 2; continue; }
    }
    out[k++] = s[i] == '+' ? ' ' : s[i];
  }
  out[k] = 0;
  return k;
}

static int ident_ch(int c) {
  return isalnum(c) || c == '_' || c == '.' || c == '-' || c == '[' || c == ']';
}

static size_t ident_start(const char *b, size_t e) {
  while (e > 0 && ident_ch((unsigned char)b[e - 1])) e--;
  return e;
}

static void norm_key(const char *s, size_t n, char *key, size_t cap) {
  size_t k = 0;
  for (size_t i = 0; i < n && k + 1 < cap; i++)
    if (isalnum((unsigned char)s[i])) key[k++] = (char)tolower((unsigned char)s[i]);
  key[k] = 0;
}

/* `p` is the token's '{', `q` one past its '}'. */
static void bound_name_wrapped(const char *s, size_t p, size_t q, char *key,
                               size_t cap) {
  key[0] = 0;
  enum { WIN = 3000 };
  size_t from = p > WIN ? p - WIN : 0;
  char b[WIN + 8];
  size_t e = decode_ascii(s + from, p - from, b, sizeof b);
  int paren = 0;
  for (;;) {
    while (e > 0 && strchr("\"'%*( ", b[e - 1])) { if (b[e - 1] == '(') paren = 1; e--; }
    size_t st = ident_start(b, e);
    if (paren && e - st == 5 && (!strncasecmp(b + st, "upper", 5) ||
                                 !strncasecmp(b + st, "lower", 5))) {
      e = st; paren = 0; continue;
    }
    break;
  }
  if (e == 0) return;
  size_t st = ident_start(b, e);
  if (paren && st < e) {                           /* fn('{q}' …) */
    if (e - st == 11 && !strncasecmp(b + st, "substringof", 11)) {
      char a[128];
      size_t n = decode_ascii(s + q, strnlen(s + q, 120), a, sizeof a), i = 0;
      while (i < n && (a[i] == '\'' || a[i] == '"' || a[i] == ' ')) i++;
      if (i >= n || a[i] != ',') return;
      i++;
      while (i < n && a[i] == ' ') i++;
      size_t j = i;
      while (j < n && ident_ch((unsigned char)a[j])) j++;
      norm_key(a + i, j - i, key, cap);
    } else {
      norm_key(b + st, e - st, key, cap);
    }
    return;
  }
  if (st < e && ((e - st == 4 && !strncasecmp(b + st, "like", 4)) ||
                 (e - st == 2 && !strncasecmp(b + st, "eq", 2))) &&
      st > 0 && b[st - 1] == ' ') {                /* field LIKE … */
    e = st;
    while (e > 0 && (b[e - 1] == ' ' || b[e - 1] == ')')) e--;
    st = ident_start(b, e);
    norm_key(b + st, e - st, key, cap);
    return;
  }
  if (st != e) return;                             /* no operator before */
  char op = b[e - 1];
  e--;
  if (op == ',') {                                 /* fn(field,'{q}') */
    while (e > 0 && b[e - 1] == ' ') e--;
    st = ident_start(b, e);
    if (st == 0 || b[st - 1] != '(') return;
    norm_key(b + st, e - st, key, cap);
  } else if (op == ':' && e > 0 && b[e - 1] == '"') {   /* "field":"{q}" */
    e--;
    st = e;
    while (st > 0 && b[st - 1] != '"') st--;
    norm_key(b + st, e - st, key, cap);
  } else if (op == ':') {                          /* a.b.field:{q} */
    st = ident_start(b, e);
    const char *dot = NULL;
    for (size_t i = st; i < e; i++) if (b[i] == '.') dot = b + i;
    if (dot) st = (size_t)(dot - b) + 1;
    norm_key(b + st, e - st, key, cap);
  } else if (op == '=') {                          /* name='{q}' */
    st = ident_start(b, e);
    char raw[64];
    snprintf(raw, sizeof raw, "%.*s", (int)(e - st), b + st);
    const char *br = strstr(raw, "[value]");
    if (br && br[7] == 0) {                        /* DKAN conditions */
      char want[80];
      snprintf(want, sizeof want, "%.*s[property]=", (int)(br - raw), raw);
      const char *hit = strstr(b, want);
      if (!hit) return;
      hit += strlen(want);
      size_t n = 0;
      while (hit[n] && hit[n] != '&') n++;
      norm_key(hit, n, key, cap);
    } else {
      norm_key(b + st, e - st, key, cap);
    }
  }
}

static int param_find(const char *key) {
  for (size_t t = 0; key[0] && t < RT_NPARAMS; t++)
    if (!strcmp(RT_PARAMS[t].name, key)) return (int)t;
  return -1;
}

unsigned route_scan_template(const char *s, int wallet, int *text,
                             char *prov, size_t cap) {
  unsigned m = 0;
  if (!s) return 0;
  for (size_t i = 0; s[i]; i++) {
    if (s[i] != '{') continue;
    size_t j = i + 1;
    while (s[j] && s[j] != '}' && j - i < 16) j++;
    if (s[j] != '}' || !is_entity_token(s + i + 1, j - i - 1)) continue;
    char tok[8];
    snprintf(tok, sizeof tok, "%.*s", (int)(j - i - 1), s + i + 1);
    /* the token's own shape: {qh} is a host, {qu} an email's local part */
    if (!strcmp(tok, "qh")) { m |= RT_DOMAIN; prov_add(prov, cap, "token", "qh"); }
    if (!strcmp(tok, "qu")) { m |= RT_EMAIL; prov_add(prov, cap, "token", "qu"); }
    char key[48];
    for (int pass = 0; pass < 2; pass++) {
      if (pass == 0) bound_name(s, i, key, sizeof key);
      else bound_name_wrapped(s, i, j + 1, key, sizeof key);
      /* `address=` on a row gated to a wallet shape is the wallet, not a
       * street (2026-12-06, pivot sweep finding B) */
      if (wallet && !strcmp(key, "address")) key[0] = 0;
      int t = param_find(key);
      if (t < 0) continue;
      m |= RT_PARAMS[t].bits;
      if (RT_PARAMS[t].text && text) *text = 1;
      prov_add(prov, cap, "param", key);
      break;
    }
    i = j;
  }
  return m;
}

/* THE ONE MAPPING from the router's label to the card's ten coarse bits
 * (core/source_card.h SC_ET_*). The card mask is nothing but this applied to
 * route_pivot_types(), so the two can never disagree. Types with no coarse
 * bit (hash, cve, mac, crypto, username, vehicle, package, security, date,
 * country, identifier) map to none. */
unsigned route_card_bits(unsigned rt, int any) {
  unsigned m = 0;
  if (rt & RT_PERSON) m |= SC_ET_PERSON;
  if (rt & (RT_COMPANY | RT_TAX_ID)) m |= SC_ET_COMPANY;
  if (rt & (RT_IP | RT_DOMAIN | RT_URL | RT_ASN | RT_SUBNET)) m |= SC_ET_DOMAIN_IP;
  if (rt & RT_EMAIL) m |= SC_ET_EMAIL;
  if (rt & RT_PHONE) m |= SC_ET_PHONE;
  if (rt & RT_VESSEL) m |= SC_ET_VESSEL;
  if (rt & RT_FLIGHT) m |= SC_ET_AIRCRAFT;
  if (rt & (RT_ADDRESS | RT_COORDINATES)) m |= SC_ET_PLACE;
  if (rt & RT_DOCUMENT) m |= SC_ET_DOCUMENT;
  if (any) m |= SC_ET_TEXT;
  return m;
}

/* A declared `accepts` list (source_def.accepts, core/source_accepts.c,
 * core/source_family.c). The router's own names, plus the card's old words
 * as aliases so no declaration written before 2026-12-13 loses its label:
 * domain_ip → domain,ip (it never said which), place → address, aircraft →
 * flight, text → `*`. Returns 0, or -1 on a word neither vocabulary has. */
int route_accepts_parse(const char *list, unsigned *types, int *any) {
  unsigned m = 0;
  int a = 0;
  if (types) *types = 0;
  if (any) *any = 0;
  if (!list) return 0;
  const char *p = list;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    const char *s = p;
    while (*p && *p != ',') p++;
    size_t n = (size_t)(p - s);
    while (n && s[n - 1] == ' ') n--;
    if (!n) continue;
    char w[32];
    if (n >= sizeof w) return -1;
    memcpy(w, s, n); w[n] = 0;
    unsigned b = route_type_bit(w);
    if (b) m |= b;
    else if (!strcmp(w, "*") || !strcmp(w, "text")) a = 1;
    else if (!strcmp(w, "domain_ip")) m |= RT_DOMAIN | RT_IP;
    else if (!strcmp(w, "place")) m |= RT_ADDRESS;
    else if (!strcmp(w, "aircraft")) m |= RT_FLIGHT;
    else return -1;
  }
  if (types) *types = m;
  if (any) *any = a;
  return 0;
}

typedef struct {
  unsigned types, primary;
  int any;                 /* free-text: accepts whatever it is given */
  int table_rank;          /* row in RT_TABLE, -1 = not in it */
  int want;                /* hp_want of its hpengine row, -1 = none */
  int pivot;               /* an entity pivot (source_kind_of) */
  char *prov;              /* the facts the label came from; NULL = none */
} rt_label;

static rt_label *g_lab;             /* parallel to registry_all() */
static const source_def **g_all;
static int g_n, g_labelled, g_pivots, g_intable;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static unsigned parse_types(const char *s, unsigned *primary, int *any) {
  unsigned all = 0, prim = 0;
  int after_bar = 0;
  *any = 0;
  while (*s) {
    if (*s == '|') { after_bar = 1; s++; continue; }
    if (*s == ',') { s++; continue; }
    const char *e = s;
    while (*e && *e != ',' && *e != '|') e++;
    char name[24];
    snprintf(name, sizeof name, "%.*s", (int)(e - s), s);
    if (!strcmp(name, "*")) *any = 1;
    else {
      unsigned b = route_type_bit(name);
      all |= b;
      if (!after_bar) prim |= b;
    }
    s = e;
  }
  *primary = prim;
  return all;
}

static unsigned want_bits(int w) {
  switch (w) {
    case HP_DOMAIN: return RT_DOMAIN;
    case HP_IP:     return RT_IP;
    case HP_ASN:    return RT_ASN;
    case HP_EMAIL:  return RT_EMAIL;
    case HP_HASH:   return RT_HASH;
    case HP_ICAO24: return RT_FLIGHT;
    case HP_ETH:
    case HP_BTC:    return RT_CRYPTO;
    default:        return 0;       /* ANY, NUMERIC: name no listed type */
  }
}

static const char *want_word(int w) {
  switch (w) {
    case HP_DOMAIN: return "domain";
    case HP_IP:     return "ip";
    case HP_ASN:    return "asn";
    case HP_EMAIL:  return "email";
    case HP_HASH:   return "hash";
    case HP_ICAO24: return "icao24";
    case HP_ETH:    return "eth";
    case HP_BTC:    return "btc";
    default:        return NULL;
  }
}

/* One pivot's label, from — in this order of authority — the hand table
 * (RT_TABLE + route_labels.def, which then decides alone), else hpengine's
 * own `want` gate (primary), the names its entity tokens are bound to
 * (RT_PARAMS, accepted), and what the source DECLARES (source_def.accepts,
 * else core/source_accepts.c, accepted). A free-text name or a declared
 * `text`/`*` makes the row `*` only when nothing else types it: a DNS lookup
 * gated on a domain that also binds `name=` is a domain pivot. */
static void label_one(const source_def *d, rt_label *l) {
  char prov[640] = "";
  const hp_source *h = hp_spec_get(d->id);
  if (h) l->want = (int)h->want;
  if (l->table_rank >= 0) {
    l->types = parse_types(RT_TABLE[l->table_rank].types, &l->primary, &l->any);
    prov_add(prov, sizeof prov, "table", RT_TABLE[l->table_rank].types);
  } else {
    int text = 0;
    if (h) {
      unsigned wb = want_bits((int)h->want);
      const char *ww = want_word((int)h->want);
      l->types |= wb;
      l->primary |= wb;
      if (ww) prov_add(prov, sizeof prov, "want", ww);
      int wallet = h->want == HP_ETH || h->want == HP_BTC;
      l->types |= route_scan_template(h->url, wallet, &text, prov, sizeof prov);
      l->types |= route_scan_template(h->post_body, wallet, &text, prov, sizeof prov);
    }
    /* the definition's own `accepts`, else the evidence table */
    const char *acc = (d->accepts && *d->accepts) ? d->accepts
                                                  : source_accepts_for(d->id);
    if (acc && *acc) {
      unsigned dt = 0;
      int da = 0;
      if (route_accepts_parse(acc, &dt, &da) < 0) {
        fprintf(stderr, "[route] %s: accepts \"%s\" names an unknown entity "
                        "type — ignored\n", d->id, acc);
      } else if (dt || da) {
        l->types |= dt;
        text |= da;
        prov_add(prov, sizeof prov, "declared", acc);
      }
    }
    if (text && !l->types) l->any = 1;
  }
  if (prov[0] && (l->types || l->any)) l->prov = strdup(prov);
}

static void build_labels(void) {
  const source_def **all = registry_all();
  int n = registry_count();
  if (n <= 0 || !all) return;
  rt_label *lab = calloc((size_t)n, sizeof *lab);
  if (!lab) return;
  for (int i = 0; i < n; i++) {
    lab[i].table_rank = -1;
    lab[i].want = -1;
    lab[i].pivot = all[i] && all[i]->id && source_kind_of(all[i]) == SC_KIND_PIVOT;
  }
  for (int t = 0; t < RT_NTABLE; t++) {
    int i = registry_index(RT_TABLE[t].id);
    if (i < 0 || i >= n || !lab[i].pivot) continue;     /* the test names it */
    if (lab[i].table_rank >= 0) continue;               /* first row wins */
    lab[i].table_rank = t;
    g_intable++;
  }
  for (int i = 0; i < n; i++) {
    if (!lab[i].pivot) continue;
    g_pivots++;
    label_one(all[i], &lab[i]);
    if (lab[i].types || lab[i].any) g_labelled++;
  }
  g_all = all;
  g_n = n;
  g_lab = lab;
}

static const rt_label *label_of(const char *id) {
  pthread_once(&g_once, build_labels);
  if (!g_lab || !id) return NULL;
  int i = registry_index(id);
  if (i < 0 || i >= g_n || !g_lab[i].pivot) return NULL;
  return &g_lab[i];
}

unsigned route_pivot_card(const char *id, const char **prov) {
  const rt_label *l = label_of(id);
  unsigned m = l ? route_card_bits(l->types, l->any) : 0;
  if (prov) *prov = m ? l->prov : NULL;
  return m;
}

unsigned route_pivot_types(const char *id, unsigned *primary, int *any) {
  const rt_label *l = label_of(id);
  if (primary) *primary = l ? l->primary : 0;
  if (any) *any = l ? l->any : 0;
  return l ? l->types : 0;
}

int route_labelled_count(int *n_table, int *n_pivots) {
  pthread_once(&g_once, build_labels);
  if (n_table) *n_table = g_intable;
  if (n_pivots) *n_pivots = g_pivots;
  return g_labelled;
}

int route_pivot_accepts(const char *id, const char *type, const char *value,
                        char *why, size_t why_cap) {
  if (why && why_cap) why[0] = 0;
  const rt_label *l = label_of(id);
  unsigned tb = route_type_bit(type);
  if (!l || !tb) return -1;
  /* hpengine's own gate, asked directly: it is what would run. NUMERIC only
   * says "has four digits", so passing it proves nothing and the labels
   * below still decide. */
  if (l->want > HP_ANY && value && *value) {
    if (!hp_want_matches((hp_want)l->want, value)) {
      if (why) snprintf(why, why_cap, "its record engine row only fires on a "
                        "%s-shaped value and would have skipped this one",
                        hp_want_label((hp_want)l->want));
      return 0;
    }
    if (l->want != HP_NUMERIC) return 1;
  }
  if (l->any) return 1;
  if (!l->types) return -1;
  unsigned ok = l->types;
  if (ok & (RT_DOMAIN | RT_URL)) ok |= RT_DOMAIN | RT_URL;
  if (ok & tb) return 1;
  if (why) {
    char takes[160] = "";
    size_t tl = 0;
    for (int b = 0; b < RT_COUNT && tl < sizeof takes - 1; b++)
      if (l->types & (1u << b)) {
        tl += (size_t)snprintf(takes + tl, sizeof takes - tl, "%s%s",
                               tl ? "/" : "", RT_NAMES[b]);
        if (tl >= sizeof takes) tl = sizeof takes - 1;
      }
    snprintf(why, why_cap, "it takes %s, not %s", takes, type);
  }
  return 0;
}

int route_pivots_for(const char *type, const char ***out, int *n_primary) {
  if (out) *out = NULL;
  if (n_primary) *n_primary = 0;
  pthread_once(&g_once, build_labels);
  unsigned tb = route_type_bit(type);
  if (!out || !tb || !g_lab) return 0;
  const char **ids = calloc((size_t)g_n + 1, sizeof *ids);
  if (!ids) return 0;
  int k = 0;
  /* primary, then accepted; within each, the table's order first, then the
   * hpengine rows in registry order. A platform-family MEMBER is never listed
   * (house rule 5): its family is the one service the menu offers for it. */
  for (int pass = 0; pass < 2; pass++) {
    for (int t = 0; t < RT_NTABLE; t++) {
      int ix = registry_index(RT_TABLE[t].id);
      if (ix < 0 || ix >= g_n || !g_lab[ix].pivot) continue;
      if (source_family_of(g_all[ix]->id)) continue;
      const rt_label *l = &g_lab[ix];
      if (l->table_rank != t || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      ids[k++] = g_all[ix]->id;
    }
    for (int i = 0; i < g_n; i++) {
      const rt_label *l = &g_lab[i];
      if (l->table_rank >= 0 || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      if (!l->pivot || source_family_of(g_all[i]->id)) continue;
      ids[k++] = g_all[i]->id;
    }
    if (pass == 0 && n_primary) *n_primary = k;
  }
  if (!k) { free(ids); return 0; }
  *out = ids;
  return k;
}

const char *route_pivot_sample(const char *id) {
  const rt_label *l = label_of(id);
  if (!l || l->table_rank < 0) return NULL;
  const char *smp = RT_TABLE[l->table_rank].sample;
  return smp && *smp ? smp : NULL;
}

const char *route_pivot_label(const char *id, char *buf, size_t cap) {
  if (!buf || !cap) return "";
  buf[0] = 0;
  const rt_label *l = label_of(id);
  if (!l) return buf;
  size_t n = 0;
  for (int pass = 0; pass < 2; pass++) {
    if (pass == 1 && (l->types & ~l->primary || l->any) && n < cap - 1) buf[n++] = '|';
    int first = 1;
    for (int b = 0; b < RT_COUNT; b++) {
      unsigned bit = 1u << b;
      if (!(l->types & bit) || (pass == 0) != ((l->primary & bit) != 0)) continue;
      int w = snprintf(buf + n, cap - n, "%s%s", first ? "" : ",", RT_NAMES[b]);
      if (w < 0 || (size_t)w >= cap - n) { buf[n] = 0; return buf; }
      n += (size_t)w; first = 0;
    }
    if (pass == 1 && l->any) {
      int w = snprintf(buf + n, cap - n, "%s*", first ? "" : ",");
      if (w > 0 && (size_t)w < cap - n) n += (size_t)w;
    }
  }
  buf[n < cap ? n : cap - 1] = 0;
  return buf;
}
