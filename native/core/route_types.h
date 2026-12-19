/* core/route_types.h — what can be decided about a search without a model.
 *
 * WHY THIS EXISTS. The phase-1 menu was the 60 pivots nearest the RAW QUERY
 * by hybrid retrieval, and the model's entities went from its JSON straight
 * to dispatch. Both are fine for a sentence ("who owns example.org") and both
 * fail for what a search box mostly receives, a bare entity: the similarity
 * of "8.8.8.8" to a paragraph of English is noise. What that measured, before
 * and after, is in docs/routing-eval-2026-12-04.md.
 *
 * The type of a bare entity is not a semantic question. It is decidable from
 * the characters, and for some pivots what they take is declared. This module
 * holds the three deterministic facts the pipeline uses:
 *
 *   1. SHAPE: what type a value is by its characters alone (route_shape_type),
 *      and which types a whole query shows (route_query_types).
 *   2. LABELS: which types a pivot takes (route_pivot_types), from — in this
 *      order of authority — a hand table for the hand-written pivots, each
 *      row restating what that pivot's own description says it takes, then
 *      hpengine's own `want` gate, the parameter name its entity token is
 *      bound to, and the source's declared accepts.
 *   3. GROUNDING: whether a value occurs in a text (route_value_in_text).
 *
 * ONE VOCABULARY (2026-12-13, owner's decision). The card's coarse mask
 * (core/source_card.h SC_ET_*) folds domain, IP, ASN, URL and prefix into one
 * `domain_ip` bit and has no bit for a hash, a CVE, a MAC or a username, so
 * it cannot route. Until 2026-12-13 it was ALSO a second, independent source
 * of truth with its own parameter-name table, and a name added to one table
 * labelled a row in that system only. Now this module holds the one table
 * (RT_PARAMS, every name the card's table knew folded in), reads declared
 * accepts (route_accepts_parse, the card's old words kept as aliases), and
 * the card's mask is DERIVED from the label here by route_card_bits(). The
 * procedure for changing a name or a label: docs/rules/entity-types.md.
 *
 * WHAT IS NOT CLAIMED. 1,934 of 2,231 pivots stayed UNLABELLED here when
 * this was written; core/route_labels.def (2026-12-06) labelled 587 more of
 * them from their rows, so 1,347 remain (a `?q={q}` row nobody read, a
 * hand-written collector not in the table). They are never
 * guessed at: an unlabelled pivot is not offered by type and is never refused
 * by type. And a name has no shape: a short run of plain words is GUESSED to
 * be a person/company/username, flagged as a guess, and given less of the
 * menu. */
#ifndef JO_ROUTE_TYPES_H
#define JO_ROUTE_TYPES_H

#include <stddef.h>

/* The analysis schema's type names (grammars/osint_analysis.schema.json),
 * the ones a shape or a label can speak for. */
enum {
  RT_IP = 1u << 0,
  RT_DOMAIN = 1u << 1,
  RT_URL = 1u << 2,
  RT_EMAIL = 1u << 3,
  RT_PHONE = 1u << 4,
  RT_ASN = 1u << 5,
  RT_SUBNET = 1u << 6,
  RT_HASH = 1u << 7,
  RT_CVE = 1u << 8,
  RT_MAC = 1u << 9,
  RT_COORDINATES = 1u << 10,
  RT_CRYPTO = 1u << 11,
  RT_PERSON = 1u << 12,
  RT_COMPANY = 1u << 13,
  RT_USERNAME = 1u << 14,
  RT_ADDRESS = 1u << 15,
  RT_VESSEL = 1u << 16,
  RT_FLIGHT = 1u << 17,
  /* Added 2026-12-06 (docs/pivot-repair-2026-12-06.md) for what the hpengine
   * rows take and the nine above cannot say. None has a shape, so a query is
   * never typed as one of them and the menu is unchanged; what they buy is a
   * pivot that is NOT refusable-by-default any more — a row labelled only
   * `tax_id` is refused for an IP address — and a right sample for the sweep.
   *   tax_id      an organisation's registration, tax or VAT number (CNPJ,
   *               KRS, IČO, org.nr, 法人番号, CIK, LEI…) — the analysis
   *               schema's own name for it
   *   vehicle     a VIN, a make, a plate — the schema's name
   *   document    a publication identifier: DOI, ISBN, ISSN, arXiv, PMID
   *   package     a software package, module, crate, image or repository
   *   security    a traded security: ISIN, ticker, CUSIP
   *   date        a calendar date, month or year, in the row's own format
   *   country     a country or region code (ISO 3166, a bidding zone)
   *   identifier  the source's OWN record id — a case, dataset, station,
   *               decision, series or request number — meaningful to that
   *               source only; never offered by type, refusable for a shape */
  RT_TAX_ID = 1u << 18,
  RT_VEHICLE = 1u << 19,
  RT_DOCUMENT = 1u << 20,
  RT_PACKAGE = 1u << 21,
  RT_SECURITY = 1u << 22,
  RT_DATE = 1u << 23,
  RT_COUNTRY = 1u << 24,
  RT_IDENTIFIER = 1u << 25,
  RT_COUNT = 26
};
/* "ip", "domain", … for bit index i; NULL past the end. */
const char *route_type_name(int bit);
/* The bit for a type name (case-insensitive); 0 for a name with no bit. */
unsigned route_type_bit(const char *name);

