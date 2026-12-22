# Batch 94: more political parties and labour unions (2026-12-20)

203 RSS/Atom feeds that political parties and labour unions publish on their
own websites, from 66 countries (12 rows have no country on Wikidata), in two
beats:

| Beat | Table | Rows | Category |
|---|---|---|---|
| Political parties | `hp3b94_parties.c` | 133 | politics |
| Labour unions | `hp3b94_unions.c` | 70 | labour |

All 206 first registered were run through the engine: 206 OK, 5,155 records
stored, and no
record lost to a uid collision. Three of them were then found to be lapsed
domains and removed (below), leaving 203 rows and 5,085 of those records.
Per row: `docs/verified-sources-batch94.tsv`.

## Where they came from

Batch 89 (parties, unions, airports, ports and exchanges) found 2,201 sites
with a feed and registered the freshest of each beat up to a quota. The other
1,039 fresh feeds were recorded, not registered, in
`docs/staging-sources-batch89.tsv`. This batch is drawn from that record.

1. **Measured again, 2026-12-20.** Every staged feed was fetched again with
   the engine's request conditions (`tools/jo_http.py`): 980 of 1,038 answered
   with a feed. Few staged airports still publish (5 with an item in the last
   week), so this batch is parties and unions only.
2. **Selection.** Newest item dated 2026-12-13 or later, at least 3 items, one
   feed per host and per Wikidata item, and at most 10 parties and 8 unions
   from one country; within that, the freshest. 210 candidates (140 parties,
   70 unions).
3. **Name check.** All 96 candidates whose feed title shares no word with the
   organisation's name were read. They are the organisation in its own
   language or script, or under its acronym or a rename (Voluntary Arts is now
   Creative Lives), with one exception, removed below. Three domains found
   lapsed in an earlier reading of the same record (a union domain serving SEO
   articles, two party domains serving product reviews and personal finance)
   were excluded before selection.
4. **Gates.** `batch_exclusions.py --bin` against the 256,496 registered ids
   and endpoints: no collision. `probe_hp_batch.py`: 206 of 209 passed.
   `audit_batch_emit.py` and `audit_registry_emit.py`: 206 OK, 5,155 emitted,
   5,155 stored.

## What was removed, and why

`docs/rejected-sources-batch94.tsv`:

* **One feed belonged to another publisher**: a Peruvian party's lapsed
  domain now serves software tips.
* **Three more belonged to another publisher**, found at review on
  2026-12-21 by reading every registered feed's items, not only those whose
  title shares no word with the name (a shared acronym or a bare domain title
  had let them through): Creative Korea Party's domain now serves an SME
  subsidy consultancy, DeSUS's a lifestyle site for seniors, and West
  Yorkshire Young Labour's Vietnamese SEO articles.
* **Three failed the probe**: two hosts reset the connection and one answered
  Cloudflare's 520 (no origin). All three are unmeasured rather than dead, and
  none was registered because none stored a record.

## Notes

* Every row is hourly with `adaptive_interval=1`, because every one had
  published within three days; the scheduler re-measures each feed's own rate
  and the system-wide cadence policy applies on top.
* Wikidata's class is a claim, kept in the description and never in the name.
  Where Wikidata gives no English label the name is the feed's own title;
  where it gives no country the name carries none.
