/* core/source_card.c — see source_card.h for why one function builds every
 * source's card. */
#include "source_card.h"
#include "service_aliases.h"
#include "source_accepts.h"
#include "source_registry.h"
#include "../lib/vecindex.h"
#include "../lib/hpengine.h"
#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A sentence shared verbatim by at least this many sources' descriptions is
 * template boilerplate (source_card.h). Measured 2026-10-12 over the 18,883
 * registered sources: 97 distinct sentences reach 25, and they are generator
 * prose and lab notes — "Second hop: the record behind each list hit is
 * fetched …" (336 rows), "UNPROBED" (139), "Fetched during discovery and
 * again at manifest time with the same item count" (127), "Shift_JIS" (66),
 * "Pagination follows links.next" (56). Each says the same thing about every
 * row that carries it, so it can only pull those rows towards each other. */
#define SC_FREQ_MIN 25

/* Append to buf[0..cap) at len, clamped: the result never passes cap - 1,
 * whatever the format expands to. */
static size_t sc_app(char *buf, size_t cap, size_t len, const char *fmt, ...) {
  if (len >= cap) return cap ? cap - 1 : 0;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf + len, cap - len, fmt, ap);
  va_end(ap);
  if (n < 0) return len;
  len += (size_t)n;
  return len >= cap ? cap - 1 : len;
}

/* ---- kind ---------------------------------------------------------------- */

source_kind source_kind_of(const source_def *d) {
  if (!d) return SC_KIND_MANUAL;
  if (source_def_is_internal(d)) return SC_KIND_POD;
  /* The ONE pivot rule (source.h), the same one dispatch and the catalogue
   * apply — an index that disagreed with them about what a pivot is would
   * route to services the prompt never lists. */
  if (registry_is_entity_pivot(d)) return SC_KIND_PIVOT;
  if (d->update_interval_sec > 0) return SC_KIND_SCHEDULED;
  return SC_KIND_MANUAL;
}

static const char *const KIND_NAMES[SC_NKINDS] = {
  "pivot", "scheduled", "pod", "manual" };

const char *source_kind_name(source_kind k) {
  return (k >= 0 && k < SC_NKINDS) ? KIND_NAMES[k] : "manual";
}

int source_kind_parse(const char *s) {
  for (int k = 0; s && k < SC_NKINDS; k++)
    if (!strcmp(s, KIND_NAMES[k])) return k;
  return -1;
}

/* ---- noise --------------------------------------------------------------- */

/* Phrases that mark a statement about the day a row was authored or probed.
 * Matched case-insensitively. Deliberately specific: "measured 20" and not
 * "measured", because "traffic volumes measured by image recognition" is a
 * description and "MEASURED 2026-10-05 over …" is a lab note. "as of
 * 2025-04-01" is NOT here: on this registry it is a dataset's own snapshot
 * date ("fire hydrants (as of 2025-04-01)"), which is what the data is. */
static const char *const NOISE[] = {
  "probe time", "at probe", "at authoring", "authoring time", "when probed",
  "probed on", "probed 20", "measured 20", "measured on 20", "verified 20",
  "verified on 20", NULL };

static const char *ci_find(const char *s, size_t n, const char *needle) {
  size_t m = strlen(needle);
  for (size_t i = 0; i + m <= n; i++) {
    size_t j = 0;
    while (j < m && tolower((unsigned char)s[i + j]) == needle[j]) j++;
    if (j == m) return s + i;
  }
  return NULL;
}

/* Offset of the first noise marker in s[0..n), or -1. */
static long noise_at(const char *s, size_t n) {
  long best = -1;
  for (int i = 0; NOISE[i]; i++) {
    const char *p = ci_find(s, n, NOISE[i]);
    if (p && (best < 0 || p - s < best)) best = (long)(p - s);
  }
  return best;
}

/* A marker this close to the start of a sentence makes the whole sentence a
 * lab note ("At probe time (2026-09-14) returnCountOnly reported …",
 * "Transport note, MEASURED 2026-10-06: …"); dropping one clause of it would
 * leave a fragment that reads as a claim. */
#define SC_LEAD_NOTE 24

typedef struct { const char *s; size_t n; int sep, joiner, gone; } sc_tok;

/* Separator at p? Returns its byte length (0 = none); *joiner says whether it
 * joins clauses (removable with one) or is structural (a paren). */
static size_t sep_at(const char *p, int *joiner) {
  unsigned char c = (unsigned char)*p;
  /* An ASCII joiner only when a space follows: "2,421", "https://" and
   * "10:30" are one token, not two clauses. */
  if ((c == ',' || c == ';' || c == ':') &&
      (p[1] == 0 || isspace((unsigned char)p[1]))) { *joiner = 1; return 1; }
  if (c == '(' || c == ')') { *joiner = 0; return 1; }
  if (c == 0xE3 && (unsigned char)p[1] == 0x80 && (unsigned char)p[2] == 0x81) {
    *joiner = 1; return 3;                         /* 、 */
  }
  if (c == 0xEF && (unsigned char)p[1] == 0xBC) {
    unsigned char d = (unsigned char)p[2];
    if (d == 0x9B) { *joiner = 1; return 3; }      /* ； */
    if (d == 0x88 || d == 0x89) { *joiner = 0; return 3; }   /* （ ） */
  }
  return 0;
}

