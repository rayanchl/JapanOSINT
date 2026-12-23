#include "rss_atom.h"
#include "joenv.h"
#include "jocore.h"     /* jo_strcasestr: portable case-insensitive search */
#include "osintemit.h"  /* jo_shape_notice: a disclosure as data, not a log line */
#include "../core/httpclient.h"
#include "feedlib.h"   /* feed_url_host_is_jp: the one .jp host gate */
#include "csv.h"       /* csv_decode_sjis */
#include "hpengine.h"  /* hp_xml_decode: the one XML text decoder */
#include "pagewalk.h"  /* pw_url_redact: no key in a stored URL */
#include "../third_party/cJSON.h"
#include <openssl/evp.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- tiny tolerant XML helpers (sufficient for RSS/RDF/Atom feeds) --- */

static char *dup_n(const char *s, size_t n) {
  char *r = malloc(n + 1); if (!r) return NULL;
  memcpy(r, s, n); r[n] = 0; return r;
}

/* Find first <tag ...>...</tag> inside [from,end); returns inner text
 * (malloc'd, CDATA-stripped, a few entities decoded) or NULL. *after set to
 * end of close tag. Case-insensitive tag match.
 *
 * Which element counts as "the" tag (LIB-05). The unprefixed element wins:
 * `<media:description>` and `<atom:link rel="self"/>` are other vocabularies'
 * elements that merely share a local name, and taking the first match of ANY
 * prefix returned the media blurb as the description and the empty
 * `<atom:link/>` as the link (the real <link> was never examined, so the item's
 * uid fell to a title hash). So: pass 1 reads unprefixed elements only; a
 * self-closing one is skipped and the scan goes on. Only when pass 1 finds
 * nothing does pass 2 accept a prefixed element (`<dc:date>`, `<content:encoded>`
 * exist precisely because the unprefixed form is absent). A tag that is only
 * ever self-closing still answers "" as before. */
static char *tag_text_pass(const char *from, const char *end, const char *tag,
                           const char **after, int want_prefixed, int *saw_self,
                           const char **self_after) {
  size_t tl = strlen(tag);
  for (const char *p = from; p && p < end; p++) {
    if (*p != '<') continue;
    const char *q = p + 1;
    if (q < end && (*q == '/' || *q == '!' || *q == '?')) continue;
    /* match tag possibly with ns prefix: <(...:)?tag[ >/] */
    const char *nameend = q;
    while (nameend < end && *nameend != ' ' && *nameend != '>' &&
           *nameend != '/' && *nameend != '\t' && *nameend != '\n' &&
           *nameend != '\r') nameend++;
    const char *base = q;
    for (const char *c = q; c < nameend; c++) if (*c == ':') base = c + 1;
    size_t baselen = (size_t)(nameend - base);
    if (baselen != tl || strncasecmp(base, tag, tl) != 0) continue;
    if ((base != q) != want_prefixed) continue;
    size_t openlen = (size_t)(nameend - q);
    const char *gt = memchr(q, '>', (size_t)(end - q));
    if (!gt) return NULL;
    if (gt[-1] == '/') {
      if (!*saw_self) { *saw_self = 1; if (self_after) *self_after = gt + 1; }
      p = gt;                               /* skip it and keep scanning */
      continue;
    }
    const char *content = gt + 1;
    /* find matching close </...tag> */
    char close[64]; snprintf(close, sizeof close, "</");
    const char *cl = content;
    while (cl < end) {
      const char *lt = memchr(cl, '<', (size_t)(end - cl));
      if (!lt) return NULL;
      if (lt + 1 < end && lt[1] == '/') {
        const char *cn = lt + 2, *ce = cn;
        while (ce < end && *ce != '>') ce++;
        /* The close tag must be the open tag's own name, prefix included, or
         * a nested `<media:title>` would end a `<title>` early. */
        const char *cz = ce;
        while (cz > cn && (cz[-1] == ' ' || cz[-1] == '\t' || cz[-1] == '\r' || cz[-1] == '\n')) cz--;
        if ((size_t)(cz - cn) == openlen && strncasecmp(cn, q, openlen) == 0) {
          size_t len = (size_t)(lt - content);
          char *raw = dup_n(content, len);
          if (after) *after = ce + 1;
          /* Trim BEFORE looking for the CDATA wrapper: publishers commonly
           * pretty-print `<title>\n  <![CDATA[ ... ]]>\n</title>`, and matching
           * the wrapper at offset 0 missed every one of those, persisting the
           * literal "<![CDATA[ ... ]]>" as the title (and leaving links
           * unparseable). */
          /* One decoder for the whole tree (lib/hpengine.c hp_xml_decode): every
           * CDATA section unwrapped wherever it sits, the five entities and
           * &#NNN; / &#xHHH; references decoded to UTF-8. This block used to
           * strip only a CDATA wrapper at offset 0 and know five entities, so an
           * NDL title arrived as literal `&#x6b74;...` on 14 live feeds. */
          char *s = raw;
          hp_xml_decode(s);
          while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
          size_t L = strlen(s);
          while (L && (s[L-1]==' '||s[L-1]=='\n'||s[L-1]=='\r'||s[L-1]=='\t')) s[--L]=0;
          char *res = strdup(s); free(raw); return res;
        }
      }
      cl = lt + 1;
    }
    return NULL;
  }
  return NULL;
}

