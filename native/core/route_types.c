/* core/route_types.c — see route_types.h for why. */
#include "route_types.h"
#include "source_card.h"
#include "source_family.h"
#include "../source.h"
#include "../lib/hpengine.h"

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
  { "EARTHQUAKE_MONITOR", "|coordinates,address", NULL },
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

/* The parameter name an hpengine row binds its entity token to, at the grain
 * the analysis schema speaks (core/source_card.c reads the same names into
 * its coarser nine). Names it knows that have no schema type (doi, isbn, …)
 * are simply absent: such a row stays unlabelled HERE. */
static const struct { const char *name; unsigned bits; } RT_PARAMS[] = {
  { "domain", RT_DOMAIN }, { "domainname", RT_DOMAIN }, { "hostname", RT_DOMAIN },
  { "host", RT_DOMAIN }, { "fqdn", RT_DOMAIN }, { "website", RT_DOMAIN },
  { "site", RT_DOMAIN }, { "url", RT_URL },
  { "ip", RT_IP }, { "ipaddress", RT_IP }, { "ipaddr", RT_IP },
  { "asn", RT_ASN }, { "autnum", RT_ASN }, { "prefix", RT_SUBNET },
  { "resource", RT_IP | RT_ASN | RT_SUBNET },   /* RIPEstat */
  { "email", RT_EMAIL }, { "mail", RT_EMAIL }, { "emailaddress", RT_EMAIL },
  { "phone", RT_PHONE }, { "phonenumber", RT_PHONE }, { "msisdn", RT_PHONE },
  { "tel", RT_PHONE }, { "telephone", RT_PHONE }, { "mobile", RT_PHONE },
  { "imo", RT_VESSEL }, { "mmsi", RT_VESSEL }, { "vessel", RT_VESSEL },
  { "vesselname", RT_VESSEL }, { "ship", RT_VESSEL }, { "shipname", RT_VESSEL },
  { "icao24", RT_FLIGHT }, { "icao", RT_FLIGHT }, { "tail", RT_FLIGHT },
  { "tailnumber", RT_FLIGHT }, { "aircraft", RT_FLIGHT },
  { "lei", RT_COMPANY }, { "cik", RT_COMPANY }, { "siren", RT_COMPANY },
  { "siret", RT_COMPANY }, { "company", RT_COMPANY }, { "companyname", RT_COMPANY },
  { "companynumber", RT_COMPANY }, { "corporate", RT_COMPANY },
  { "corporatenumber", RT_COMPANY }, { "firm", RT_COMPANY }, { "ticker", RT_COMPANY },
  { "orgnr", RT_COMPANY }, { "organisation", RT_COMPANY },
  { "organization", RT_COMPANY }, { "cnpj", RT_COMPANY }, { "krs", RT_COMPANY },
  { "regon", RT_COMPANY }, { "vat", RT_COMPANY }, { "vatnumber", RT_COMPANY },
  { "ogrn", RT_COMPANY }, { "houjinbangou", RT_COMPANY },
  { "businessname", RT_COMPANY },
  { "person", RT_PERSON }, { "personname", RT_PERSON }, { "surname", RT_PERSON },
  { "lastname", RT_PERSON }, { "familyname", RT_PERSON }, { "firstname", RT_PERSON },
  { "givenname", RT_PERSON }, { "fullname", RT_PERSON }, { "author", RT_PERSON },
  { "officer", RT_PERSON }, { "officername", RT_PERSON }, { "director", RT_PERSON },
  { "politician", RT_PERSON }, { "candidate", RT_PERSON },
  { "lat", RT_COORDINATES }, { "latitude", RT_COORDINATES },
  { "lon", RT_COORDINATES }, { "lng", RT_COORDINATES },
  { "longitude", RT_COORDINATES },
  { "place", RT_ADDRESS }, { "placename", RT_ADDRESS }, { "city", RT_ADDRESS },
  { "address", RT_ADDRESS }, { "location", RT_ADDRESS }, { "geocode", RT_ADDRESS },
  { "postcode", RT_ADDRESS }, { "postalcode", RT_ADDRESS }, { "zip", RT_ADDRESS },
  { "zipcode", RT_ADDRESS }, { "municipality", RT_ADDRESS },
  { "prefecture", RT_ADDRESS },
  /* 2026-12-06: the new vocabulary (route_types.h) */
  { "doi", RT_DOCUMENT }, { "isbn", RT_DOCUMENT }, { "issn", RT_DOCUMENT },
  { "arxiv", RT_DOCUMENT }, { "arxivid", RT_DOCUMENT }, { "pmid", RT_DOCUMENT },
  { "isin", RT_SECURITY }, { "cusip", RT_SECURITY },
  { "package", RT_PACKAGE }, { "packagename", RT_PACKAGE }, { "pkg", RT_PACKAGE },
  { "crate", RT_PACKAGE }, { "module", RT_PACKAGE }, { "gem", RT_PACKAGE },
  { "vin", RT_VEHICLE }, { "make", RT_VEHICLE },
  { "countrycode", RT_COUNTRY }, { "country_code", RT_COUNTRY },
  { "probe_cc", RT_COUNTRY }, { "iso2", RT_COUNTRY }, { "iso3", RT_COUNTRY },
  { "cuit", RT_TAX_ID }, { "cui", RT_TAX_ID }, { "nip", RT_TAX_ID },
  { "oib", RT_TAX_ID }, { "ico", RT_TAX_ID }, { "ruc", RT_TAX_ID },
  { "rut", RT_TAX_ID }, { "inn", RT_TAX_ID }, { "abn", RT_TAX_ID },
  { "taxid", RT_TAX_ID }, { "tin", RT_TAX_ID }, { "ein", RT_TAX_ID },
  /* 2026-12-12: read off the names the router-unlabelled rows bind, each
   * kept only where the name alone says what the value is (as above). A
   * party, payee, beneficiary or sanctioned/excluded name is a person OR a
   * company: both, never a guess between them. */
  { "contributorname", RT_PERSON }, { "candidatename", RT_PERSON },
  { "lobbyistname", RT_PERSON }, { "namelast", RT_PERSON },
  { "namelasticontains", RT_PERSON }, { "personnamelasticontains", RT_PERSON },
  { "politicianlabelcn", RT_PERSON },
  { "companynameincludes", RT_COMPANY }, { "legalbusinessname", RT_COMPANY },
  { "contributoremployer", RT_COMPANY }, { "denominationunitelegale", RT_COMPANY },
  { "clientname", RT_COMPANY },
  { "registrantname", RT_PERSON | RT_COMPANY }, { "payeename", RT_PERSON | RT_COMPANY },
  { "exclusionname", RT_PERSON | RT_COMPANY }, { "nomesancionado", RT_PERSON | RT_COMPANY },
  { "beneficiario", RT_PERSON | RT_COMPANY }, { "partyname", RT_PERSON | RT_COMPANY },
  { "party", RT_PERSON | RT_COMPANY }, { "parties", RT_PERSON | RT_COMPANY },
  { "pdefendant", RT_PERSON | RT_COMPANY },
  { "gstin", RT_TAX_ID }, { "nroruc", RT_TAX_ID }, { "prif", RT_TAX_ID },
  { "cnpjcontratada", RT_TAX_ID }, { "payeredrpou", RT_TAX_ID }, { "edrpou", RT_TAX_ID },
  { "slegalpersonidnumber", RT_TAX_ID }, { "supplierbiin", RT_TAX_ID },
  { "cveid", RT_CVE }, { "cve", RT_CVE },
  { "flightiata", RT_FLIGHT }, { "username", RT_USERNAME },
  { "originasn", RT_ASN }, { "idlist", RT_DOCUMENT },
  /* not the bare `date`: a row binding it is asked the day, not a date to
   * look up (PL_VAT_BY_REGON bound its REGON to it until 2026-12-12) */
  { "datestart", RT_DATE }, { "dateend", RT_DATE },
  { "registrationdatestart", RT_DATE }, { "registrationdateend", RT_DATE },
  { "startperiod", RT_DATE },
  { "postnr", RT_ADDRESS }, { "postcodenumeriek", RT_ADDRESS },
  { "propertyaddresspostcode", RT_ADDRESS },
  /* the source's OWN record id: never offered by type, refused for a shape */
  { "station", RT_IDENTIFIER }, { "sta", RT_IDENTIFIER }, { "corpcode", RT_IDENTIFIER },
  { "companyid", RT_IDENTIFIER }, { "licenceid", RT_IDENTIFIER },
  { "geonameid", RT_IDENTIFIER }, { "logindex", RT_IDENTIFIER },
  { "disposerid", RT_IDENTIFIER }, { "canonicalid", RT_IDENTIFIER },
  { "referentiecoderdw", RT_IDENTIFIER }, { "volgnummer", RT_IDENTIFIER },
};