static int has_word(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (isalnum(c) || c >= 0x80) return 1;
  }
  return 0;
}

/* Append s[0..n) to out, with every run of whitespace collapsed to one space
 * and the small artefacts clause removal leaves ("()", " ,", "( ")
 * tidied. Returns the new length. */
static size_t tidy_append(char *out, size_t len, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (isspace((unsigned char)c)) {
      if (len && out[len - 1] != ' ' && out[len - 1] != '(') out[len++] = ' ';
      continue;
    }
    if ((c == ',' || c == ';' || c == ':' || c == ')') && len && out[len - 1] == ' ')
      len--;
    if (c == ')' && len && out[len - 1] == '(') { len--; continue; }   /* "()" */
    if ((c == ',' || c == ';' || c == ':') && (len == 0 || out[len - 1] == '('))
      continue;                                    /* a leading joiner */
    out[len++] = c;
  }
  return len;
}

/* Clean one sentence s[0..n) into out (capacity >= n + 1). Returns the
 * cleaned length; 0 = nothing worth keeping. */
static size_t clean_sentence(const char *s, size_t n, char *out) {
  long at = noise_at(s, n);
  if (at < 0) {
    size_t len = tidy_append(out, 0, s, n);
    while (len && out[len - 1] == ' ') len--;
    out[len] = 0;
    return has_word(out, len) ? len : 0;
  }
  {
    size_t lead = 0;
    while (lead < n && isspace((unsigned char)s[lead])) lead++;
    if ((size_t)at < lead + SC_LEAD_NOTE) { out[0] = 0; return 0; }
  }
  /* Tokenise into clauses and separators. */
  sc_tok tk[96];
  int nt = 0;
  size_t i = 0;
  while (i < n && nt < 95) {
    int joiner = 0;
    size_t sl = sep_at(s + i, &joiner);
    if (sl) {
      tk[nt++] = (sc_tok){ s + i, sl, 1, joiner, 0 };
      i += sl;
      continue;
    }
    size_t j = i;
    while (j < n) { int jj; if (sep_at(s + j, &jj)) break; j++; }
    tk[nt++] = (sc_tok){ s + i, j - i, 0, 0, 0 };
    i = j;
  }
  if (i < n) tk[nt++] = (sc_tok){ s + i, n - i, 0, 0, 0 };   /* overflow: verbatim */
  for (int t = 0; t < nt; t++) {
    if (tk[t].sep || noise_at(tk[t].s, tk[t].n) < 0) continue;
    tk[t].gone = 1;
    /* One joiner goes with it: the one before, else the one after. */
    if (t > 0 && tk[t - 1].sep && tk[t - 1].joiner && !tk[t - 1].gone)
      tk[t - 1].gone = 1;
    else if (t + 1 < nt && tk[t + 1].sep && tk[t + 1].joiner)
      tk[t + 1].gone = 1;
  }
  size_t len = 0;
  for (int t = 0; t < nt; t++)
    if (!tk[t].gone) len = tidy_append(out, len, tk[t].s, tk[t].n);
  while (len && (out[len - 1] == ' ' || out[len - 1] == ',' ||
                 out[len - 1] == ';' || out[len - 1] == ':')) len--;
  out[len] = 0;
  return has_word(out, len) ? len : 0;
}

/* One sentence of a description: [s, s+n) plus the terminator it ended with
 * ("" at the end of the text). */
typedef struct { const char *s; size_t n; const char *term; } sc_sent;

static int abbrev_before(const char *start, const char *dot) {
  /* "e.g." "i.e." "etc." "vs." "U.S." "No." — the dot is not an end. */
  const char *w = dot;
  while (w > start && !isspace((unsigned char)w[-1])) w--;
  size_t wl = (size_t)(dot - w);
  if (wl == 0) return 0;
  static const char *const AB[] = { "e.g", "i.e", "etc", "vs", "No", "approx",
                                    "incl", "cf", "St", NULL };
  for (int i = 0; AB[i]; i++)
    if (wl == strlen(AB[i]) && !strncmp(w, AB[i], wl)) return 1;
  /* U.S / U.K: single capitals separated by dots */
  if (wl >= 1 && isupper((unsigned char)dot[-1]) &&
      (wl == 1 || dot[-2] == '.')) return 1;
  return 0;
}

