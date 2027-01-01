# Batch 103: more political parties, labour unions and airports (2027-01-01)

235 RSS/Atom feeds that political parties, labour unions and airports publish
on their own websites, from 66 countries (10 rows have no country on
Wikidata), in three beats:

| Beat | Table | Rows | Records stored | Category |
|---|---|---|---|---|
| Political parties | `hp3b103_parties.c` | 159 | 2,050 | politics |
| Labour unions | `hp3b103_unions.c` | 72 | 1,748 | labour |
| Airports and airfields | `hp3b103_airports.c` | 4 | 60 | aviation |

Every row was run through the engine: 235 OK, 3,858 records emitted, 3,858
stored, none lost to a uid collision. Per row:
`docs/verified-sources-batch103.tsv`.

## Where they came from

Batch 89 recorded the fresh feeds it found beyond its per-beat quota in
`docs/staging-sources-batch89.tsv` (1,039 rows). Batch 94 drew 203 of them.
This batch draws from the 834 the registry still did not read (no endpoint
and no host already registered).

1. **Measured again, 2027-01-01.** Every one of the 834 was fetched again
   with the engine's request conditions (`tools/jo_http.py`): 775 answered
   with a feed.
2. **Selection.** Newest item dated 2026-12-18 or later (two weeks, not one:
   the holiday lull left only 171 feeds with an item in the last week), at
   least 3 items, one row per host: 252 candidates. No per-country cap; the
   largest countries are ES and US with 24 each.
3. **Name check.** All 252 feeds' item titles were read, not only the 169
   whose feed title shares no word with the organisation's name. 13 were left
   out (below). The rest are the organisation in its own language or script,
   or under its acronym.
4. **Gates.** `batch_exclusions.py --bin` against the 294,464 registered ids
   and endpoints: no collision. `probe_hp_batch.py`: 235 of 239 passed (one
   403, three connection resets). `audit_batch_emit.py`: 235 OK. It passed
   the three rows that reset the probe's connection and failed four others
   (below). `audit_registry_emit.py`: 233 OK and 2 fetch failures on the
   first run (podes.rs answered a body that did not parse, and
   residentsofwilmslow.com answered 403). Run again, both stored 10 of 10,
   so both are kept (rule 1b: an intermittent source is marked down at run
   time, not left out).

## What was left out, and why

`docs/rejected-sources-batch103.tsv`:

* **13 feeds no longer speak for the organisation** (name check):
  * Ten hosts now serve unrelated content: health advice, a business-support
    directory, Punjab e-payment guides, divorce-lawyer articles, gaming,
    Vietnamese SEO, coffee-machine repair, dog care and generic filler.
  * One mixes a casino review into its items.
  * One belongs to a party that no longer publishes.
  * socialistul.ro repeats psr.org.ro, which is registered.
  * Batch 94 had already found desus.si, ckp.kr and
    westyorkshireyounglabour.co.uk lapsed; they are still lapsed.
* **Four failed in the engine**:
  * Welshpool Airport answered 403 to the probe and the engine.
  * The Equality Party answered 403 to the engine only, an agent-dependent
    refusal that was not bisected.
  * ouderenappel.nl failed in transport.
  * PUPS served a body the engine could not parse in xml mode.

  All four are unmeasured rather than dead. None was registered, because none
  stored a record.

## Row shape

Same as batches 89 and 94: mode `xml`, `array_path` per feed kind (RSS 2,
RSS 1.0 or Atom), `id_keys=guid,link` (Atom: `id,link.@href`), a run interval
set by the newest item's age (1 h if it is 3 days old or less, 6 h up to 30
days, otherwise daily) with `adaptive_interval=1`, and a 30 s timeout.
Wikidata's class and country are kept in the description as a claim.