/* The type `value` has BY SHAPE — "email", "ip", "subnet", "asn", "cve",
 * "hash", "crypto", "url", "mac", "coordinates", "domain", "phone" — or NULL
 * when it has none and its type is a matter of judgement (a name, a word).
 * Leading and trailing blanks are ignored. The string is static. */
const char *route_shape_type(const char *value);

/* 1 for a shape that settles the type whatever a model said: email, ip, cve,
 * asn, subnet, mac, coordinates. NOT domain or url (`john.smith` is a valid
 * hostname and a perfectly good username), not hash, crypto or phone. */
int route_shape_authoritative(const char *shape);

#define ROUTE_QTYPES_MAX 6
typedef struct {
  const char *types[ROUTE_QTYPES_MAX];   /* static strings, schema vocabulary */
  int count;
  int bare;       /* the query IS the entity, not an entity in a sentence */
  int guessed;    /* no shape anywhere: "a few plain words", taken as a name */
} route_query;

/* Which entity types the raw query shows. The whole query first ("+81 3 1234
 * 5678" and "35.68, 139.76" are one entity each and stop being one when split
 * on spaces), then each token. No shape and one to four plain words with no
 * function word among them: a name (guessed). Never fails; count == 0 means
 * "nothing to say", and the caller routes by similarity alone. */
void route_query_types(const char *query, route_query *out);

/* 1 when `value` occurs in `text`, both lower-cased with whitespace, '-',
 * '(' and ')' removed — the separators a model tidies. So "+14155550132" is
 * found in "+1 (415) 555-0132", a hostname is found inside a URL, and an
 * invented value is not found at all. */
int route_value_in_text(const char *value, const char *text);

/* The types pivot `id` takes (RT_* mask; 0 = unlabelled). *primary (may be
 * NULL) gets the subset the pivot is FOR, as opposed to merely accepts.
 * *any (may be NULL) is 1 for a free-text pivot that takes whatever it is
 * given (a news or paste search): labelled, never refusable. */
unsigned route_pivot_types(const char *id, unsigned *primary, int *any);

/* May `value`, of schema type `type`, be dispatched to pivot `id`?
 *    1  yes — the pivot is labelled for it (or takes anything)
 *    0  no  — hpengine's own gate would skip it, or the pivot is labelled
 *             and not for this type; `why` (may be NULL) says which
 *   -1  not judged — the pivot is unlabelled, or `type` has no bit
 * A URL is accepted wherever a domain is and the reverse: a URL names a
 * host, and refusing the pair would be this table second-guessing a
 * collector that reduces one to the other. */
int route_pivot_accepts(const char *id, const char *type, const char *value,
                        char *why, size_t why_cap);

/* The pivots labelled for `type`, in a STABLE order that does not depend on
 * any query: those it is primary for first (the hand table's order — the
 * canonical service first — then hpengine rows in registry order), then
 * those that merely accept it. Free-text pivots are listed only for a type
 * their row names. Returns the count; *out is malloc'd (free it; the strings
 * are the registry's), and *n_primary (may be NULL) is how many of the
 * leading ids are primary. */
