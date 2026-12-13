/* core/localgeo.h — the engine's LOCAL, offline forward geocoder.
 *
 * Why: the coverage audit (docs/layer-coverage-audit-2026-12-09.md) found
 * ~5.8 M stored rows that carry an address or place name and no coordinate.
 * The only forward geocoder was the online Nominatim -> Photon -> GSI cascade
 * (core/geoproxyapi.c), budgeted at 25 lookups / 5 min: about two years for
 * that backlog. This answers from open datasets held on local disk instead.
 *
 * DATA (fetched by the `localgeo-datasets` _maint pod, never in git; see
 * docs/local-geocoder.md for licences, sizes and where they are stored):
 *   geonames          GeoNames allCountries: every populated place (class P)
 *                     and administrative division (class A), with its
 *                     alternate names; countryInfo, admin1/admin2 code names.
 *   geonames-postal   GeoNames postal codes (allCountries + the full GB, NL,
 *                     CA files).
 *   mlit-isj-b        MLIT 位置参照情報 大字・町丁目レベル (one point per 町字).
 *   mlit-isj-a        MLIT 位置参照情報 街区レベル (one point per 街区 / 地番).
 * The index is its own SQLite file (JO_LOCALGEO_DB, default
 * <dir of JO_DB>/localgeo/localgeo.db), opened read-only, never the main DB.
 *
 * PRECISION — what the returned POINT stands for, not what the input said:
 *   address   a single address point                (no dataset gives this yet)
 *   block     a 街区 / 地番 point (MLIT ISJ a)
 *   town      a 町字 / 大字・丁目 point (MLIT ISJ b)
 *   city      a populated place or municipality point (GeoNames P, ADM3-5)
 *   postcode  a postal-code point (GeoNames postal)
 *   admin     a county / district / prefecture point (GeoNames ADM1-2)
 *   country   a country point — returned to the SEARCH box only; a row is
 *             never placed at a country (see localgeo_lookup()).
 *
 * STRICTNESS. Row placement (localgeo_lookup) needs ONE answer: a name that
 * matches places more than 25 km apart with nothing to choose between them is
 * `ambiguous` and refused; a postcode and a locality that disagree by more
 * than 50 km are a `conflict` and refused; a locality whose country is not
 * established (a country field, the source host's country-code TLD, a country
 * tag on the row, or a postcode + locality pair that agree in exactly one
 * country) is `no_country` and refused. The search box (localgeo_search) may
 * return several ranked candidates — a person picks. */
#ifndef JO_LOCALGEO_H
#define JO_LOCALGEO_H
#include "../third_party/cJSON.h"
#include <stddef.h>

typedef enum {
  LG_P_NONE = 0, LG_P_COUNTRY, LG_P_ADMIN, LG_P_POSTCODE, LG_P_CITY,
  LG_P_TOWN, LG_P_BLOCK, LG_P_ADDRESS
} lg_precision;

/* lookup outcome */
enum {
  LG_OK = 1, LG_MISS = 0, LG_AMBIGUOUS = -1, LG_CONFLICT = -2,
  LG_NO_COUNTRY = -3, LG_NO_INDEX = -4, LG_NO_FIELDS = -5,
  LG_OWNER_ADDRESS = -6,     /* only an owner's mailing address in a GIS record */
  LG_SOURCE_REFUSED = -7     /* this source's address fields failed the check */
};

typedef struct {
  char cc[3];             /* ISO alpha-2, "" unknown                       */
  char cc_basis[64];      /* "field:country" | "host-tld:.fr" | "tag:usa"  */
  char admin1[96], admin2[96], locality[160], postcode[32], insee[16];
  char text[384];         /* a one-line address (JP, or "City, ST 12345") */
  char fields[300];       /* the record keys the values came from          */
  char group[32];         /* the address group used ("site", "phy", "")    */
  char refusal[24];       /* set when the fields were seen and refused:
                           * "owner_address"                               */
} lg_query;

typedef struct {
  double lat, lon;
  lg_precision precision;
  char cc[3];
  char dataset[24];       /* geonames | geonames-postal | mlit-isj-a | -b */
  char matched[256];      /* what matched, human-readable                  */
  char kind[16];          /* search: place | postcode | town | block | ... */
  long pop;               /* search ranking                                */
  int candidates;         /* how many index entries the input matched      */
} lg_hit;

const char *localgeo_precision_name(lg_precision p);
const char *localgeo_status_name(int status);

/* Path of the index file (JO_LOCALGEO_DB or the default). Static storage. */
const char *localgeo_db_path(void);
/* The directory the dataset pod downloads into and builds in. */
const char *localgeo_dir(void);

/* 1 when an index file exists and opens. Cheap after the first call. */
int localgeo_available(void);
/* Drop this thread's cached handle (the builder swapped the file). Readers
 * also notice a swap by themselves within 30 s. */
void localgeo_reopen(void);
/* Test hook: use `path` instead of JO_LOCALGEO_DB from now on (NULL resets). */
void localgeo_set_path(const char *path);