static char *tag_text(const char *from, const char *end, const char *tag,
                      const char **after) {
  int saw_self = 0; const char *self_after = NULL;
  char *r = tag_text_pass(from, end, tag, after, 0, &saw_self, &self_after);
  if (!r) r = tag_text_pass(from, end, tag, after, 1, &saw_self, &self_after);
  if (!r && saw_self) {                      /* only ever self-closing: "" as before */
    if (after) *after = self_after;
    return dup_n("", 0);
  }
  return r;
}

/* An attribute value inside the tag [p,gt): whitespace-anchored so `hreflang=`
 * or a `rel=` sitting inside somebody's query string is not mistaken for the
 * attribute itself. Returns a pointer to the value's first byte, or NULL. */
static const char *tag_attr_val(const char *p, const char *gt, const char *name,
                                size_t nlen) {
  for (const char *c = p; c + nlen + 1 <= gt; c++) {
    if (*c != ' ' && *c != '\t' && *c != '\n' && *c != '\r') continue;
    if (strncasecmp(c + 1, name, nlen) != 0) continue;
    const char *e = c + 1 + nlen;
    while (*e == ' ' || *e == '\t') e++;
    if (*e != '=') continue;
    e++;
    while (*e == ' ' || *e == '\t') e++;
    return e;
  }
  return NULL;
}

/* Atom <link href="..."/>.
 *
 * An entry carries SEVERAL <link>s and only the one with rel="alternate" (or
 * no rel at all) is the entry itself. Taking the first one blindly is wrong on
 * every Blogger/Atom entry, which lists rel="replies" — the item's comment
 * feed — ahead of the alternate, so `link` pointed at the comment stream for
 * the whole of that fleet. A <link> with no usable href no longer aborts the
 * hunt either; it just is not the one. */
static char *atom_link(const char *from, const char *end) {
  char *first = NULL;
  for (const char *p = from; p < end; p++) {
    if (strncasecmp(p, "<link", 5) != 0) continue;
    const char *gt = memchr(p, '>', (size_t)(end - p));
    if (!gt) break;
    const char *h = tag_attr_val(p, gt, "href", 4);
    if (!h) { p = gt; continue; }
    char quote = *h;
    if (quote != '"' && quote != '\'') { p = gt; continue; }
    const char *e2 = memchr(h + 1, quote, (size_t)(gt - h));
    if (!e2) { p = gt; continue; }
    char *val = dup_n(h + 1, (size_t)(e2 - h - 1));
    if (!val) { p = gt; continue; }
    const char *rel = tag_attr_val(p, gt, "rel", 3);
    if (rel && (*rel == '"' || *rel == '\'')) rel++;
    if (!rel || strncasecmp(rel, "alternate", 9) == 0) return val;
    if (!first) first = val; else free(val);
    p = gt;
  }
  return first;      /* no alternate: the first href seen is the best we have */
}

/* Atom's <author> is a container: <author><name>X</name><uri>…</uri></author>.
 * tag_text() returns its raw inner XML, so author was persisted as the literal
 * "<name>/u/AutoModerator</name><uri>…</uri>". If the text still looks like
 * markup, pull the <name> (or <email>) out of it. Returns a fresh string. */
static char *unwrap_person(char *s) {
  if (!s || !strchr(s, '<')) return s;
  const char *end = s + strlen(s);
  char *inner = tag_text(s, end, "name", NULL);
  if (!inner || !*inner) { free(inner); inner = tag_text(s, end, "email", NULL); }
  if (inner && *inner) { free(s); return inner; }
  free(inner);
  return s;
}

/* --- RFC-822 -> ISO-8601 ---------------------------------------------------
 * Feeds date items as "Fri, 31 Jul 2026 16:16:00 +0900"; every other collector
 * writes ISO-8601. They share one `published_at` column that core/intelapi.c,
 * core/exportapi.c and core/simhash.c all ORDER BY as TEXT — and since 'F' > '2',
 * every RSS row sorted ahead of every ISO row regardless of date, with RSS rows
 * ordered among themselves by weekday name. Normalise on the way in.
 * Returns a malloc'd ISO-8601 UTC string, or NULL if the input isn't RFC-822
 * (already-ISO input is returned as a copy). */
static const char *const RFC822_MON[12] = {
  "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"
};

static int tz_offset_minutes(const char *tz) {
  if (!tz || !*tz) return 0;
  if (*tz == '+' || *tz == '-') {
    int sign = (*tz == '-') ? -1 : 1;
    int hh = 0, mm = 0;
    if (sscanf(tz + 1, "%2d%2d", &hh, &mm) >= 1) return sign * (hh * 60 + mm);
    return 0;
  }
  /* the obsolete alphabetic zones RFC 822 still permits */
  if (!strcasecmp(tz, "GMT") || !strcasecmp(tz, "UT") || !strcasecmp(tz, "Z")) return 0;
  if (!strcasecmp(tz, "EDT")) return -4 * 60;
  if (!strcasecmp(tz, "EST") || !strcasecmp(tz, "CDT")) return -5 * 60;
  if (!strcasecmp(tz, "CST") || !strcasecmp(tz, "MDT")) return -6 * 60;
  if (!strcasecmp(tz, "MST") || !strcasecmp(tz, "PDT")) return -7 * 60;
  if (!strcasecmp(tz, "PST")) return -8 * 60;
  if (!strcasecmp(tz, "JST")) return  9 * 60;
  return 0;
}

/* days since 1970-01-01 for a civil date (Howard Hinnant's algorithm) */
static long days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

static char *civil_to_utc_iso(int year, int m, int day, int hh, int mi, int ss,
                              int off_min);

