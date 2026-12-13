# Batch 70 re-tested live, 2026-12-11

Batch 70 is the OSINTsaas import (`native/collectors/pivot/table/hp3b70_*.c`,
137 rows: 47 entity pivots, 90 scheduled feeds). Every row was re-run today;
one line per row in `docs/batch70-resweep-2026-12-11.tsv`.

**How.** Pivots: `tools/audit-harness/pivot_sweep.py run --bin
bin/japanosint-san` (ASan+UBSan, `--jobs 2 --host-gap-ms 2000`) over the 32
keyless pivots; a line that was not DATA was re-asked with `--dispatch` and the
entity the batch's own manifest verified (`docs/verified-sources-batch70.tsv`),
so a sweep sample the row cannot take is not reported as a dead source. The
same 32 were then asked two impossible values each (`run --impossible`,
`template`, see `docs/history/osintsaas-mechanics.md` 2026-12-11). The 15
keyed pivots were not called: no key is set here. Scheduled rows: `japanosint
--run <id>`, one at a time, 1–2 s apart; a failure was re-run once (one probe
is one reading).

| | data | empty | not_obtained | not run |
|---|---|---|---|---|
| keyless pivots (32) | 31 | 0 | 1 (`SEC_EDGAR_COMPANY_NAME_SEARCH`: `SEC_CONTACT` unset, gated by design) | |
| keyed pivots (15) | | | | 15 (no key) |
| scheduled feeds (90) | 88 | | 2 (marked down) | |

The sweep's own samples gave 18 DATA / 6 NO_DATA / 4 FETCH_FAILED / 2
NOT_ASKED / 1 NOT_OBTAINED / 1 GATED; every non-DATA keyless line answered
data with its manifest entity (a CNPJ, an arXiv id, a purl, coordinates, a WMI,
a BIN, an NPA, site-search words): the samples, not the sources.

**Misjudged and fixed.**
- `HACKERTARGET_REVERSE_IP`: the sweep's answer for 8.8.8.8 was the one line
  "API count exceeded - Increase Quota with Membership" — the daily quota —
  judged data; and two impossible addresses both answer "error check your
  search parameter", also data. Both lines are now declared not_obtained
  (`outcome_when`). Re-asked later, 8.8.8.8 → 500 hostnames, data. The quota
  rule matches the recorded line exactly; it was not seen live again.
- `OPENIBAN_VALIDATE`: any string that is not an IBAN answers
  `{"valid":false,"messages":["Cannot parse as IBAN …"]}`, judged data (the
  sweep asked it "Toyota"). Declared empty (`valid=false:empty`); the
  manifest's IBAN → data.

**Marked down (rule 1b, `docs/down-sources.tsv`), kept registered.**
`JO70_REF_BLINKX_COM_FEED` — HTTP 503 twice, "Article publishing is
temporarily unavailable" (remedy: wait). `JO70_REF_WN_COM_PHOTOWN` — transport
failure twice; curl through this container's proxy gets no answer either, so it
is not shown dead rather than unreachable from here.

**Open, not fixed.** `OPENLIBRARY_ISBN` asked an ISBN that does not exist gets
HTTP 404 with an HTML page, which hpengine files as a fetch failure: an honest
"no such ISBN" reported as refused. A 404 on an entity in the URL PATH is an
empty for `jo_fail_rc`, but hpengine's declared-empty rule reads the body's
words and an HTML page never qualifies; changing that is an engine decision,
not a row fix. Ten scheduled rows left no run line on the first pass (a
scratch-database effect: the same rows stored on a fresh database a minute
later) — recorded, not explained.