int route_pivots_for(const char *type, const char ***out, int *n_primary);

/* How many pivots carry a label; *n_table = hand-table rows that resolved,
 * *n_pivots = registered entity pivots. For the test that pins the coverage
 * this header states. */
int route_labelled_count(int *n_table, int *n_pivots);

/* The hand table, for the test that checks every id against the registry:
 * row i's id (NULL past the end) and its type string. */
const char *route_table_row(int i, const char **types);

/* FOR COLLECTORS THAT READ THE DIGITS OF WHATEVER THEY ARE GIVEN (2026-12-06).
 * A tax-id, postcode or CWE pivot that strips a value to its digits will
 * answer for ANY value with digits in it: the first pivot sweep asked
 * RO_ANAF_VAT about 8.8.8.8 and got the Romanian company with CUI 8888, and
 * CH_POSTAL Swiss postcode 8888. Both functions are about the value alone.
 *
 * route_shape_foreign: the shape name when `value` has a shape that settles
 * another type — the authoritative ones (email, ip, cve, asn, subnet, mac,
 * coordinates) plus hash, crypto, url and domain — else NULL. NOT phone: a
 * dashed tax number ("123-456-32-18") is phone-shaped, so phone never
 * refuses.
 *
 * route_digits_exact: 1 when `value` is exactly `n` digits, allowing blanks
 * and dashes between them and one leading alphabetic country prefix of up to
 * three letters ("D-10115", "CH 8001", "RO18547290"); the digits go to out.
 * Anything else — a dot, a comma, a letter after the prefix — is 0. */
const char *route_shape_foreign(const char *value);
int route_digits_exact(const char *value, int n, char *out, size_t cap);

/* A real, public value pivot `id` takes, read off its own documentation or
 * registry (core/route_labels.def says where each came from), or NULL when
 * the table gives none and the type's own sample serves. For the pivot sweep
 * (`--list-pivots` prints it); never used to answer a search. */
const char *route_pivot_sample(const char *id);

/* "ip,domain|url" — the pivot's label in the hand table's own notation
 * (primary|accepted, `*` = free text), written into buf; "" = unlabelled. */
const char *route_pivot_label(const char *id, char *buf, size_t cap);

/* ---- the one vocabulary (2026-12-13) --------------------------------------
 * route_card_bits: THE mapping from a router label (RT_* mask, `*` flag) to
 * the card's coarse SC_ET_* mask. ip/domain/url/asn/subnet → domain_ip;
 * company/tax_id → company; address/coordinates → place; flight → aircraft;
 * person, email, phone, vessel, document → themselves; `*` → text; every
 * other type → no bit. Nothing else may translate between the two.
 *
 * route_pivot_card: route_card_bits() of pivot `id`'s label — what the card
 * stores — and (prov may be NULL) the facts the label came from; 0 and NULL
 * for a non-pivot or a pivot with no coarse type.
 *
 * route_accepts_parse: a declared accepts list ("person,company,text",
 * "ip,asn", "tax_id") in the router vocabulary; the card's old words are
 * aliases (domain_ip → domain,ip; place → address; aircraft → flight;
 * text → `*`). 0, or -1 on a word neither knows.
 *
 * route_scan_template: the RT_* types an hpengine url/body template's entity
 * tokens say — the name each `{q}` is bound to (also behind quotes,
 * operators and functions), looked up in the one parameter table, plus the
 * {qh}/{qu} token shapes. *text (may be NULL) is set when a name is a
 * free-text search word. `wallet`: the row's gate is a blockchain address,
 * so `address=` is the wallet. Facts are appended to prov ("param:imo").
 *
 * route_param_row: the parameter table's row i (0 past the end), for tests. */
unsigned route_card_bits(unsigned rt, int any);
unsigned route_pivot_card(const char *id, const char **prov);
int route_accepts_parse(const char *list, unsigned *types, int *any);
unsigned route_scan_template(const char *tmpl, int wallet, int *text,
                             char *prov, size_t cap);
int route_param_row(int i, const char **name, unsigned *bits, int *text);

#endif