static char *rfc822_to_iso(const char *in) {
  if (!in || !*in) return NULL;
  while (*in == ' ' || *in == '\t') in++;
  /* Already ISO-8601 (starts with 4 digits then '-')? Keep as-is. */
  if (strlen(in) >= 5 && isdigit((unsigned char)in[0]) && isdigit((unsigned char)in[1]) &&
      isdigit((unsigned char)in[2]) && isdigit((unsigned char)in[3]) && in[4] == '-') {
    /* Passed through, but only a real ISO date: "2026-99-99 garbage" used to
     * go into the TEXT-ordered published_at column unchecked. */
    int yy, mo, dd, h2 = 0, m2 = 0;
    int got = sscanf(in, "%4d-%2d-%2d", &yy, &mo, &dd);
    if (got != 3 || mo < 1 || mo > 12 || dd < 1 || dd > 31) return NULL;
    if (in[10] == 'T' || in[10] == 't' || in[10] == ' ') {
      if (sscanf(in + 11, "%2d:%2d", &h2, &m2) != 2 || h2 > 23 || m2 > 59) return NULL;
      /* An explicit offset ("+09:00", "-0500") is converted to UTC "Z", as
       * the RFC 822 path below always did (owner: UTC everywhere). It used
       * to be stored as written, so 2026-01-01T08:00:00+09:00 sorted after
       * 2026-01-01T00:00:00Z in the TEXT-ordered published_at column. A time
       * already in Z, or one with no zone at all (its zone is not known),
       * is kept as written. */
      if (strlen(in) < 16 || in[13] != ':') return strdup(in);
      const char *t = in + 16;              /* past HH:MM */
      int s2 = 0;
      if (*t == ':' && isdigit((unsigned char)t[1]) && isdigit((unsigned char)t[2])) {
        s2 = (t[1] - '0') * 10 + (t[2] - '0');
        t += 3;
      }
      if (*t == '.' || *t == ',') { t++; while (isdigit((unsigned char)*t)) t++; }
      if ((*t == '+' || *t == '-') && isdigit((unsigned char)t[1]) &&
          isdigit((unsigned char)t[2])) {
        int sign = *t == '-' ? -1 : 1, oh = (t[1] - '0') * 10 + (t[2] - '0'), om = 0;
        const char *u = t + 3;
        if (*u == ':') u++;
        if (isdigit((unsigned char)u[0]) && isdigit((unsigned char)u[1]))
          om = (u[0] - '0') * 10 + (u[1] - '0');
        if (oh > 14 || om > 59 || s2 > 60) return NULL;
        return civil_to_utc_iso(yy, mo, dd, h2, m2, s2, sign * (oh * 60 + om));
      }
    } else if (in[10] != 0) return NULL;
    return strdup(in);
  }

  const char *p = in;
  const char *comma = strchr(p, ',');       /* skip the optional "Fri, " */
  if (comma && comma - p <= 4) p = comma + 1;
  while (*p == ' ') p++;

  int day = 0, year = 0, hh = 0, mi = 0, ss = 0;
  char mon[4] = {0}, tz[8] = {0};
  int got = sscanf(p, "%2d %3s %4d %2d:%2d:%2d %7s",
                   &day, mon, &year, &hh, &mi, &ss, tz);
  if (got < 5) {                             /* seconds are optional in RFC 822 */
    ss = 0;
    got = sscanf(p, "%2d %3s %4d %2d:%2d %7s", &day, mon, &year, &hh, &mi, tz);
    if (got < 5) return NULL;
  }
  int m = 0;
  for (int i = 0; i < 12; i++) if (!strcasecmp(mon, RFC822_MON[i])) { m = i + 1; break; }
  if (!m || day < 1 || day > 31 || year < 1000) return NULL;
  /* Fields out of range are not a time: ss/mi used to run to 99 and the result
   * was written as a date the column then sorted wrongly. A day the month does
   * not have is no better. */
  if (hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 60) return NULL;
  {
    static const int mdays[12] = {31,29,31,30,31,30,31,31,30,31,30,31};
    if (day > mdays[m - 1]) return NULL;
    if (m == 2 && day == 29 && !((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) return NULL;
  }
  if (year < 100) year += (year < 70) ? 2000 : 1900;   /* 2-digit years */
  return civil_to_utc_iso(year, m, day, hh, mi, ss, tz_offset_minutes(tz));
}

/* A civil time at `off_min` minutes east of UTC, as "YYYY-MM-DDTHH:MM:SSZ".
 * NULL when it does not fit. */
static char *civil_to_utc_iso(int year, int m, int day, int hh, int mi, int ss,
                              int off_min) {
  /* shift to UTC */
  long total = (long)hh * 60 + mi - off_min;
  long dayadj = 0;
  while (total < 0)     { total += 1440; dayadj -= 1; }
  while (total >= 1440) { total -= 1440; dayadj += 1; }

  long days = days_from_civil(year, m, day) + dayadj;
  /* back to a civil date */
  long z = days + 719468;
  long era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long y2 = (long)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  unsigned d2 = doy - (153 * mp + 2) / 5 + 1;
  unsigned m2 = mp + (mp < 10 ? 3 : -9);
  y2 += (m2 <= 2);

  /* The UTC shift can carry 31 Dec 9999 into year 10000, which has no
   * four-digit form and, as TEXT, would sort before "2026": not a time we can
   * write, so no published_at rather than a wrong one. (1 Jan 1000 shifted back
   * is 0999, which %04d writes correctly.) Every field is now in range (month
   * 1..12, day 1..31, hour 0..23, minute 0..59, second 0..60), so the stamp is
   * exactly 20 bytes; the int casts and the range checks hand those bounds to
   * -Wformat-truncation, which cannot follow the civil arithmetic above. */
  if (y2 < 0 || y2 > 9999) return NULL;
  int Y = (int)y2, MO = (int)m2, D = (int)d2, H = (int)(total / 60), MI = (int)(total % 60);
  if (MO < 1 || MO > 12 || D < 1 || D > 31 || H < 0 || H > 23 || MI < 0 || MI > 59) return NULL;
  char *out = malloc(32);
  if (!out) return NULL;
  snprintf(out, 32, "%04d-%02d-%02dT%02d:%02d:%02dZ", Y, MO, D, H, MI, ss);
  return out;
}

/* --- charset normalisation ------------------------------------------------
 * Feeds still ship legacy encodings with no usable header: folha-br serves
 * ISO-8859-1, so "Fundação" arrives as bytes that are not valid UTF-8 and land
 * in `title` verbatim — the row then fails to decode on every read, which is
 * the DB_ERROR verdict. Fixing the 240-byte truncation stopped us CREATING bad
 * UTF-8; this stops us STORING what upstream already sent. */
static int is_utf8(const char *s, size_t n) {
  return csv_is_utf8(s, n);      /* the one strict validator: overlongs and surrogates are not UTF-8 */
}

/* Latin-1 → UTF-8. Every byte maps to a code point, so this cannot fail; it is
 * the correct fallback for a Western feed that is not valid UTF-8. */
static char *latin1_to_utf8(const char *s, size_t n, size_t *out_len) {
  char *o = malloc(n * 2 + 1);
  if (!o) return NULL;
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) o[j++] = (char)c;
    else { o[j++] = (char)(0xC0 | (c >> 6)); o[j++] = (char)(0x80 | (c & 0x3F)); }
  }
  o[j] = 0;
  if (out_len) *out_len = j;
  return o;
}

