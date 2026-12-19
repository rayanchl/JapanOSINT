/* derive_pivot.h — a scheduled row's own URL, turned into an entity search.
 *
 * A scheduled row reads a collection on a timer. When its upstream is a
 * platform with a search parameter (CKAN, OpenDataSoft, Socrata, WordPress,
 * MediaWiki, Japan Search), the same endpoint can answer "what does this
 * source hold about X" on demand, before the scheduler has fetched it or when
 * the stored slice is not the whole collection. That is a DERIVED PIVOT.
 *
 * The family rule is a claim about the PLATFORM, and rule 4d says an upstream
 * may accept a filter and ignore it. So a family is ENABLED only once it has
 * been measured: tools/audit_pivot_capability.py asks a sample of rows, one
 * per host, for a word taken from their own answer and for a word that cannot
 * exist. Measured 2026-12-09 (docs/derived-pivots-2026-12-09.md). A family
 * recognised but not enabled still yields its template, so the tool can
 * measure it; nothing runs it.
 *
 * ONE copy of the rule: the engine reads it, `--list-urls` prints it, and the
 * audit tool measures what `--list-urls` printed (CLAUDE.md rule 4c). */
#ifndef JO_DERIVE_PIVOT_H
#define JO_DERIVE_PIVOT_H
#include <stddef.h>

typedef struct {
  const char *family;      /* static; NULL when the URL is no known platform */
  int enabled;             /* family measured as honouring its filter        */
  /* The derived endpoint can answer in a different envelope from the row's
   * own (package_list → package_search, recentchanges → list=search). NULL
   * keeps the row's value. */
  const char *array_path, *id_keys, *title_keys;
  /* The derived endpoint's OWN paging when it differs from the row's: the
   * row's page_param means nothing to package_search or list=search, and
   * without these the derived run read one page (rows=100 / srlimit=500) as
   * the whole answer. page_param NULL keeps the row's; when set it is an
   * OFFSET parameter advanced by page_size (hpengine's page_size rule). */
  const char *page_param;
  int page_size;
} derive_info;

/* Writes the derived URL TEMPLATE ({q} = the entity, URL-encoded) to `out`
 * and returns its length; returns 0 when no template can be made (unknown
 * platform, a platform with no search parameter, or a shape this rule
 * refuses). `di` is always filled. A POST row (`is_post`) is never derived:
 * its search would have to go in the body. */
size_t derive_pivot_url(const char *url, int is_post, char *out, size_t cap,
                        derive_info *di);

#endif