/* Split `t` into sentences. Returns the count written into out[0..cap). */
static int split_sentences(const char *t, sc_sent *out, int cap) {
  int n = 0;
  const char *s = t, *p = t;
  while (*p && n < cap) {
    const char *term = NULL;
    size_t tl = 0;
    unsigned char c = (unsigned char)*p;
    if ((c == '.' || c == '!' || c == '?') &&
        (p[1] == 0 || isspace((unsigned char)p[1])) &&
        !(c == '.' && abbrev_before(s, p))) { term = c == '.' ? "." : c == '!' ? "!" : "?"; tl = 1; }
    else if (c == 0xE3 && (unsigned char)p[1] == 0x80 && (unsigned char)p[2] == 0x82) {
      term = "\xE3\x80\x82"; tl = 3;               /* 。 */
    } else if (c == '\n') { term = ""; tl = 1; }
    if (term) {
      out[n++] = (sc_sent){ s, (size_t)(p - s), term };
      p += tl;
      while (*p && isspace((unsigned char)*p)) p++;
      s = p;
      continue;
    }
    p++;
  }
  if (*s && n < cap) out[n++] = (sc_sent){ s, strlen(s), "" };
  return n;
}

#define SC_MAX_SENT 64

/* Cleaned sentences of `desc`: out[i] malloc'd text, term[i] its terminator.
 * Returns the count. */
static int clean_sentences(const char *desc, char **out, const char **term) {
  if (!desc || !*desc) return 0;
  sc_sent ss[SC_MAX_SENT];
  int ns = split_sentences(desc, ss, SC_MAX_SENT), k = 0;
  for (int i = 0; i < ns; i++) {
    char *buf = malloc(ss[i].n + 1);
    if (!buf) continue;
    size_t len = clean_sentence(ss[i].s, ss[i].n, buf);
    if (!len) { free(buf); continue; }
    /* the same sentence twice in one description says nothing twice */
    int dup = 0;
    for (int j = 0; j < k && !dup; j++) dup = !strcmp(out[j], buf);
    if (dup) { free(buf); continue; }
    out[k] = buf; term[k] = ss[i].term; k++;
  }
  return k;
}

char *source_card_clean(const char *desc) {
  char *sent[SC_MAX_SENT];
  const char *term[SC_MAX_SENT];
  int n = clean_sentences(desc, sent, term);
  size_t cap = 1;
  for (int i = 0; i < n; i++) cap += strlen(sent[i]) + 5;
  char *o = malloc(cap);
  if (!o) { for (int i = 0; i < n; i++) free(sent[i]); return NULL; }
  size_t len = 0;
  o[0] = 0;
  for (int i = 0; i < n; i++) {
    len += (size_t)snprintf(o + len, cap - len, "%s%s%s", len ? " " : "",
                            sent[i], term[i][0] ? term[i] : ".");
    free(sent[i]);
  }
  return o;
}

/* ---- entity types (pivots) ----------------------------------------------- */

static const char *const ET_NAMES[SC_ET_COUNT] = {
  "person", "company", "domain_ip", "email", "phone", "vessel", "aircraft",
  "place", "document", "text" };

const char *source_entity_type_name(int bit) {
  return (bit >= 0 && bit < SC_ET_COUNT) ? ET_NAMES[bit] : NULL;
}

long source_entity_types_parse(const char *list) {
  long m = 0;
  if (!list) return 0;
  const char *p = list;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    const char *s = p;
    while (*p && *p != ',') p++;
    size_t n = (size_t)(p - s);
    while (n && s[n - 1] == ' ') n--;
    if (!n) continue;
    int hit = -1;
    for (int i = 0; i < SC_ET_COUNT; i++)
      if (strlen(ET_NAMES[i]) == n && !strncmp(ET_NAMES[i], s, n)) hit = i;
    if (hit < 0) return -1;
    m |= 1L << hit;
  }
  return m;
}

/* The NAME an entity token is bound to, and what that name takes. Names are
 * compared lower-cased with everything but [a-z0-9] removed ("e-mail" →
 * "email", "company_number" → "companynumber"). Only names that say WHAT
 * the value is: `q`, `query`, `search`, `term`, `name`, `id`, `number`,
 * `registration`, `callsign` and `entity` are deliberately absent, because
 * each is used for more than one of the nine types in this registry. */