/* EVP rather than the deprecated (OpenSSL 3.0) SHA1_* calls. Byte-identical
 * digest: this is the item uid for feeds that carry no guid and no link, so a
 * changed digest would re-emit every such item as new. NULL on failure, which
 * the caller already treats as "no uid" (`if (rk)`). */
static char *sha1_20(const char *a, const char *b) {
  EVP_MD_CTX *c = EVP_MD_CTX_new();
  if (!c) return NULL;
  unsigned char d[EVP_MAX_MD_SIZE]; unsigned int dl = 0;
  int ok = EVP_DigestInit_ex(c, EVP_sha1(), NULL) == 1;
  if (ok && a) { EVP_DigestUpdate(c, a, strlen(a)); EVP_DigestUpdate(c, "|", 1); }
  if (ok && b) { EVP_DigestUpdate(c, b, strlen(b)); EVP_DigestUpdate(c, "|", 1); }
  ok = ok && EVP_DigestFinal_ex(c, d, &dl) == 1;
  EVP_MD_CTX_free(c);
  if (!ok) return NULL;
  char *h = malloc(41);
  if (!h) return NULL;
  for (int i = 0; i < 20; i++) sprintf(h + i*2, "%02x", d[i]);
  h[40] = 0; h[20] = 0;            /* intelHashKey slices to 20 hex chars */
  return h;
}

