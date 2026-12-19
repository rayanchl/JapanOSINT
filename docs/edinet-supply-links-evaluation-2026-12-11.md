# EDINET "major customers" as supplier → customer links: evaluation (2026-12-11)

Owner's item: evaluate EDINET XBRL "major customers" (主要な顧客 / 主要な販売先)
disclosures behind `EDINET_API_KEY`, gated. If feasible, add a gated source
that emits stated supplier → customer links into a `supply-links` line layer.
Otherwise document why not. **Outcome: not added. The reasons are below.**

## What was measured

- `EDINET_API_KEY` is not set on this machine (the repo `.env` has the name
  with an empty value). Without a key the v2 API answers **HTTP 200** with
  the body `{"StatusCode": 401,"message": "Access denied due to invalid
  subscription key..."}` (measured 2026-12-12 on `documents.json?date=2026-12-10&type=2`).
  `collectors/sources/edinet_filings.c` already gates on the key. Nothing
  behind the key (document lists, XBRL zips) could be read, so no claim below
  rests on a reading of a real filing made in this session.

## Why it is not added now

1. **The disclosure is prose, not tagged links.** In a 有価証券報告書 the
   major customers appear in a narrative section: 生産、受注及び販売の状況
   (販売実績 with a note on 主要な相手先) and the segment note 関連情報 →
   主要な顧客ごとの情報. In the XBRL these are carried as **text blocks**
   (escaped HTML tables inside one element). They are not one tagged
   fact per customer. A collector would have to parse each filer's own HTML
   table layout, column names and footnotes. Without filings to measure
   against, that parser's precision cannot be stated, so its edges could not
   carry evidence (house rule: a graph edge without evidence is refused).
2. **The customer is a name, not an entity.** The table gives a customer's
   trade name (often an abbreviation, a group name, or 「A社」 when the filer
   chooses not to name it). Resolving that to an entity with a location needs
   a name → corporate-number/EDINET-code resolution. That is a guess for
   anything not exact, and rule 1 forbids guessing.
3. **A line layer needs both ends located.** A `supply-links` line needs the
   supplier's and the customer's coordinates. The supplier (the filer) can be
   placed from its registered address. A customer named only by trade name,
   or anonymised, cannot be placed without the guess in point 2. Drawing a line
   to a guessed point is the fabrication rule 1 forbids.
4. **No measurement is possible without the key.** Rule 4 says to measure
   before authoring a row. Every step above (text-block names, coverage of
   named versus anonymised customers, exact-name match rate) needs real
   filings.

## What it would take

- Set `EDINET_API_KEY`. Pull one fiscal year of 有価証券報告書 (docTypeCode
  120) XBRL zips. Count how many carry a major-customer text block, how many
  name the customer, and how many of those names match exactly one EDINET
  code or 法人番号 (the 法人番号 publication API is itself keyed).
- Only exact, unique matches would become edges. Each edge would carry the
  filing's docID, the text block's element name and the table row as
  `evidence`. Its geometry would be the two registered addresses through the
  local geocoder, with `geo_precision` stated. Every other row would be counted
  in a `collector-truncation-notice`, not dropped.
- The source would gate through `jo_needs_credential` on `EDINET_API_KEY`,
  like `edinet_filings.c`.