static const struct { const char *name; unsigned bit; } ET_PARAMS[] = {
  { "domain", SC_ET_DOMAIN_IP }, { "domainname", SC_ET_DOMAIN_IP },
  { "hostname", SC_ET_DOMAIN_IP }, { "host", SC_ET_DOMAIN_IP },
  { "fqdn", SC_ET_DOMAIN_IP }, { "website", SC_ET_DOMAIN_IP },
  { "site", SC_ET_DOMAIN_IP }, { "url", SC_ET_DOMAIN_IP },
  { "ip", SC_ET_DOMAIN_IP }, { "ipaddress", SC_ET_DOMAIN_IP },
  { "ipaddr", SC_ET_DOMAIN_IP }, { "asn", SC_ET_DOMAIN_IP },
  { "autnum", SC_ET_DOMAIN_IP }, { "prefix", SC_ET_DOMAIN_IP },
  { "resource", SC_ET_DOMAIN_IP },        /* RIPEstat: an IP, prefix or ASN */
  { "email", SC_ET_EMAIL }, { "mail", SC_ET_EMAIL },
  { "emailaddress", SC_ET_EMAIL },
  { "phone", SC_ET_PHONE }, { "phonenumber", SC_ET_PHONE },
  { "msisdn", SC_ET_PHONE }, { "tel", SC_ET_PHONE },
  { "telephone", SC_ET_PHONE }, { "mobile", SC_ET_PHONE },
  { "imo", SC_ET_VESSEL }, { "mmsi", SC_ET_VESSEL }, { "vessel", SC_ET_VESSEL },
  { "vesselname", SC_ET_VESSEL }, { "ship", SC_ET_VESSEL },
  { "shipname", SC_ET_VESSEL },
  { "icao24", SC_ET_AIRCRAFT }, { "icao", SC_ET_AIRCRAFT },
  { "tail", SC_ET_AIRCRAFT }, { "tailnumber", SC_ET_AIRCRAFT },
  { "aircraft", SC_ET_AIRCRAFT },
  { "lei", SC_ET_COMPANY }, { "cik", SC_ET_COMPANY }, { "siren", SC_ET_COMPANY },
  { "siret", SC_ET_COMPANY }, { "company", SC_ET_COMPANY },
  { "companyname", SC_ET_COMPANY }, { "companynumber", SC_ET_COMPANY },
  { "corporate", SC_ET_COMPANY }, { "corporatenumber", SC_ET_COMPANY },
  { "firm", SC_ET_COMPANY }, { "ticker", SC_ET_COMPANY },
  { "orgnr", SC_ET_COMPANY }, { "organisation", SC_ET_COMPANY },
  { "organization", SC_ET_COMPANY }, { "cnpj", SC_ET_COMPANY },
  { "krs", SC_ET_COMPANY }, { "regon", SC_ET_COMPANY }, { "vat", SC_ET_COMPANY },
  { "vatnumber", SC_ET_COMPANY }, { "ogrn", SC_ET_COMPANY },
  { "houjinbangou", SC_ET_COMPANY }, { "businessname", SC_ET_COMPANY },
  { "person", SC_ET_PERSON }, { "personname", SC_ET_PERSON },
  { "surname", SC_ET_PERSON }, { "lastname", SC_ET_PERSON },
  { "familyname", SC_ET_PERSON }, { "firstname", SC_ET_PERSON },
  { "givenname", SC_ET_PERSON }, { "fullname", SC_ET_PERSON },
  { "author", SC_ET_PERSON }, { "officer", SC_ET_PERSON },
  { "officername", SC_ET_PERSON }, { "director", SC_ET_PERSON },
  { "politician", SC_ET_PERSON }, { "candidate", SC_ET_PERSON },
  { "lat", SC_ET_PLACE }, { "latitude", SC_ET_PLACE }, { "lon", SC_ET_PLACE },
  { "lng", SC_ET_PLACE }, { "longitude", SC_ET_PLACE }, { "place", SC_ET_PLACE },
  { "placename", SC_ET_PLACE }, { "city", SC_ET_PLACE },
  { "address", SC_ET_PLACE }, { "location", SC_ET_PLACE },
  { "geocode", SC_ET_PLACE }, { "postcode", SC_ET_PLACE },
  { "postalcode", SC_ET_PLACE }, { "zip", SC_ET_PLACE },
  { "zipcode", SC_ET_PLACE }, { "municipality", SC_ET_PLACE },
  { "prefecture", SC_ET_PLACE },
  { "doi", SC_ET_DOCUMENT }, { "isbn", SC_ET_DOCUMENT },
  { "issn", SC_ET_DOCUMENT }, { "pmid", SC_ET_DOCUMENT },
  { "pmcid", SC_ET_DOCUMENT }, { "arxiv", SC_ET_DOCUMENT },
  { "arxivid", SC_ET_DOCUMENT }, { "patent", SC_ET_DOCUMENT },
  { "patentnumber", SC_ET_DOCUMENT }, { "docket", SC_ET_DOCUMENT },
  { "casenumber", SC_ET_DOCUMENT }, { "document", SC_ET_DOCUMENT },
  { "documentnumber", SC_ET_DOCUMENT },
  /* FREE-TEXT parameters (SC_ET_TEXT). The comment above says why `q`,
   * `query`, `search`, `term` and `name` name no TYPE; they do name what the
   * row does with the value — search for it — and that is what TEXT says.
   * `id`, `number`, `registration`, `callsign` and `entity` stay absent: they
   * look a value UP rather than search for it. */
  { "q", SC_ET_TEXT }, { "query", SC_ET_TEXT }, { "search", SC_ET_TEXT },
  { "searchterm", SC_ET_TEXT }, { "searchtext", SC_ET_TEXT },
  { "searchword", SC_ET_TEXT }, { "searchwords", SC_ET_TEXT },
  { "keyword", SC_ET_TEXT }, { "keywords", SC_ET_TEXT }, { "kw", SC_ET_TEXT },
  { "kywd", SC_ET_TEXT }, { "term", SC_ET_TEXT }, { "terms", SC_ET_TEXT },
  { "text", SC_ET_TEXT }, { "fulltext", SC_ET_TEXT }, { "freetext", SC_ET_TEXT },
  { "srsearch", SC_ET_TEXT }, { "suchworte", SC_ET_TEXT },
  { "querystring", SC_ET_TEXT }, { "word", SC_ET_TEXT }, { "words", SC_ET_TEXT },
  { "title", SC_ET_TEXT }, { "name", SC_ET_TEXT }, { "titel", SC_ET_TEXT },
  { "searchquery", SC_ET_TEXT }, { "qs", SC_ET_TEXT }, { "s", SC_ET_TEXT },
  /* The same two words in the registry's other languages, read off the
   * parameters the unlabelled rows bind (2026-12-06): name — nome (pt/it),
   * nom (fr), nombre (es), navn (no/da), naam (nl), namn (sv), nimi (fi),
   * nm; search — buscar/busqueda (es), texto (pt/es), suche (de), recherche
   * (fr), zoeken (nl), sok (sv); and the compound spellings of both. */
  { "nome", SC_ET_TEXT }, { "nom", SC_ET_TEXT }, { "nombre", SC_ET_TEXT },
  { "navn", SC_ET_TEXT }, { "naam", SC_ET_TEXT }, { "namn", SC_ET_TEXT },
  { "nimi", SC_ET_TEXT }, { "nm", SC_ET_TEXT }, { "buscar", SC_ET_TEXT },
  { "busqueda", SC_ET_TEXT }, { "texto", SC_ET_TEXT }, { "suche", SC_ET_TEXT },
  { "recherche", SC_ET_TEXT }, { "zoeken", SC_ET_TEXT }, { "sok", SC_ET_TEXT },
  { "any", SC_ET_TEXT }, { "qterm", SC_ET_TEXT }, { "searchvalue", SC_ET_TEXT },
  { "searchphrase", SC_ET_TEXT }, { "searchapifulltext", SC_ET_TEXT },
  { "namecontains", SC_ET_TEXT }, { "entityname", SC_ET_TEXT },
  { "querytext", SC_ET_TEXT }, { "searchstring", SC_ET_TEXT },
  { "queryparameterssearchterm", SC_ET_TEXT }, { "filtertitle", SC_ET_TEXT },
  { "k", SC_ET_TEXT },
  /* razón social: the registered legal name of a company. */
  { "razonsocial", SC_ET_COMPANY },
  /* Read off the names the still-unlabelled rows bind (2026-12-10), each
   * kept only where the name alone says what the value is. Free text: the
   * same "name" / "search" words in more languages (nazev cs, nazwa pl, nev
   * hu, suchtext/suchbegriff de, zoekwoorden nl, txtpesquisa pt, descripcion
   * and denominacion es) and compound spellings; NDL's `anywhere=` index. */
  { "nazev", SC_ET_TEXT }, { "nazwa", SC_ET_TEXT }, { "nev", SC_ET_TEXT },
  { "suchtext", SC_ET_TEXT }, { "suchbegriff", SC_ET_TEXT },
  { "zoekwoorden", SC_ET_TEXT }, { "txtpesquisa", SC_ET_TEXT },
  { "descripcion", SC_ET_TEXT }, { "denominacion", SC_ET_TEXT },
  { "keywordsearch", SC_ET_TEXT }, { "searchname", SC_ET_TEXT },
  { "searchentity", SC_ET_TEXT }, { "filtersearchterm", SC_ET_TEXT },
  { "queryterm", SC_ET_TEXT }, { "searchqueries", SC_ET_TEXT },
  { "filterfulltext", SC_ET_TEXT }, { "patenttitle", SC_ET_TEXT },
  { "anywhere", SC_ET_TEXT },
  /* An organisation's name or registration number: nazevOrg (cs "název
   * organizace"), OBMENO (sk "obchodné meno", business name), estName
   * (establishment), nomeEntidade (pt), supplier_biin (KZ business id),
   * Business_Accounting_NO (TW unified business number), and the firm /
   * organisation fields of openFDA, PatentsView, INSEE, the LDA filings,
   * Open Payments and the Global Fund. */
  { "organizationname", SC_ET_COMPANY }, { "organisationname", SC_ET_COMPANY },
  { "nazevorg", SC_ET_COMPANY }, { "obmeno", SC_ET_COMPANY },
  { "estname", SC_ET_COMPANY }, { "nomeentidade", SC_ET_COMPANY },
  { "supplierbiin", SC_ET_COMPANY }, { "businessaccountingno", SC_ET_COMPANY },
  { "recallingfirm", SC_ET_COMPANY }, { "manufacturername", SC_ET_COMPANY },
  { "assigneeorganization", SC_ET_COMPANY },
  { "denominationunitelegale", SC_ET_COMPANY },
  { "clientname", SC_ET_COMPANY }, { "registrantname", SC_ET_COMPANY },
  { "teachinghospitalname", SC_ET_COMPANY },
  { "amgpomakingpaymentname", SC_ET_COMPANY },
  { "principalrecipientname", SC_ET_COMPANY },
  { "affiliation", SC_ET_COMPANY }, { "affil", SC_ET_COMPANY },
  { "ror", SC_ET_COMPANY }, { "rorid", SC_ET_COMPANY },
  /* A person: ORCID iD; Open Payments' physician_last_name; name_last. */
  { "orcid", SC_ET_PERSON }, { "physicianlastname", SC_ET_PERSON },
  { "namelast", SC_ET_PERSON },
  /* A place: a port's name; an Indian PIN code / post office. (Not
   * `rawaddr`: blockchain.info's raw wallet address.) */
  { "portname", SC_ET_PLACE }, { "pincode", SC_ET_PLACE },
  { "postoffice", SC_ET_PLACE },
};

