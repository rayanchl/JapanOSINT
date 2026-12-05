/* core/route_types.c — see route_types.h for why. */
#include "route_types.h"
#include "source_card.h"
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
  "vessel", "flight" };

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
static const struct { const char *id, *types; } RT_TABLE[] = {
  /* ip */
  { "IP_GEOLOCATION", "ip|domain" },
  { "IP_REPUTATION", "ip|domain" },
  { "ASN_LOOKUP", "ip" },
  { "REVERSE_DNS", "ip" },
  { "BGP_LOOKUP", "ip,asn" },
  { "THREAT_INTEL", "ip|domain" },
  { "SHODAN_SEARCH", "ip|domain" },
  { "TOR_EXIT_CHECK", "ip" },
  { "GREYNOISE_COMMUNITY", "ip" },
  { "THREAT_FEED_LOOKUP", "ip|domain,url,hash" },
  { "CENSYS_SEARCH", "ip|domain" },
  { "SHODAN_INTERNETDB", "ip" },
  { "STOPFORUMSPAM_IP", "ip" },
  { "IPAPI_GLOBAL", "ip" },
  { "IPQUERY_IP", "ip" },
  { "RDAP_IP", "ip" },
  { "IP_GUIDE", "ip" },
  { "BGP_PREFIX_SEARCH", "ip|subnet" },
  { "ABUSEIPDB_CHECK", "ip" },
  { "IPINFO_LOOKUP", "ip" },
  { "IPQUALITYSCORE_IP", "ip" },
  { "ONYPHE_SUMMARY", "ip" },
  { "BINARYEDGE_IP", "ip" },
  { "CRIMINALIP_IP", "ip" },
  { "BGPVIEW", "asn,ip" },
  { "RIPESTAT_GLOBAL", "asn,ip" },
  /* asn, prefix */
  { "RDAP_ASN", "asn" },
  { "RIPE_WHOIS_SEARCH", "asn" },
  { "BGP_RANKING_ASN", "asn" },
  { "IRR_EXPLORER_PREFIX", "subnet" },
  /* domain */
  { "DOMAIN_WHOIS", "domain" },
  { "DNS_RECORDS", "domain" },
  { "SUBDOMAIN_FINDER", "domain" },
  { "CERTIFICATE_TRANSPARENCY", "domain" },
  { "SSL_ANALYZER", "domain" },
  { "DOMAIN_AGE", "domain" },
  { "DOMAIN_HISTORY", "domain" },
  { "HISTORICAL_WHOIS", "domain" },
  { "TECH_STACK_DETECTION", "domain,url" },
  { "EMAIL_HARVESTER", "domain" },
  { "RDAP_LOOKUP", "domain" },
  { "DOH_RESOLVE", "domain" },
  { "CERTSPOTTER", "domain" },
  { "URLSCAN_SEARCH", "domain" },
  { "HACKERTARGET", "domain" },
  { "CIRCL_PDNS", "domain" },
  { "SUBDOMAIN_CENTER", "domain" },
  { "DNSTWISTER_TYPOSQUAT", "domain" },
  { "COMMONCRAWL_CDX", "domain" },
  { "ARCHIVE_IT_TIMEMAP", "domain" },
  { "DOH_ADGUARD", "domain" },
  { "HOST_IO_FULL", "domain" },
  { "FULLHUNT_DOMAIN", "domain" },
  { "HUNTER_IO", "domain" },
  { "PULSEDIVE_INDICATOR", "|domain,ip,url" },
  { "VIRUSTOTAL_LOOKUP", "hash|domain,ip" },
  /* url */
  { "URL_ANALYZER", "url" },
  { "WAYBACK_MACHINE", "url" },
  { "PDF_ANALYZER", "url" },
  { "DOCUMENT_ANALYZER", "url" },
  { "EXIF_EXTRACTOR", "url" },
  /* email */
  { "SOCIAL_EMAIL", "email" },
  { "BREACH_INDEX_EMAIL", "email" },
  { "EMAILREP_LOOKUP", "email" },
  { "GITHUB_COMMITS_BY_EMAIL", "email" },
  { "GRAVATAR_GLOBAL", "email" },
  { "DEHASHED_SEARCH", "email|*" },
  { "PASSWORD_CHECKER", "|email" },
  { "DARK_WEB_MONITOR", "|email,*" },
  { "PASTE_SITE_SEARCH", "|email,*" },
  { "DATA_EXTRACTOR", "|email,*" },
  /* phone */
  { "PHONE_LOOKUP", "phone" },
  { "CARRIER_LOOKUP", "phone" },
  { "PHONE_REPUTATION", "phone" },
  { "NUMVERIFY_PHONE", "phone" },
  { "BREACH_INDEX_PHONE", "phone" },
  /* hash */
  { "HASH_LOOKUP", "hash" },
  { "MALWARE_ANALYSIS", "hash|url,domain,ip" },
  { "IOC_LOOKUP", "hash|ip,domain,url" },
  { "HYBRIDANALYSIS_HASH", "hash" },
  /* cve */
  { "cve-program-record-api", "cve" },
  { "NVD_CVE", "cve|*" },
  { "EPSS_SCORES", "cve" },
  { "REDHAT_CVE", "cve" },
  /* mac */
  { "MAC_VENDOR_LOOKUP", "mac" },
  { "WIFI_LOOKUP", "mac" },
  /* coordinates, address */
  { "REVERSE_GEOCODING", "coordinates|address" },
  { "BIGDATACLOUD_REVERSE", "coordinates" },
  { "MARINE_REGIONS_BY_COORD", "coordinates" },
  { "WEATHER_SERVICE", "address|coordinates" },
  { "EARTHQUAKE_MONITOR", "|coordinates,address" },
  { "GEOCODING", "address|coordinates" },
  { "ADDRESS_RESOLVER", "address|coordinates" },
  { "NOMINATIM_GLOBAL", "address" },
  { "PHOTON_GEOCODE", "address" },
  /* crypto */
  { "CRYPTO_TRACKER", "crypto" },
  { "ETHERSCAN_BALANCE", "crypto" },
  { "DEFI_TRACKER", "crypto" },
  { "EXCHANGE_FLOW", "crypto" },
  { "WHALE_ALERT", "crypto" },
  /* person */
  { "PERSON_SEARCH", "person" },
  { "SANCTIONS_CHECK", "person,company|*" },
  { "PEP_CHECK", "person|company" },
  { "WATCHLIST_CHECK_NEW", "person,company|*" },
  { "OPENSANCTIONS", "person,company|*" },
  { "COURT_RECORDS", "|person,company,*" },
  { "LEGAL_SEARCH", "|person,company,*" },
  { "CRIMINAL_RECORDS", "|person" },
  { "ACADEMIC_SEARCH", "|person,*" },
  { "FBI_WANTED", "|person" },
  /* company */
  { "COMPANY_SEARCH", "company|person" },
  { "COMPANY_LOOKUP", "company" },
  { "LEI_SEARCH", "company" },
  { "GBIZINFO", "company" },
  { "OPENCORPORATES", "company" },
  { "GLEIF_LEI", "company" },
  { "SEC_EDGAR_SEARCH", "|company,person" },
  { "VAT_VALIDATOR", "|company" },
  { "TRADEMARK_SEARCH", "|company,*" },
  { "BANKRUPTCY_SEARCH", "|company,person" },
  { "UFOCATCH", "|company" },
  { "INVOICE_REGISTRY", "|company" },
  { "CONSTRUCTION_LICENSE", "|company" },
  { "FSA_FINBIZ_REGISTRY", "|company" },
  { "NPO_PORTAL", "|company" },
  /* username */
  { "SOCIAL_USERNAME", "username|person" },
  { "WHATSMYNAME", "username" },
  { "GITHUB_USER", "username" },
  { "GITLAB_USER", "username" },
  { "KEYBASE", "username" },
  { "HN_USER", "username" },
  { "BREACH_INDEX_USERNAME", "username" },
  { "GITHUB_GISTS", "username" },
  { "MASTODON_SEARCH", "|username" },
  { "BLUESKY_ACTOR_SEARCH", "|username" },
  { "GITHUB_CODE_SEARCH", "|username,*" },
  { "CREDENTIAL_LEAK_SEARCH", "|username,*" },
  /* vessel, aircraft */
  { "VESSEL_TRACKER", "vessel" },
  { "FLIGHT_TRACKER", "flight" },
  { "ADSBDB_AIRCRAFT", "flight" },
  /* free text: labelled so they are never refused, listed for no type */
  { "NEWS_AGGREGATOR", "|person,company,*" },
  { "NEWS_ARCHIVE", "|*" },
  { "JP_CORPUS_LOOKUP", "|*" },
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
    if (h && lab[i].table_rank < 0) {
      lab[i].want = (int)h->want;
      unsigned wb = want_bits((int)h->want);
      lab[i].types |= wb;
      lab[i].primary |= wb;
      /* "want:asn,param:autnum,token:qh" — core/source_card.c's own record
       * of what the row declared. */
      const char *p = c[i].entity_provenance;
      while (p && *p) {
        const char *e = strchr(p, ',');
        size_t il = e ? (size_t)(e - p) : strlen(p);
        if (il > 6 && !strncmp(p, "param:", 6)) {
          char key[48];
          snprintf(key, sizeof key, "%.*s", (int)(il - 6), p + 6);
          /* `address=` on an ETH/BTC row is a wallet, not a street */
          if (!strcmp(key, "address") && (wb & RT_CRYPTO)) key[0] = 0;
          for (size_t k = 0; key[0] && k < sizeof RT_PARAMS / sizeof *RT_PARAMS; k++)
            if (!strcmp(RT_PARAMS[k].name, key)) { lab[i].types |= RT_PARAMS[k].bits; break; }
        } else if (il == 8 && !strncmp(p, "token:qh", 8)) lab[i].types |= RT_DOMAIN;
        else if (il == 8 && !strncmp(p, "token:qu", 8)) lab[i].types |= RT_EMAIL;
        p = e ? e + 1 : NULL;
      }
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
   * hpengine rows in registry order */
  for (int pass = 0; pass < 2; pass++) {
    for (int t = 0; t < RT_NTABLE; t++) {
      const source_card *sc = source_card_get(RT_TABLE[t].id);
      if (!sc || sc->kind != SC_KIND_PIVOT) continue;
      const rt_label *l = &g_lab[sc - g_cards];
      if (l->table_rank != t || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      ids[k++] = sc->def->id;
    }
    for (int i = 0; i < g_n; i++) {
      const rt_label *l = &g_lab[i];
      if (l->table_rank >= 0 || !(l->types & tb)) continue;
      if ((pass == 0) != ((l->primary & tb) != 0)) continue;
      ids[k++] = g_cards[i].def->id;
    }
    if (pass == 0 && n_primary) *n_primary = k;
  }
  if (!k) { free(ids); return 0; }
  *out = ids;
  return k;
}