typedef struct {
  unsigned types, primary;
  int any;                 /* free-text: accepts whatever it is given */
  int table_rank;          /* row in RT_TABLE, -1 = not in it */
  int want;                /* hp_want of its hpengine row, -1 = none */
} rt_label;

static rt_label *g_lab;             /* parallel to source_cards_all() */
static const source_card *g_cards;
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

static void build_labels(void) {
  const source_card *c = NULL;
  int n = source_cards_all(&c);
  if (n <= 0 || !c) return;
  rt_label *lab = calloc((size_t)n, sizeof *lab);
  if (!lab) return;
  for (int i = 0; i < n; i++) { lab[i].table_rank = -1; lab[i].want = -1; }
  for (int t = 0; t < RT_NTABLE; t++) {
    const source_card *sc = source_card_get(RT_TABLE[t].id);
    if (!sc || sc->kind != SC_KIND_PIVOT) continue;     /* the test names it */
    rt_label *l = &lab[sc - c];
    if (l->table_rank >= 0) continue;                   /* first row wins */
    l->types = parse_types(RT_TABLE[t].types, &l->primary, &l->any);
    l->table_rank = t;
    g_intable++;
  }
  for (int i = 0; i < n; i++) {
    if (c[i].kind != SC_KIND_PIVOT) continue;
    g_pivots++;
    const hp_source *h = c[i].def ? hp_spec_get(c[i].def->id) : NULL;
    /* hpengine's gate is what would run, whoever labelled the row: a table
     * row on an hpengine pivot is still asked through it (accepts) */
    if (h && lab[i].table_rank >= 0) lab[i].want = (int)h->want;
    if (h && lab[i].table_rank < 0) {
      lab[i].want = (int)h->want;
      unsigned wb = want_bits((int)h->want);
      lab[i].types |= wb;
      lab[i].primary |= wb;
      /* Every name the row binds an entity token to (core/source_card.c
       * bound_params). Read from there and not from the card's provenance,
       * which records only the names the card's own coarser table knows:
       * until 2026-12-12 that left RT_PARAMS' package, vin, cuit, isin, …
       * entries unreachable. */
      const char *p = c[i].bound_params;
      while (p && *p) {
        const char *e = strchr(p, ',');
        size_t il = e ? (size_t)(e - p) : strlen(p);
        char key[48];
        snprintf(key, sizeof key, "%.*s", (int)il, p);
        /* `address=` on an ETH/BTC row is a wallet, not a street */
        if (!strcmp(key, "address") && (wb & RT_CRYPTO)) key[0] = 0;
        for (size_t k = 0; key[0] && k < sizeof RT_PARAMS / sizeof *RT_PARAMS; k++)
          if (!strcmp(RT_PARAMS[k].name, key)) { lab[i].types |= RT_PARAMS[k].bits; break; }
        p = e ? e + 1 : NULL;
      }
      /* "token:qh" / "token:qu" — the card's record of the token's shape. */
      const char *pv = c[i].entity_provenance;
      if (pv && strstr(pv, "token:qh")) lab[i].types |= RT_DOMAIN;
      if (pv && strstr(pv, "token:qu")) lab[i].types |= RT_EMAIL;
      /* The card's TEXT: the row binds its token to a search word (`q`,
       * `query`, `keyword`, …; core/source_card.c ET_PARAMS) — it searches
       * for whatever it is given. That is this table's `*`, written by hand
       * on the same kind of row in route_labels.def: never refused by type,
       * offered for no type. Only for a row with no type otherwise: a DNS
       * lookup gated on a domain that also binds `name=` is a domain pivot,
       * not a free-text one. */
      if ((c[i].entity_types & SC_ET_TEXT) && !lab[i].types) lab[i].any = 1;
    }
    /* A pivot this table still cannot type, read through its card: what the
     * source declares (source_def.accepts, core/source_accepts.c with its
     * evidence) and the parameter names the card's own table knows. Accepted
     * types only, like a parameter name above: they refuse a wrong type, they
     * offer the row for none. SC_ET_DOMAIN_IP does not say which of the two,
     * so it accepts both. Until 2026-12-12 the 211 hand-written pivots that
     * declare a type were unlabelled here. */
    if (lab[i].table_rank < 0 && !lab[i].types && !lab[i].any) {
      static const struct { unsigned et, rt; } CARD_RT[] = {
        { SC_ET_PERSON, RT_PERSON }, { SC_ET_COMPANY, RT_COMPANY },
        { SC_ET_DOMAIN_IP, RT_DOMAIN | RT_IP }, { SC_ET_EMAIL, RT_EMAIL },
        { SC_ET_PHONE, RT_PHONE }, { SC_ET_VESSEL, RT_VESSEL },
        { SC_ET_AIRCRAFT, RT_FLIGHT }, { SC_ET_PLACE, RT_ADDRESS },
        { SC_ET_DOCUMENT, RT_DOCUMENT },
      };
      for (size_t k = 0; k < sizeof CARD_RT / sizeof *CARD_RT; k++)
        if (c[i].entity_types & CARD_RT[k].et) lab[i].types |= CARD_RT[k].rt;
      if ((c[i].entity_types & SC_ET_TEXT) && !lab[i].types) lab[i].any = 1;
    }
    if (lab[i].types || lab[i].any) g_labelled++;
  }
  g_cards = c;
  g_n = n;
  g_lab = lab;
}

static const rt_label *label_of(const char *id) {
  pthread_once(&g_once, build_labels);
  if (!g_lab || !id) return NULL;
  const source_card *sc = source_card_get(id);
  if (!sc || sc->kind != SC_KIND_PIVOT) return NULL;
  return &g_lab[sc - g_cards];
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
      const source_card *sc = source_card_get(RT_TABLE[t].id);
      if (!sc || sc->kind != SC_KIND_PIVOT) continue;
      if (source_family_of(sc->def->id)) continue;
      const rt_label *l = &g_lab[sc - g_cards];
      if (l->table_rank != t || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      ids[k++] = sc->def->id;
    }
    for (int i = 0; i < g_n; i++) {
      const rt_label *l = &g_lab[i];
      if (l->table_rank >= 0 || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      if (source_family_of(g_cards[i].def->id)) continue;
      ids[k++] = g_cards[i].def->id;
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