static int is_entity_token(const char *t, size_t n) {
  static const char *const TOK[] = { "q", "Q", "qd", "qc", "qh", "qu", "ql",
                                     "qU", "qn", NULL };
  for (int i = 0; TOK[i]; i++)
    if (strlen(TOK[i]) == n && !strncmp(TOK[i], t, n)) return 1;
  return 0;
}

static void prov_add(char *prov, size_t cap, const char *what, const char *v) {
  char item[96];
  snprintf(item, sizeof item, "%s:%s", what, v);
  /* once each */
  const char *p = prov;
  size_t il = strlen(item);
  while ((p = strstr(p, item))) {
    if ((p == prov || p[-1] == ',') && (p[il] == 0 || p[il] == ',')) return;
    p += il;
  }
  size_t len = strlen(prov);
  snprintf(prov + len, cap - len, "%s%s", len ? "," : "", item);
}

/* The normalised name `{…}` at s[p] is bound to, into key (may be ""). */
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

/* ---- names behind quotes, operators and functions (2026-12-10) ----------
 * bound_name() reads `name={q}`, `/name/{q}` and `"name":"{Q}"`. Many query
 * languages put the token behind quotes or an operator instead; for those
 * the name is still in the template, only further back:
 *   field:%22{q}%22             Lucene / openFDA / Solr (last dotted part)
 *   name=%22{q}%22, '%{q}%'     quoted or wildcarded values
 *   %7B%22field%22%3A%22{q}     URL-encoded JSON
 *   field LIKE '%{q}%', UPPER(field) LIKE UPPER('%{q}%'), field eq {q}
 *   contains(field,'{q}'), suggest(field,"{q}"), substringof('{q}',field)
 *   search("{q}")               the function's own name
 *   conditions[0][property]=field&conditions[0][value]={q}   (DKAN)
 * The result is a NAME looked up in ET_PARAMS like any other; nothing is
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

/* `wallet`: the row's gate is a blockchain-address shape, so a parameter
 * named `address` is the wallet and not a place (2026-12-06: seven ETH/BTC
 * rows were labelled `place`, pivot sweep finding B). */
