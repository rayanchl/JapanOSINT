# The pivot judge, run live (2026-12-07)

`core/result_judge.c` was written on 2026-12-07 and measured only by replaying
recordings. This is its first live run, and what reading every answer found.

## The run

150 keyless entity pivots from `--list-pivots`, sampled with a fixed seed
(20261207) at most three per collector and one per upstream host — 83
collectors, 150 hosts — plus the six whose behaviour was already in question
(`BREACH_INDEX_EMAIL`, `BREACH_INDEX_PHONE`, `CALLOOK_FCC_CALLSIGN`,
`IHR_HEGEMONY_PREFIXES`, `IN_GST_TAXPAYER`, `VAT_VALIDATOR`). Called through
`--dispatch` by `tools/audit-harness/pivot_sweep.py run` (plain build, not
`sweep-san`: this run was about verdicts, not memory safety), `--jobs 6`, one
call in flight per host, 90 s per call. Each pivot was asked what the sweep's
plan asks it: its sample when it has one, else a word (104 of 150 were asked
`Toyota`). The table beside this file has one line per call.

| outcome        | live (judge as committed) | after the fixes below (replayed) |
|----------------|--------------------------:|---------------------------------:|
| `data`         | 72 | 66 |
| `empty`        | 31 | 30 |
| `not_obtained` | 46 | 53 |
| timed out      |  1 |  1 |

## Every answer was read; seven were misjudged

Every one of the 72 `data` answers was read against its payload, and every
`empty` and `not_obtained` against its notice and status. Seven were wrong,
in three shapes, all in the direction of claiming more than was obtained:

1. **A collector's own failure envelope read as data.** `GSI_HISTORICAL` and
   `ADVISORY_COUNCILS` emit `{"error":"fetch_failed","detail":"no HTTP 200
   body …","success":false}` as their one record; `detail` is a sentence, so
   field by field it was a finding. Now `"success":false` beside a non-blank
   top-level `error` string is `not_obtained` / `says_failed`.
2. **Search-page chrome read as data.** HTML rows that mine a search page's
   anchors stored the page's own navigation: `IN_IBBI_INSOLVENCY`'s ten
   category tabs ("Everything", "Orders", … each `?keyword=Toyota`),
   `MN_MINING_LICENCES`' two language switches, `SK_UVO_TENDERS`' "Download",
   `NZ_GETS_TENDERS`' "Supplier log in". Now a record whose every URL carries
   the entity as a query VALUE, whose only other string is its title, and
   whose title does not name the entity, is `not_obtained` / `search_link`.
   A hit that names the entity, a link whose query does not carry it, and a
   record with any other field all stay data (`test_result_judge`).
3. **A refusal read as an empty answer.** `ITUNES_PODCAST_SEARCH` got a 403,
   returned 0 with no notice, and was `empty` — "the upstream answered
   nothing" about an answer that was never given. Now a run with no records,
   no notice and rc 0 is `not_obtained` / `refused` when no host answered
   2xx/3xx and the last status was transport, 401, 403, 407, 429 or 5xx.
   **404 and 410 stay empty**: openFDA (`US_FDA_DRUG_SHORTAGES`, in this
   run) and most lookup-by-id APIs say "no match" with them. The rule needs
   the status, so `--dispatch` recordings now carry it (`pivot_sweep.py`
   keeps `http_status`, `osint_rejudge` reads it); a recording without it is
   not guessed at.

And one collector bug, found by reading a `data` answer: **`VAT_VALIDATOR`
reported every VAT number "not valid"**. VIES names the field `isValid`; the
collector read `valid`, which is absent, so `IE6388047V` came back "not
valid" with Google Ireland's name and address in the same record. Fixed
(`isValid`, then `valid`; neither → `null`, not `false`), and VIES's own
`userError` kept as `vies_status`.

## The fixes against every recording

`pivot_sweep.py rejudge` over the recordings, offline:

| recording | answers | changed | of which |
|-----------|--------:|--------:|----------|
| this run | 149 | 7 | the seven above |
| 2026-12-06 (s1+s2+s3) | 2,243 | 48 | 38 failure envelopes, 10 search-page chrome |
| 2026-12-04 rerun | 2,845 | 59 | 39 envelopes, 10 chrome; and 10 the first judge already changed (`CALLOOK` INVALID, 9 `BREACH_INDEX_*`) |
| 2026-12-04 first | 2,211 | 53 | 39 envelopes, 10 chrome; and 4 the first judge already changed (`CALLOOK`, 3 `BREACH_INDEX_*`) |

Every changed line of the 12-06 replay and of this run was read, and the
"other" lines of the 12-04 ones: the envelopes are `… — fetch failed (url)`
records from hand-written collectors (the `*_REGISTRY` aggregates carry one
per upstream: `ASIA_REGISTRY` 14, `LATAM_REGISTRY` 18); the chrome is
language switches, "Download current page as PDF", "Get email alerts",
"Print/Download List", "Suscribirse a Buscador", `BE_FSMA_REGISTER`'s "Next
page"/"Last page" (`page=2295` — the results themselves were not mined), and
`CZ_JUSTICE_SBIRKA`'s maintenance banner. **No real answer flipped.** None of
the three rules changes a line in either direction on the 12-06 `empty` /
`not_obtained` answers (the refusal rule cannot apply to recordings made
before the status was kept).

## What it still cannot see

- **A static template nobody told it about.** `TELEGRAM_CHANNEL_PREVIEW`
  answers "Download" (telegram.org/dl) and "@Toyota" (`tg://resolve`) for any
  word; that is a page template, and it stays `data`.
- **A validator's verdict is data.** `OPENIBAN_VALIDATE` asked `Toyota`
  answers `valid:false, "Cannot parse as IBAN"`; VIES asked `DE123456789`
  answers `INVALID` with `---` for name. Both are answers about the value,
  and are left as data on purpose.
- **Counted-only rows.** A recording keeps 32 rows whole and counts the rest;
  a run whose sampled rows are chrome and whose counted rows are real is
  still `data` (the judge never demotes what it did not read).
- One sample per pivot, 104 of them a word. Pages past the third. Anything
  behind a key (3 calls `GATED`).