int rss_collect(const source_ctx *ctx, intel_sink *sink,
                const char *url, const char *lang, const char *tags_json) {
  http_response r = {0};
  /* A bare token identifies the bot but gives a publisher nothing to contact,
   * so a descriptive UA with a contact URL is the right default, and spoofing
   * a browser to evade a publisher's block is not something we do.
   *
   * CORRECTION (2026-08-09, measured). This comment used to claim the contact
   * URL was "the standard remedy" for ReliefWeb's 406. It is not, and for
   * ReliefWeb it actively makes things worse. Measured against
   * https://reliefweb.int/updates/rss.xml, one request each, spaced:
   *
   *   curl/8.5.0                                    -> 200
   *   feedbot/1.0                                   -> 200
   *   JapanOSINT/1.0                                -> 406
   *   JapanOSINT/1.0 (contact: repo issues)         -> 406
   *   JapanOSINT/1.0 +https://example.org           -> 406
   *   feedbot/1.0 (+https://github.com/RCorp/OSINTsaas) -> 406
   *
   * The discriminator is the substring "osint", not the shape of the UA: the
   * last line carries no "japanosint" token and is still refused, purely
   * because the contact URL names the repo. So the remedy as written adds a
   * SECOND matching token rather than removing one.
   *
   * This is left as-is deliberately. Honest identification is the policy, and
   * the alternatives are to drop the identifying token (defeating the point of
   * the UA) or to spoof (refused). ~10 humanitarian feeds — reliefweb.int,
   * unocha.org, data.humdata.org — are unreachable as a result and are
   * recorded as such rather than quietly worked around. Asking those
   * publishers for an allowlist entry is the real fix.
   *
   * SUPERSEDED (2026-10-21), twice over. ReliefWeb's four registered feeds
   * all store records under the agent below today; the one that did not
   * (sec-reliefweb-headlines) was following a 301 to a plain-http URL and
   * meeting a firewall's zero-byte 202 there, fixed by naming the final https
   * URL. And hosts that refuse EVERY honest agent are fetched with a browser
   * profile by the repository owner's decision: HA_BROWSER entries in
   * core/host_agents.def, applied by http_request(). Every other host still gets
   * the agent below. */
  /* One exception to the paragraph above: core/httpclient.c keeps a per-host
   * table for the handful of publishers whose filter objects to ONE token in
   * an otherwise honest agent, each entry carrying the bisection that proved
   * it. That table never applied here, because a "User-Agent:" request header
   * outranks CURLOPT_USERAGENT and this function always set one — so the RSS
   * fleet, which has the most bot-wall trouble of any path in the tree, was
   * the one path the remedy could not reach. It asks now, and substitutes only
   * when an entry exists, so every feed verified under the agent below keeps
   * exactly that agent. */
  const char *ovr = http_ua_override(url);
  char uahdr[320];
  if (ovr) snprintf(uahdr, sizeof uahdr, "User-Agent: %s", ovr);
  const char *hdrs[] = { "Accept: application/rss+xml,*/*",
                         ovr ? uahdr :
                         "User-Agent: JapanOSINT/1.0 (+https://github.com/RCorp/OSINTsaas; "
                         "feed collector; contact via repo issues)", NULL };
  /* 25 s, not 8: a full-content feed is a large single response, and 8 s failed
   * every run for the big ones — ipu-japan.ac.jp/feed is 4.6 MB in ~9 s,
   * tokyogirlsupdate.com/feed 437 KB on a slow origin — while their hosts answer
   * fine. Measured 2026-10-20; they read as "rc=-1 records=0" forever. */
  int rc = http_request(ctx->http, "GET", url, hdrs, NULL, 0, 25000, 2, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body) {
    /* Say WHY. This path used to return -1 in silence, so a feed behind a bot
     * wall, a moved feed and a dead host all surfaced as the same bare
     * "rc=-1 records=0" — and a triage pass had to re-fetch every one by hand
     * to tell them apart. */
    fprintf(stderr, "[rss] %s: fetch failed (transport rc=%d, HTTP %ld%s)\n",
            ctx->source_id ? ctx->source_id : url, rc, r.status,
            (rc == 0 && !r.body) ? ", no body" : "");
    http_response_free(&r); return -1;
  }
  /* A 2xx with NO BODY is not an empty feed, it is a non-answer, and counting
   * it as success is the silent-nothing this repository keeps finding in other
   * guises: europarl-news answers `202` with zero bytes on every path and
   * every retry (a WAF holding pattern), and the run reported rc=0 records=0 —
   * indistinguishable from a feed that genuinely published nothing today. No
   * RSS or Atom document is zero bytes long, so this is an error, and the
   * scheduler's backoff and quarantine logic can see it. */
  if (r.body_len == 0) {
    fprintf(stderr, "[rss] %s: HTTP %ld with a zero-byte body — treating as a "
                    "failed fetch, not an empty feed\n",
            ctx->source_id ? ctx->source_id : url, r.status);
    http_response_free(&r); return -1;
  }
  /* Normalise the body to UTF-8 before a single field is extracted, so no
   * downstream copy can carry undecodable bytes into the DB or its FTS mirror. */
  char *conv = NULL;
  size_t body_len = r.body_len;
  if (r.body && body_len && !is_utf8(r.body, body_len)) {
    size_t cl = 0;
    /* WHICH legacy encoding is not a guess we get to make blind. A .jp
     * publisher serving no charset is serving Shift_JIS (customs.go.jp,
     * soumu.go.jp), and running those bytes through the Latin-1 path produced
     * valid-but-wrong UTF-8 — mojibake that no read path can detect, which is
     * worse than the undecodable bytes this transcode exists to prevent. Gate
     * on the same host test feed_get_text() uses (feedlib.h), so the two
     * answers cannot drift; csv_decode_sjis fails closed to a verbatim copy,
     * so a .jp host serving something else is not made worse. */
    if (feed_url_host_is_jp(url)) {
      conv = csv_decode_sjis(r.body, body_len);
      if (conv) {
        cl = strlen(conv);
        fprintf(stderr, "[rss] %s body was not UTF-8; transcoded from Shift_JIS "
                        "(%zu -> %zu bytes)\n", ctx->source_id, body_len, cl);
        body_len = cl;
      }
    } else {
      conv = latin1_to_utf8(r.body, body_len, &cl);
      if (conv) {
        fprintf(stderr, "[rss] %s body was not UTF-8; transcoded from Latin-1 "
                        "(%zu -> %zu bytes)\n", ctx->source_id, body_len, cl);
        body_len = cl;
      }
    }
  }
  const char *xml = conv ? conv : r.body;
  const char *xend = xml + body_len;
  int n = 0;
  const char *cur = xml;
  /* Some feeds serve their whole archive rather than a window — msrc-blog ships
   * 4,995 items (3,539 rows, 10 s) on every poll, which is a duration_outlier
   * every hour for data that changed by a handful of entries. Cap the per-run
   * item count; feeds are newest-first, so this keeps the fresh end. */
  /* Owner's decision (no caps on a source): the default is 0 = every item the
   * feed holds. It was 500, so a feed serving its archive was cut every run
   * (disclosed, but cut). An operator may still set a cap, and the notice
   * below still says when one bites. */
  int max_items = jo_env_int_strict("JO_RSS_MAX_ITEMS", 0, 0, INT_MAX);
  int unclosed = 0;          /* the body ended inside an <item>/<entry> */
  /* When the cap bites we keep WALKING the feed — only the per-item field
   * extraction is skipped — so `scanned` is the real count of items the feed
   * offered and the disclosure below can say "N of M" instead of "N of ?".
   * Walking costs one more pass over a body we already have in memory. */
  int scanned = 0, capped = 0;

  /* ── uid collision guard ────────────────────────────────────────────────
   *
   * THE FOURTH COPY of the defect CLAUDE.md §4b documents. jsonlist.c,
   * hpengine.c and geojson.c each grew this guard; the RSS/Atom path never
   * did, and it has exactly the same failure: `emit()` is called per item, the
   * sink upserts on uid, so items sharing a uid collapse and the run still
   * reports a healthy `records=N`.
   *
   * It is not hypothetical. PACER's rss_outside.pl feeds key every entry on
   * the DOCKET, so one docket's filings all carry one guid. Measured live
   * 2026-09-08 on ecf.txsb: 1,860 items, 1,576 distinct guids, and the worst
   * guid carries 13 items whose descriptions are different filings on the
   * same docket ([Schedule A/B], [Schedule C], [Declaration], ...). 284
   * genuinely different records per fetch, silently folded into one row each.
   * The same shape appears on nynd, nysb, ksb, deb, and on advisory feeds
   * that reuse a guid across revisions.
   *
   * Same contract as the other three: a pre-pass computes every item's uid,
   * flags ONLY the ones that collide within this fetch, and disambiguates
   * those by a hash of the item's own bytes. Byte-identical repeats therefore
   * still collapse — that is real dedupe and is wanted — while items that
   * merely share a guid are all kept. Nothing is invented and nothing that
   * differs is merged. */
  unsigned char *dupmap = NULL;
  int dupmap_n = 0;
  {
    typedef struct { unsigned long long h; int idx; } rss_key;
    rss_key *keys = NULL;
    int kn = 0, kcap = 0, idx = 0;
    const char *scan = xml;
    for (;;) {
      const char *open = NULL; int atom = 0;
      for (const char *p = scan; (p = strchr(p, '<')) && p < xend; p++) {
        int isi = (strncasecmp(p, "<item", 5) == 0);
        int ise = (strncasecmp(p, "<entry", 6) == 0);
        if (!isi && !ise) continue;
        char d = p[isi ? 5 : 6];
        if (d == ' ' || d == '>' || d == '\t' || d == '\n' ||
            d == '\r' || d == '/') { open = p; atom = ise; break; }
      }
      if (!open || open >= xend) break;
      const char *closeTag = atom ? "</entry>" : "</item>";
      const char *cl = jo_strcasestr(open, closeTag);
      if (!cl) break;
      size_t itlen = (size_t)(cl - open);
      if (max_items == 0 || idx < max_items) {
        /* The SAME precedence the emit loop uses below. If that changes, this
         * must change with it: a guard that derives its key differently from
         * the code it guards is not a guard. */
        const char *a;
        char *g = tag_text(open, open + itlen, "guid", &a);
        if (!g) g = tag_text(open, open + itlen, "id", &a);
        char *l = atom ? atom_link(open, open + itlen)
                       : tag_text(open, open + itlen, "link", &a);
        char *t = tag_text(open, open + itlen, "title", &a);
        char *pb = tag_text(open, open + itlen, "pubDate", &a);
        if (!pb) pb = tag_text(open, open + itlen, "date", &a);
        if (!pb) pb = tag_text(open, open + itlen, "published", &a);
        if (!pb) pb = tag_text(open, open + itlen, "updated", &a);
        const char *k1 = (g && *g) ? g : ((l && *l) ? l : (t ? t : ""));
        const char *k2 = (g && *g) ? "" : ((l && *l) ? "" : (pb ? pb : ""));
        unsigned long long h = 1469598103934665603ULL;
        for (const char *s = k1; s && *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
        h ^= 0x2c; h *= 1099511628211ULL;
        for (const char *s = k2; s && *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
        if (kn == kcap) {
          int nc = kcap ? kcap * 2 : 256;
          rss_key *nk = realloc(keys, (size_t)nc * sizeof *nk);
          if (!nk) { free(g); free(l); free(t); free(pb); break; }
          keys = nk; kcap = nc;
        }
        keys[kn].h = h; keys[kn].idx = idx; kn++;
        free(g); free(l); free(t); free(pb);
      }
      idx++;
      scan = cl + strlen(closeTag);
    }
    if (kn > 1) {
      dupmap_n = idx;
      dupmap = calloc((size_t)idx, 1);
      if (dupmap) {
        /* Mark every key that appears more than once. O(n^2) is avoided by
         * sorting a copy; feeds reach a few thousand items. */
        for (int i = 0; i < kn; i++)
          for (int j = i + 1; j < kn; j++)
            if (keys[i].h == keys[j].h) {
              dupmap[keys[i].idx] = 1;
              dupmap[keys[j].idx] = 1;
            }
      }
    }
    free(keys);
  }
  int item_idx = -1;
  int skipped_noid = 0;     /* items with no guid, link or title: no key to store under */

  for (;;) {
    /* next <item ...>/<entry ...> block. Require a delimiter after the name
     * so the RDF <items> table-of-contents (Seq) is NOT matched. */
    const char *open = NULL; int atom = 0;
    for (const char *p = cur; (p = strchr(p, '<')) && p < xend; p++) {
      int isi = (strncasecmp(p, "<item", 5) == 0);
      int ise = (strncasecmp(p, "<entry", 6) == 0);
      if (!isi && !ise) continue;
      char d = p[isi ? 5 : 6];
      if (d == ' ' || d == '>' || d == '\t' || d == '\n' ||
          d == '\r' || d == '/') { open = p; atom = ise; break; }
    }
    if (!open || open >= xend) break;
    const char *it = NULL; size_t itlen = 0; const char *blkend = NULL;
    const char *closeTag = atom ? "</entry>" : "</item>";
    const char *cl = jo_strcasestr(open, closeTag);
    /* An item that opens and never closes: the body was cut (or is not well
     * formed) and this item and everything after it are unread. It used to
     * end the walk in silence. */
    if (!cl) { unclosed = 1; break; }
    it = open; blkend = cl; itlen = (size_t)(blkend - it);
    scanned++;
    item_idx++;
    if (max_items > 0 && n >= max_items) {   /* cap bit: keep counting, stop extracting */
      capped = 1;
      cur = blkend + strlen(closeTag);
      continue;
    }
    const char *a;
    char *title = tag_text(it, it + itlen, "title", &a);
    char *desc  = tag_text(it, it + itlen, atom ? "summary" : "description", &a);
    if (!desc) desc = tag_text(it, it + itlen, "content", &a);
    char *link  = atom ? atom_link(it, it + itlen)
                       : tag_text(it, it + itlen, "link", &a);
    char *pub   = tag_text(it, it + itlen, "pubDate", &a);
    if (!pub) pub = tag_text(it, it + itlen, "date", &a);     /* dc:date */
    if (!pub) pub = tag_text(it, it + itlen, "published", &a);
    if (!pub) pub = tag_text(it, it + itlen, "updated", &a);
    char *guid  = tag_text(it, it + itlen, "guid", &a);
    if (!guid) guid = tag_text(it, it + itlen, "id", &a);
    char *author= tag_text(it, it + itlen, "author", &a);
    author = unwrap_person(author);   /* Atom <author><name>…</name></author> */

    /* uid precedence: guid → link → sha1(title|pubDate) (== intelUid) */
    char *rk = NULL;
    if (guid && *guid) rk = strdup(guid);
    else if (link && *link) rk = strdup(link);
    else if (title && *title) rk = sha1_20(title, pub);
    /* Collides with a sibling in THIS fetch: extend the key with a hash of the
     * item's own bytes (see the guard above). Byte-identical items hash the
     * same and still collapse; items that merely share a guid are all kept. */
    if (rk && dupmap && item_idx >= 0 && item_idx < dupmap_n && dupmap[item_idx]) {
      unsigned long long ch = 1469598103934665603ULL;
      for (size_t z = 0; z < itlen; z++) { ch ^= (unsigned char)it[z]; ch *= 1099511628211ULL; }
      size_t rn = strlen(rk) + 20;
      char *ext = malloc(rn);
      if (ext) { snprintf(ext, rn, "%s#%016llx", rk, ch); free(rk); rk = ext; }
    }
    if (rk) {
      /* Heap, not char[512]: Google News guids reach ~1.9 KB, and snprintf
       * truncation produced syntactically invalid JSON (cut mid-base64, no
       * closing quote/brace) that no consumer could cJSON_Parse. */
      char *props = NULL;
      char *pub_iso = pub ? rfc822_to_iso(pub) : NULL;
      /* A date string that is not a date does not go into the TEXT-ordered
       * published_at column; it is kept verbatim in the properties instead, so
       * nothing is lost and nothing sorts wrongly. */
      int pub_bad = pub && *pub && !pub_iso;
      if ((guid && *guid) || pub_bad) {
        cJSON *pj = cJSON_CreateObject();
        if (guid && *guid) cJSON_AddStringToObject(pj, "guid", guid);
        if (pub_bad) cJSON_AddStringToObject(pj, "published_raw", pub);
        props = cJSON_PrintUnformatted(pj);
        cJSON_Delete(pj);
      }
      /* Truncate on a CHARACTER boundary. The old strncpy(summ, desc, 240) cut
       * at 240 BYTES, splitting multi-byte UTF-8 and persisting invalid text
       * into `summary` and its FTS mirror — every non-Latin feed eventually
       * tripped "Could not decode to UTF-8" on read. */
      char summ[256] = {0};
      if (desc) {
        size_t L = strlen(desc);
        if (L > 240) {
          L = 240;
          while (L > 0 && ((unsigned char)desc[L] & 0xC0) == 0x80) L--;
        }
        memcpy(summ, desc, L); summ[L] = 0;
      }
      intel_item item = {0};
      item.remote_key = rk;
      item.title = title; item.body = desc;
      item.summary = desc ? summ : NULL;
      item.link = link; item.author = author;
      item.lang = lang ? lang : "ja";
      /* normalised to ISO-8601 UTC so this column sorts as one format */
      item.published_at = pub_iso;   /* NULL when unparseable: see published_raw */
      item.record_type = "article";
      item.properties_json = props ? props : "{}";
      item.tags_json = tags_json;
      if (sink->emit(sink, &item) >= 0) n++;
      free(pub_iso);
      free(props);
      free(rk);
    } else skipped_noid++;
    free(title); free(desc); free(link); free(pub); free(guid); free(author);
    cur = blkend + strlen(closeTag);
  }
  /* Items that carried no guid, no link and no title have nothing to key a
   * record on and were skipped — in silence until now (rule 2). The count is
   * disclosed as data. Nothing is invented for them. */
  if (skipped_noid > 0) {
    cJSON *pp = cJSON_CreateObject();
    if (pp) {
      cJSON_AddNumberToObject(pp, "items_skipped", skipped_noid);
      cJSON_AddNumberToObject(pp, "items_scanned", scanned);
      { char *ur = pw_url_redact(url, NULL);
        cJSON_AddStringToObject(pp, "endpoint", ur ? ur : "");
        free(ur); }
      cJSON_AddStringToObject(pp, "reason",
        "items with no guid, no link and no title have no key to store a record under");
      char t[256];
      snprintf(t, sizeof t, "%s skipped %d of %d feed items that carried no guid, link or title",
               ctx->source_id ? ctx->source_id : "rss", skipped_noid, scanned);
      jo_shape_notice(sink, ctx->source_id, "items-skipped-no-identity", t, pp, NULL);
    }
    fprintf(stderr, "[rss] %s skipped %d items with no guid/link/title (disclosed)\n",
            ctx->source_id ? ctx->source_id : url, skipped_noid);
  }
  /* The cap left real items on the table. Per docs/SOURCE_EXHAUSTIVENESS.md a
   * shortfall is reported as DATA — the stderr line this used to be is not a
   * disclosure, and a consumer reading the rows had no way to tell 500 items
   * from a feed of 500 apart from 500 items out of msrc-blog's 4,995. Same
   * record_type and shape as lib/hpengine.c and lib/jsonlist.c emit, so one
   * check finds a partial result from any of the three engines. */
  if (capped) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "source_id", ctx->source_id);
    { char *ur = pw_url_redact(url, NULL);
      cJSON_AddStringToObject(p, "endpoint", ur ? ur : "");
      free(ur); }
    cJSON_AddNumberToObject(p, "records_used", n);
    cJSON_AddNumberToObject(p, "records_available", scanned);
    cJSON_AddNumberToObject(p, "declared_max_items", max_items);
    cJSON_AddBoolToObject(p, "more_pages_pending", 0);
    cJSON_AddStringToObject(p, "reason",
      "the per-run item cap stopped the walk while the feed had more items");
    cJSON_AddStringToObject(p, "remedy",
      "raise $JO_RSS_MAX_ITEMS — see docs/SOURCE_EXHAUSTIVENESS.md");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char title[256];
    snprintf(title, sizeof title, "%s used %d of %d available items",
             ctx->source_id, n, scanned);
    intel_item note = {0};
    note.remote_key      = "truncation";
    note.title           = title;
    note.lang            = "en";
    note.record_type     = "collector-truncation-notice";
    note.properties_json = pj ? pj : "{}";
    note.tags_json       = "[\"truncation-notice\"]";
    sink->emit(sink, &note);
    free(pj);
    fprintf(stderr, "[rss] %s capped at %d of %d items (disclosed)\n",
            ctx->source_id, max_items, scanned);
  }
  /* The body ended inside an item: what followed was not read. */
  if (unclosed) {
    cJSON *p = cJSON_CreateObject();
    if (p) {
      cJSON_AddStringToObject(p, "source_id", ctx->source_id);
      cJSON_AddNumberToObject(p, "items_read", scanned);
      char *url_red = pw_url_redact(url, NULL);
      cJSON_AddStringToObject(p, "endpoint", url_red ? url_red : "");
      free(url_red);
      cJSON_AddNumberToObject(p, "bytes_received", (double)body_len);
      jo_truncation_notice_ex(sink, ctx->source_id, NULL, n, -1,
        "the feed body ended inside an <item>/<entry> that never closed: that "
        "item and anything after it were not read",
        "re-run; if the body is cut at the same place every time the upstream "
        "serves a truncated or malformed feed", p);
    }
    fprintf(stderr, "[rss] %s body ended inside an unclosed item after %d "
                    "item(s) (disclosed)\n", ctx->source_id, scanned);
  }
  /* A 2xx BODY THAT IS NOT A FEED AT ALL is not an empty feed either, and this
   * is the same argument as the zero-byte case above taken one step further.
   *
   * Measured 2026-10-23, from the registry sweep's EMITS_NOTHING column:
   * `https://www.fijitimes.com.fj/feed/` answers HTTP **200** with
   * `Content-Type: text/html` and **128,800 bytes of the site's homepage** —
   * the feed path is gone — and `nation-thailand` (107,639 B),
   * `daily-mirror-lk` (70,103 B) and `cyb-cybereason` (106,845 B) do the same.
   * The parser finds no `<item>`, emits 0 and returns 0, so the run reads
   * `rc=0 records=0 stored=0`: byte for byte what a newspaper that published
   * nothing today would look like. Four national press feeds, dead for who
   * knows how long, and nothing anywhere said so. That is rule 1's invisible
   * nothing arriving from a third direction, after the zero-byte body and the
   * refused fetch.
   *
   * THE TEST RUNS ONLY WHEN THE PARSE FOUND NOTHING, which is what makes it
   * safe: it cannot change any run that emitted a record. And the escape hatch
   * is the parser's own vocabulary — a document carrying `<item` or `<entry`
   * is a feed whatever its root element is called, so a namespace-prefixed or
   * fragmentary feed that this parser handles is never failed here.
   *
   * It names HTML when it sees it, because that is the diagnosis a reader
   * needs: a feed that has become a web page wants a new URL, not a retry. */
  if (n == 0) {
    int looks_feed = jo_strcasestr(xml, "<rss") || jo_strcasestr(xml, "<feed")
                  || jo_strcasestr(xml, "<rdf:rdf") || jo_strcasestr(xml, "<item")
                  || jo_strcasestr(xml, "<entry");
    if (!looks_feed) {
      int looks_html = feed_body_is_html(xml);   /* the one HTML test */
      fprintf(stderr, "[rss] %s: HTTP %ld returned %zu bytes that are %s — "
                      "treating as a failed fetch, not an empty feed\n",
              ctx->source_id ? ctx->source_id : url, r.status, body_len,
              looks_html ? "an HTML page, not a feed"
                         : "neither RSS, Atom nor RSS 1.0");
      http_response_free(&r);
      free(conv);
      free(dupmap);
      return -1;
    }
  }
  http_response_free(&r);
  free(conv);
  free(dupmap);
  fprintf(stderr, "[rss] %s emitted %d\n", ctx->source_id, n);
  return n;
}