/* Append `key` to the comma list `b` once (bound names, for the router). */
static void bound_add(char *b, size_t cap, const char *key) {
  if (!b || !cap || !key[0]) return;
  size_t kl = strlen(key);
  for (const char *p = b; *p; ) {
    const char *e = strchr(p, ',');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == kl && !strncmp(p, key, kl)) return;
    p = e ? e + 1 : p + l;
  }
  size_t n = strlen(b);
  if (n + kl + 2 > cap) return;
  snprintf(b + n, cap - n, "%s%s", n ? "," : "", key);
}

static unsigned scan_template_x(const char *s, char *prov, size_t cap, int wallet,
                                char *bound, size_t bcap) {
  unsigned m = 0;
  if (!s) return 0;
  for (size_t i = 0; s[i]; i++) {
    if (s[i] != '{') continue;
    size_t j = i + 1;
    while (s[j] && s[j] != '}' && j - i < 16) j++;
    if (s[j] != '}' || !is_entity_token(s + i + 1, j - i - 1)) continue;
    char tok[8];
    snprintf(tok, sizeof tok, "%.*s", (int)(j - i - 1), s + i + 1);
    if (!strcmp(tok, "qh")) { m |= SC_ET_DOMAIN_IP; prov_add(prov, cap, "token", "qh"); }
    if (!strcmp(tok, "qu")) { m |= SC_ET_EMAIL; prov_add(prov, cap, "token", "qu"); }
    char key[48];
    for (int pass = 0; pass < 2; pass++) {
      if (pass == 0) bound_name(s, i, key, sizeof key);
      else bound_name_wrapped(s, i, j + 1, key, sizeof key);
      if (wallet && !strcmp(key, "address")) key[0] = 0;
      bound_add(bound, bcap, key);
      size_t t = 0;
      for (; key[0] && t < sizeof ET_PARAMS / sizeof *ET_PARAMS; t++)
        if (!strcmp(ET_PARAMS[t].name, key)) {
          m |= ET_PARAMS[t].bit;
          prov_add(prov, cap, "param", key);
          break;
        }
      if (key[0] && t < sizeof ET_PARAMS / sizeof *ET_PARAMS) break;
    }
    i = j;
  }
  return m;
}

