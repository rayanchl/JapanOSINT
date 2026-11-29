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
`.ed.jp`), then the meta description. A host none of those classifies stays
staged (`docs/staging-sources-batch69.unclassified.txt`, 382 rows) — never a
guessed beat. The "media" beat of batch 57 turned out to be mostly museums and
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
