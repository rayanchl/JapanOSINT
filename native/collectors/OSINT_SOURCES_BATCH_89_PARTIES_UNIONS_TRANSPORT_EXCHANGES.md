# Batch 89: parties, unions, airports, ports and exchanges (2026-12-06)

Authored as batch 72, renumbered to 74, 75 and 84 at earlier merges, to 87
on 2026-12-11 because main merged batches 84 to 86 (PR #106) while this
branch's PR waited, to 88 the same day because main merged its own batch
87 (WFS layers, PR #128), and to 89 because main then merged its batch 88
(more WFS layers, PR #130). Ids are `JO89_*`, tables `hp3b89_*.c`.

410 RSS/Atom feeds that each organisation publishes on its own website, from
86 countries, in five beats:

| Beat | Table | Rows | Category |
| --- | --- | --- | --- |
| Political parties | `hp3b89_parties.c` | 127 | politics |
| Labour unions | `hp3b89_unions.c` | 108 | labour |
| Airports and airfields | `hp3b89_airports.c` | 105 | aviation |
| Ports and port authorities | `hp3b89_ports.c` | 45 | maritime |
| Stock and commodity exchanges | `hp3b89_exchanges.c` | 25 | markets |

All 410 were run through the engine: 410 OK, 9,004 records stored, and no
record lost to a uid collision. Per row: `docs/verified-sources-batch89.tsv`.

## How they were found

1. **Seed.** Wikidata's official website (P856) for every item that is an
   instance of political party (Q7278), trade union (Q178790), stock exchange
   (Q11691), airport (Q1248784) or port (Q44782). That gave 13,640 rows.
2. **Exclusion.** Hosts already named anywhere in the tree's C were dropped,
   along with social networks and site builders. 11,764 hosts were left.
3. **Ask each homepage.** `./bin/japanosint --discover-feeds` read the
   `<link rel="alternate">` feeds each homepage declares and fetched them
   through the engine's own client. 7,124 homepages answered and declared
   3,187 feeds; 2,550 of them passed.
4. **One feed per site.** For each site, the shortest declared feed on the
   site's own host (excluding comment, category, tag and author feeds) was
   fetched again and classified (RSS 2.0, RSS 1.0, Atom), and its newest item
   date was read. That left 2,201 sites.
5. **Freshness.** Only feeds whose newest item is dated 2026-06-01 or later,
   and within each beat the freshest up to a quota (parties 130, unions 110,
   airports 110, ports 60, exchanges 40). 424 rows. The other 1,039 fresh
   feeds are recorded, not registered, in `docs/staging-sources-batch89.tsv`.
6. **Gates.** `batch_exclusions.py --bin` found no collisions against the
   114,555 registered ids and endpoints. `probe_hp_batch.py`: 407 of 413
   passed. The engine sweep: 410 OK; one fetch failure recovered on a re-run.

## What was removed, and why

The removals are in `docs/rejected-sources-batch89.tsv`.

* **Eleven feeds belonged to a different publisher than the Wikidata item
  names.** They were found by listing every row whose feed title shares no
  word with the organisation's name, then reading all 206 such rows. Most
  were the same organisation writing in its own language or under an acronym
  (ΠΑΣΟΚ, CGIL, UAゼンセン), and those were kept. The eleven removed were: an
  airport whose domain now publishes Spanish "sustainability" posts, an
  airline, two aviation businesses, a community college, a law firm, a
  technology company sharing a name with a defunct exchange, a general
  Arabic news aggregator, a magazine, a 2024 campaign site and a heliport
  operator.
* **One feed stored only a placeholder**: a Jimdo blog whose single item is
  "No feed items at the moment".
* **Two hosts failed twice**, with no certificate judged and no status
  measured. That is also what this container's own egress looks like, so
  they are unmeasured rather than dead. They never stored a record, so they
  were not registered.

## Notes

* Interval follows the newest item (within 3 days → hourly, 30 days → 6 h, a
  year → daily), with `adaptive_interval=1` so the scheduler keeps
  re-measuring it. 273 rows are hourly, 87 six-hourly and 50 daily. The
  system-wide cadence policy applies on top.
* Wikidata's class is a claim: it is kept in the description and never in
  the name. Some "airports" are airfields run by an aero club, and their
  feeds are the club's. That is the operator's own publication and was kept.
* Wikidata can only point at the domain it lists. A lapsed domain passes every
  record-counting gate, which is why the name check above was done by hand.
  The PASS verdict of `--discover-feeds` already excludes gambling and pharma
  spam.
