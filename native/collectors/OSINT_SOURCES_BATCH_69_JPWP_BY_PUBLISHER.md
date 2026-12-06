# Batch 69 — the staged Japanese WordPress collections, re-beated by publisher

Registry 108,722 → **110,378** (`make source-count`, both floors re-recorded):
+1,656 rows in nine tables `collectors/pivot/table/hp3b69_*.c`. Every row was
run through the engine on 2026-11-29 (`audit_registry_emit.py`,
`JO_PAGE_MAX=3`): 1,656 of 1,656 OK, 106,732 emitted / 106,948 stored in that
three-page pass. Readings: `docs/verified-sources-batch69.tsv`; rejects:
`docs/rejected-sources-batch69.tsv`.

## Where the rows come from

Batch 57 measured 2,094 WordPress REST collections on 510 Japanese hosts and
held them back in `docs/staging-sources-batch57.jpwp{media,corp}.txt`, because
those two beats were grouped by HOST SUFFIX, not by what the publisher is.
This batch reads each host's own homepage and classifies it by what the site
says it is (`tools/classify_staged_hosts.py`,
`docs/batch69-host-classes.tsv`): the `<title>` / site name first, then the
JPRS-attested domain type (only a company holds `.co.jp`, only a school
`.ed.jp`), then the meta description. A host none of those classifies was
staged, never given a guessed beat — and on 2026-12-01 those 382 rows (97
hosts) were read BY HAND from each site's own WordPress name and homepage
title (`hp3b69_jpstaged.c`, the hand rows in `docs/batch69-host-classes.tsv`):
346 registered, each row naming its publisher's batch-69 collector, 74 of them
under the residue collector `hp3b69_jpother` where the host names a body but
not its type; 36 dropped (8 taken-over or spam domains, 3 shops, 6 placeholder
`posts` collections — `docs/rejected-sources-batch69.tsv`). Engine reading the
same day: 334 store records (23,484 stored), 15 on three hosts failed twice
and are kept marked down (`docs/down-sources.tsv`, rule 1b). The staging file
is gone because nothing is staged. The "media" beat of batch 57 turned out to be mostly museums and
hospitals.

| table | rows | publisher class | group |
|---|---|---|---|
| `hp3b69_jpculture.c` | 753 | museums, galleries, aquariums, halls | Culture |
| `hp3b69_jpheal.c` | 451 | hospitals, clinics, care providers | Health |
| `hp3b69_jplib.c` | 129 | public libraries | Culture |
| `hp3b69_jpcorp.c` | 92 | companies (airport operators, makers, regional firms) | Corporate |
| `hp3b69_jpgov.c` | 80 | towns and villages | Government |
| `hp3b69_jptourism.c` | 74 | tourism associations and visitor sites | Culture |
| `hp3b69_jpacad.c` | 39 | universities and research institutes | Science |
| `hp3b69_jpmedia.c` | 29 | community radio and local media | Media |
| `hp3b69_jpschool.c` | 9 | schools and boards of education | Education |

## What was rejected (56 of 1,712 candidates)

* **29 failed the engine twice** (404/401/403/503, or a collection that now
  holds nothing). One reading each a month ago had passed them.
* **24 `posts` collections hold only WordPress's default "Hello world!" post.**
  The collection answers, parses and stores one record, so every gate is green;
  `tools/wp_title_scan.py` reads the titles. The host's other collections
  (news, events, exhibitions) are kept.
* **3 rows on `japan-ukiyoe-museum.com`**: its post titles are slot-machine
  spam ("Binding Of Isaac New Slot Machine Australia"). An injected site under
  a museum's name; no record count shows it.

The scan's other hit is a false positive and is kept: a band called SEX
MACHINEGUNS played a museum's festival.

## Things to know

* The rows carry `interval=21600` as authored; the system-wide cadence policy
  is what runs.
* 326 of the staged rows are WordPress `users` collections (public author
  display names), as in batch 57's registered beats.
* Pools B and C of this batch (prefectural sites; worldwide hosts) are
  measured separately and are not in this count.

## Pools B and C (2026-11-29): 356 more rows, batch total 2,012

Two discovery passes after the re-classified WordPress pool, each measured
through the engine row by row (356 of 356 OK, 23,817 emitted / 23,843 stored
in a three-page pass, 0 lost to uid collision).

| pool | beats | rows | method |
| --- | --- | --- | --- |
| B — Japanese prefectures and designated cities | `jpprefgov` 36, `jppreftransport` 19, `jpprefpolice` 23, `jpprefedu` 20, `jpprefinfra` 11, `jpprefhealth` 1, `jpprefopendata` 1 | 111 | the feeds each body declares or links on its own site, its WordPress REST collections, one CKAN catalogue (Yamanashi) |
| C — feeds on non-Japanese hosts the registry already reads | `wwvulnfeeds` 99, `wwforumfeeds` 25, `wwenvfeeds` 15, `wwixpfeeds` 13, `wwgovfeeds` 10, `wwacadfeeds` 7, `wwtechfeeds` 7, `wwcivicfeeds` 6, `wwecofeeds` 4, `wwhealthfeeds` 1 | 187 | `--discover-feeds` over 3,866 hosts that had no feed row |
| C — government WordPress | `wwgovwp` | 58 | `tools/wp_routes_sweep.py` over 1,438 official hosts (18 run WordPress REST) |

(The per-beat numbers are the rows in each `hp3b69_*.c` table; `make
source-count` is the total.)

What the passes cost, each kept as data in `docs/rejected-sources-batch69*.tsv`:

* **168 discovered feeds were second readings and are not registered.** A feed
  a host declares is often the same collection the registry already reads
  through that host's API: 26 Lemmy instance feeds beside `api/v3/post/list`,
  31 status-page `history.rss` beside `api/v2/incidents.json`, Arch security
  advisories, HIBP breaches, Homebrew, endoflife.date, and every
  `cve.circl.lu` feed, which is a host twin of `vulnerability.circl.lu`.
  `--discover-feeds` marks a feed REGISTERED only when its own URL is; it
  cannot see that an API row covers it. **Before registering a discovered
  feed, list what the registry already reads on that host.**
* **The generator's default category was wrong for a third of the pool.** It
  filed anything it could not name under `government`, which was right for the
  `.gov` hosts of the first pass and wrong for forums, internet exchanges and
  software projects found by the third. Those rows are grouped by what the
  publisher is; three hosts no evidence classifies are staged, not registered.
* 118 open-data portal catalogue feeds (Socrata `catalog.rss`, CKAN, DCAT) were
  excluded as ground batches 58–68 already cover.
* Eight rows left after measurement: four `kobe-wb.jp` collections behind an
  HTTP 202 challenge, a Sejm feed that now serves HTML, one 403, and the
  WordPress author lists of pool B (staff login names, not publications).
* The yield is low and that is the finding: 1,438 official hosts gave 18
  WordPress installs, and 3,866 hosts gave 539 declared feeds of which 187
  were new. Main's batches 58–68 had already taken most of this ground.