/* ── normalisation (exposed for tests) ─────────────────────────────────── */
/* Latin / generic: fold diacritics and full-width ASCII, lower-case, punctuation
 * to single spaces, st->saint, ste->sainte, mt->mount, ft->fort. */
void lg_norm_latin(const char *in, char *out, size_t cap);
/* Japanese: full-width ASCII to ASCII, spaces removed, ヶ/ヵ/が -> ケ, ノ -> の,
 * 大字/字 markers dropped, kanji numerals before 丁目/番/号 and 「N丁目」
 * written as arabic numbers, every dash spelling as '-'. */
void lg_norm_jp(const char *in, char *out, size_t cap);
/* the index key of a name: lg_norm_jp when it holds kana/kanji, else latin */
void lg_key(const char *in, char *out, size_t cap);
/* 1 when the UTF-8 string holds hiragana, katakana or CJK ideographs */
int lg_has_cjk(const char *s);
/* kanji numeral run ("二十三", "百五") -> value, *used = bytes consumed;
 * -1 when `s` does not start with one */
long lg_kanji_num(const char *s, size_t *used);

/* Split a Japanese address into the parts the index can match. Pure string
 * work: pref is the leading 都道府県 when present; rest is everything after
 * it, normalised. Returns 1 when a prefecture was found. */
int lg_jp_split_pref(const char *addr, char *pref, size_t pcap,
                     char *rest, size_t rcap);

/* ── row placement ─────────────────────────────────────────────────────── */
/* Build a query from a record's FLATTENED properties. `tags_json` (the row's
 * tags array) and `endpoint` (its request URL, or the source's URL) are the
 * country evidence when no country field exists. `record_type` decides
 * whether a mailing-address group may stand for the record (never for a GIS
 * feature, parcel or address point: there it is the owner's mailbox). Owner,
 * taxpayer and deed addresses are never used. Returns 1 when the record has
 * something to look up. */
int localgeo_query_from_props(const cJSON *flat, const char *tags_json,
                              const char *record_type, const char *endpoint,
                              lg_query *q);

/* Strict single answer for a row. Returns LG_OK and fills `out`, or one of
 * the refusal codes above. Never returns a country-precision hit. */
int localgeo_lookup(const lg_query *q, lg_hit *out);

/* ── search box ────────────────────────────────────────────────────────── */
/* Ranked candidates for free text ("Portland, OR", "東京都千代田区永田町1-7",
 * "75001", "Lyon France"). Returns the number written to `hits` (<= max). */
int localgeo_search(const char *text, lg_hit *hits, int max);

/* The /api/geocode body for `q` from the local index alone, in the shape
 * geoproxy_geocode_forward() returns ({"results":[...],"provider":...});
 * NULL when the index is unavailable or nothing matched. Each hit carries
 * precision and dataset. Caller frees. */
char *localgeo_search_json(const char *q);

/* ── the shared placement step (ingest hook + backfill pod) ────────────── */
typedef struct {
  double lat, lon;
  const char *geom_source;    /* "record-crs" | "localgeo" */
  char *props;                /* NEW properties JSON with the geo_* keys (caller frees) */
  int status;                 /* LG_OK or the refusal code */
  lg_precision precision;     /* LG_P_NONE for a record-carried point */
} lg_place;

/* Place one record that has NO coordinate: first the point its own geometry
 * carries in a CRS the request declared (core/recgeo.h), then the local
 * geocoder. `props_json` is the stored properties (flattened, hpengine shape,
 * or nested — nested objects are flattened here for reading only).
 * `fallback_url` is used as the endpoint when the properties name none.
 * Returns 1 with `out` filled when placed. Returns 0 when not placed;
 * out->status then says why (LG_NO_FIELDS when there was nothing to try).
 * `source_id` (may be NULL) is checked against the refused set below: such a
 * source still gets its record-carried points, never a geocode. */
int localgeo_place_record(const char *props_json, const char *tags_json,
                          const char *record_type, const char *source_id,
                          const char *fallback_url, lg_place *out);

/* THE PER-SOURCE ADDRESS CHECK. A row that carries its own point AND address
 * fields is a ground truth for those fields: localgeo_check_pair() places it
 * both ways and returns 1 with the distance between the two. The backfill pod
 * runs it over a source's first pending rows and, when the address lands more
 * than 50 km from the record's own point on more than 5% of at least 20 pairs,
 * marks the source refused: its address fields do not describe where its
 * records are (an owner's mailbox, a head office), so none of its rows is
 * geocoded — by the backfill or on ingest. In-process set; the pod reloads it
 * from localgeo_backfill.detail on every run. */
int localgeo_check_pair(const char *props_json, const char *tags_json,
                        const char *record_type, const char *fallback_url,
                        double *km);
void localgeo_set_source_refused(const char *source_id, int refused);
int localgeo_source_refused(const char *source_id);

/* Ingest switch: JO_LOCALGEO_INGEST (default 1). 0 disables the sink hook. */
int localgeo_ingest_enabled(void);

#endif