static inline unsigned scan_template(const char *s, char *prov, size_t cap) {
  return scan_template_x(s, prov, cap, 0, NULL, 0);
}

static unsigned derive_entity_types(const source_def *d, char *prov, size_t cap,
                                    char *bound, size_t bcap) {
  prov[0] = 0;
  if (bound && bcap) bound[0] = 0;
  const hp_source *h = hp_spec_get(d->id);
  if (!h) return 0;                       /* hand-written: nothing declared */
  unsigned m = 0;
  switch (h->want) {
    case HP_DOMAIN: m |= SC_ET_DOMAIN_IP; prov_add(prov, cap, "want", "domain"); break;
    case HP_IP:     m |= SC_ET_DOMAIN_IP; prov_add(prov, cap, "want", "ip"); break;
    case HP_ASN:    m |= SC_ET_DOMAIN_IP; prov_add(prov, cap, "want", "asn"); break;
    case HP_EMAIL:  m |= SC_ET_EMAIL;     prov_add(prov, cap, "want", "email"); break;
    case HP_ICAO24: m |= SC_ET_AIRCRAFT;  prov_add(prov, cap, "want", "icao24"); break;
    default: break;          /* NUMERIC/HASH/ETH/BTC/ANY name no listed type */
  }
  int wallet = h->want == HP_ETH || h->want == HP_BTC;
  m |= scan_template_x(h->url, prov, cap, wallet, bound, bcap);
  m |= scan_template_x(h->post_body, prov, cap, wallet, bound, bcap);
  return m;
}

/* ---- the corpus ---------------------------------------------------------- */

/* Open-addressed count of sentence hashes. */
typedef struct { unsigned long long *k; int *c; size_t cap; } sc_counts;

/* The slot for `h`, or NULL when the table is full. The probe is bounded by
 * the capacity: the old loop had no bound and, with the table full, spun
 * forever inside pthread_once — every later caller blocked behind it. Key 0
 * marks an empty slot, so hash 0 is stored AND looked up as 1 (it was stored
 * as 1 but looked up as 0, which never matched). The table is sized from the
 * measured sentence total (build_cards), so NULL is a backstop. */
static int *count_slot(sc_counts *t, unsigned long long h) {
  if (!h) h = 1;
  size_t i = (size_t)(h ^ (h >> 29)) & (t->cap - 1);
  for (size_t probes = 0; probes < t->cap; probes++) {
    if (!t->k[i] || t->k[i] == h) {
      t->k[i] = h;
      return &t->c[i];
    }
    i = (i + 1) & (t->cap - 1);
  }
  return NULL;
}

