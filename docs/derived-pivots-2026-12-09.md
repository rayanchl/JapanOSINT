# Derived pivots (2026-12-09)

A scheduled row reads a collection on a timer and cannot be asked about an
entity. When its upstream is a platform with a search parameter, the same URL
with that parameter set to the entity answers "what does this source hold
about X" on demand, before the scheduler has fetched it, or when the stored
slice is not the whole collection. That is a **derived pivot**.

## One rule, three readers

`lib/derive_pivot.{c,h}` maps a row URL to a platform family and a template
carrying `{q}`. The rule is read in three places:

* `core/osint_dispatch.c`: a scheduled hp row whose family is **enabled** is
  accepted as an entity pivot, by exact id only (the near-name resolver stays
  pivot-only). It then runs through `hp_run_derived_set()`, which gives
  `hp_run` a temporary copy of the row: the URL becomes the template; there is
  no `page_resume`, no date window and no `index_url`; and the row's own id,
  keys and title rules are kept unless the derived endpoint answers in a
  different envelope.
* `./bin/japanosint --list-urls` prints `derive_family`, `derive_enabled` and
  `derived` for every row.
* `tools/audit_pivot_capability.py` measures what `--list-urls` printed. It
  used to carry its own copy of the rules (rule 4c).

## What enabled a family

A platform rule is a claim about the platform, and rule 4d says an upstream
may accept a filter and ignore it. So a family is enabled only after a
measurement: `audit_pivot_capability.py probe`, one row per host, up to 12 per
family. Each sampled row was asked three things:

* its own URL;
* the derived URL with a word taken from that answer;
* the derived URL with `zqxjvkwpfh`, a word that cannot exist.

| family | honoured | ignored | other readings | enabled |
| --- | ---: | ---: | --- | --- |
| ckan-datastore | 7 | 0 | 2 base failed, 2 real word empty, 1 no word | yes |
| ckan-package-search | 11 | 0 | 1 real word empty | yes |
| ckan-package-list (re-pointed to package_search) | 4 | 0 | 7 base failed, 1 uncountable | yes |
| ods-records | 8 | 0 | 1 base failed, 3 no word | yes |
| ods-catalog | 10 | 0 | 2 real word empty | yes |
| ods-v1 | 4 | 0 | | yes |
| socrata-resource (`$q`) | 8 | 0 | 2 base failed, 2 no word | yes |
| wp-rest (`search=`) | 9 | 0 | 3 real word empty | yes |
| wp-feed (`/?s=…&feed=rss2`) | 11 | 0 | 1 real word empty | yes |
| mediawiki (`list=search`) | 5 | 0 | 1 no word, 2 uncountable | yes |
| jps-cross (`keyword=`) | 1 | 0 | one host serves the family | yes |
| blogger | 8 | **2** | | **no** |
| frozen-query (a literal search value in the URL) | 4 | **1** | 1 refused, 4 uncountable | **no** |
| govuk-org-atom | 1 | 0 | answers JSON where the row reads Atom | **no** |

A disabled family still prints its template, so the audit can re-measure it.
Nothing runs it.

**58,869 scheduled hp rows** are derivable on an enabled family. Another
5,845 are derivable on a family that is not enabled, or are rows of another
engine (VJSON, VRSS), which cannot run a derived URL.

## Engine readings after the change

Each row below was dispatched with a real word and with the impossible word,
with `JO_PAGE_MAX=2` set as a brake:

| row | family | real word | impossible |
| --- | --- | --- | --- |
| us-fmcsa-carrier-census | socrata-resource | SCHNEIDER → 200 (truncated at 2 pages; `legal_name: SCHNEIDER NATL` …) | 0 |
| CERT_PY_WP_POSTS | wp-rest | ransomware → 52 | 0 |
| wikidata-backlinks | mediawiki | Tokyo → 500 | 0 |
| au-asic-banned-disqualified-organisations | ckan-datastore | PTY → 15 | 0 |
| bh-national-exports-2025 | ods-records | China → 135 | 0 |

## Limits

* The family verdict comes from a sample. A single row on an enabled family
  can still ignore its filter. The dispatcher's run-time relevance check
  (`core/relevance.c`) is what reads each answer.
* Records a derived run stores carry the row's own uid, so a record the
  scheduler later fetches updates the same row. On `mediawiki` and
  `ckan-package-list` the envelope changes and the uid uses the search
  answer's own id (`pageid`, `id`).
* **Not wired into the pipeline yet.** The LLM's menu still lists real pivots
  only. Routing a question to derived pivots through `service_vec` (stored
  records of the source first, the live query second) is the next step.
* The inverse question, whether a pivot's collection could be read whole,
  is answered by the same tool: 78 candidates, plus 156 pivots on hosts that
  are already scheduled. Nothing was changed on that reading.