static source_card *g_cards;
static int g_ncards;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void build_cards(void) {
  const source_def **all = registry_all();
  int n = registry_count();
  if (n <= 0) return;
  source_card *cards = calloc((size_t)n, sizeof *cards);
  char ***sents = calloc((size_t)n, sizeof *sents);
  const char ***terms = calloc((size_t)n, sizeof *terms);
  int *nsent = calloc((size_t)n, sizeof *nsent);
  sc_counts cnt = { NULL, NULL, 0 };
  if (!cards || !sents || !terms || !nsent) goto out;

  /* Pass 1a: clean every description. */
  size_t total_sent = 0;
  for (int i = 0; i < n; i++) {
    const source_def *d = all[i];
    const src_meta *m = d && d->id ? src_meta_get(d->id) : NULL;
    const char *desc = (m && m->description) ? m->description
                       : (d ? d->description : NULL);
    sents[i] = calloc(SC_MAX_SENT, sizeof **sents);
    terms[i] = calloc(SC_MAX_SENT, sizeof **terms);
    if (!sents[i] || !terms[i]) continue;
    nsent[i] = clean_sentences(desc, sents[i], terms[i]);
    total_sent += (size_t)nsent[i];
  }
  /* The count table holds at most total_sent distinct keys: sized to twice
   * that (load <= 0.5), so it cannot fill. */
  size_t want = 16;
  while (want < total_sent * 2) want <<= 1;
  cnt.cap = want;
  cnt.k = calloc(want, sizeof *cnt.k);
  cnt.c = calloc(want, sizeof *cnt.c);
  if (!cnt.k || !cnt.c) goto out;

  /* Pass 1b: count each distinct sentence once per source. */
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < nsent[i]; j++) {
      unsigned long long h = vecindex_hash(sents[i][j]);
      int seen_here = 0;
      for (int q = 0; q < j && !seen_here; q++) seen_here = !strcmp(sents[i][q], sents[i][j]);
      int *slot = seen_here ? NULL : count_slot(&cnt, h);
      if (slot) (*slot)++;
    }
  }

  /* Pass 2: the card. */
  for (int i = 0; i < n; i++) {
    const source_def *d = all[i];
    if (!d || !d->id) continue;
    const src_meta *m = src_meta_get(d->id);
    const char *nm = (m && m->name && *m->name) ? m->name
                     : (d->name && *d->name ? d->name : NULL);
    const char *alias = service_alias_for(d->id);
    int keep_all = 1;               /* every sentence frequent: keep them all */
    for (int j = 0; j < nsent[i]; j++) {
      int *slot = count_slot(&cnt, vecindex_hash(sents[i][j]));
      if (!slot || *slot < SC_FREQ_MIN) keep_all = 0;
    }
    size_t cap = strlen(d->id) + (nm ? strlen(nm) : 0) + 32 +
                 (alias ? strlen(alias) + 24 : 0);
    for (int j = 0; j < nsent[i]; j++) cap += strlen(sents[i][j]) + 5;
    char *t = malloc(cap);
    if (!t) continue;
    size_t len = (size_t)snprintf(t, cap, "%s", d->id);
    if (nm && strcmp(nm, d->id)) {
      size_t nl = strlen(nm);
      while (nl && (nm[nl - 1] == '.' || nm[nl - 1] == ' ')) nl--;
      len = sc_app(t, cap, len, ": %.*s.", (int)nl, nm);
    } else {
      len = sc_app(t, cap, len, ".");
    }
    for (int j = 0; j < nsent[i]; j++) {
      { int *slot = count_slot(&cnt, vecindex_hash(sents[i][j]));
        /* An uncounted sentence (no slot) is kept: dropping text on a
         * failed count would be a silent cut. */
        if (!keep_all && slot && *slot >= SC_FREQ_MIN) continue; }
      len = sc_app(t, cap, len, " %s%s", sents[i][j],
                              terms[i][j][0] ? terms[i][j] : ".");
    }
    if (alias) len = sc_app(t, cap, len, "\nAlso asked as: %s.", alias);
    cards[i].def = d;
    cards[i].kind = source_kind_of(d);
    cards[i].category = (m && m->category) ? m->category
                        : (d->category ? d->category : "investigation");
    cards[i].text = t;
    cards[i].hash = vecindex_hash(t);
    if (cards[i].kind == SC_KIND_PIVOT) {
      char prov[512], bound[256];
      cards[i].entity_types = derive_entity_types(d, prov, sizeof prov,
                                                  bound, sizeof bound);
      if (bound[0]) cards[i].bound_params = strdup(bound);
      /* What the source DECLARES (source_def.accepts) adds to what its row
       * says. A name this file does not define is reported and ignored —
       * never mapped to a guess. */
      /* The definition's own `accepts`, else the evidence table for
       * hand-written pivots (core/source_accepts.c). */
      const char *acc = (d->accepts && *d->accepts) ? d->accepts
                                                    : source_accepts_for(d->id);
      if (acc && *acc) {
        long dm = source_entity_types_parse(acc);
        if (dm < 0) {
          fprintf(stderr, "[card] %s: accepts \"%s\" names an unknown entity "
                          "type — ignored\n", d->id, acc);
        } else if (dm) {
          cards[i].entity_types |= (unsigned)dm;
          prov_add(prov, sizeof prov, "declared", acc);
        }
      }
      if (cards[i].entity_types) cards[i].entity_provenance = strdup(prov);
    }
  }
  g_cards = cards;
  g_ncards = n;
  cards = NULL;
out:
  for (int i = 0; sents && i < n; i++) {
    for (int j = 0; nsent && j < nsent[i]; j++) free(sents[i][j]);
    free(sents[i]);
    if (terms) free((void *)terms[i]);
  }
  free(sents); free((void *)terms); free(nsent);
  free(cnt.k); free(cnt.c);
  free(cards);
}

int source_cards_all(const source_card **out) {
  pthread_once(&g_once, build_cards);
  if (out) *out = g_cards;
  return g_cards ? g_ncards : 0;
}

const source_card *source_card_get(const char *id) {
  const source_card *c = NULL;
  int n = source_cards_all(&c);
  int i = id ? registry_index(id) : -1;
  if (!c || i < 0 || i >= n || !c[i].text) return NULL;
  return &c[i];
}
