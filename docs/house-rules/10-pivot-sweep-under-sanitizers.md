<!-- Moved verbatim from CLAUDE.md on 2026-12-06; CLAUDE.md keeps the rule's opening statement and links here. -->

## Pivot sweep under sanitizers (2026-12-04)

**An entity pivot is code nothing runs until somebody asks.** The scheduler
does not run it, so `audit_registry_emit.py` does not either, and the unit
suite runs fixtures. What a pivot does with a real answer had only ever been
executed for the entities people happened to type — on a plain build, where a
use-after-free reads the bytes that are usually still there and reports a
clean run. The sibling project's version of this found four use-after-frees
in 112 handlers; this is the same question asked of 2,231.

```sh
cd native && make sweep-san                       # bin/japanosint-san: ASan + UBSan, its own obj-san tree
S=tools/audit-harness/pivot_sweep.py
python3 $S run     --bin bin/japanosint-san --out .run/pivot-sweep.jsonl --jobs 6 --resume
python3 $S run     --bin bin/japanosint-san --out .run/pivot-sweep.jsonl --probe-shapes
python3 $S rejudge --bin bin/japanosint .run/pivot-sweep.jsonl      # offline; prints CHANGED lines
python3 $S summary .run/pivot-sweep.jsonl --tsv ../docs/pivot-sweep-<date>.tsv
```

**What it enforces.** The work list is `./bin/japanosint --list-pivots` —
`registry_is_entity_pivot()`, the one definition, with the entity types each
card derives — so nothing registered as a pivot can be left out, and a pivot
the card leaves unlabelled is called anyway and says so. Each call is its own
process with a time limit, a file-size limit and a scratch database, so a
hang, a crash or a sanitizer abort costs one line. A sanitizer report is
filed by its first frame INSIDE this tree (the first frame of a
use-after-free is `strlen`). The per-host gate is kept by the tool, because
`core/hostgate.c` lives in one process and the sweep is 2,231 of them: one
call in flight per upstream host, a gap between starts, a 429 doubling it,
and `--shard i/n` splitting by HOST. An unset key is not worked around — the
gate is the code under test, makes no request, and the line is `GATED`.

**The verdict is replayable.** `osint_result` now carries what `success` and
`error` were decided from (`run_rc`, `emitted`, `refused`, `hosts`,
`hosts_ok`; `--dispatch` prints them last), and the decision itself is
`dispatch_verdict()`, called by the live path and by `osint_rejudge()` —
`./bin/japanosint --rejudge <jsonl>`, no database, no network. `test_rejudge.c`
dispatches seven fixture pivots for real and requires each replay to agree,
so "0 changed" means the deciding code did not change and not that the replay
is a different function. A change to what counts as a record is measured
against every recorded answer in seconds. **Relevance is the exception**:
`relevance-suspect` needs the embedding half, so offline only the
deterministic step runs (`relev_lexical()`, which `relev_check()` now calls
too) and it is reported as a count, never as that verdict.

**What the first run found** (`docs/pivot-sweep-2026-12-04.md`, table beside
it). 2,231 calls: 697 `DATA`, 614 `NO_DATA`, 459 `FETCH_FAILED`, 194 `GATED`,
170 `SERVICE_ERROR`, 79 `NOT_ASKED`, 18 `TIMEOUT`. Seven memory-safety
defects, all fixed:

* **A heap overflow on the write side in `lib/jsonbig.h`**, on the path every
  JSON-mode hpengine body takes before anything has decided it is JSON. The
  function sized its output in one pass and wrote it in another, and the two
  disagreed about where a quoted literal ends. **Two passes over one input
  are two readers of one thing (rule 4c) — give them one scanner.**
* **Six use-after-frees of one shape**, a `jo_sv()` string printed after
  `cJSON_Delete()` of its tree. **`jo_sv()` returns a pointer into the tree:
  log before you delete.** Two of the six are scheduled feeds
  (`aws-ip-ranges`, `gcp-ip-ranges`) and ended every run that way; the
  `use-after-delete` lint written from the first three found them.

None of the six was provoked by the first pass. They are hand-written pivots
that refuse a word, and **2,081 of the 2,231 pivots carry no entity type on
their card**, so a word is what the sweep had to ask. The probe pass exists
because of that: 79 pivots made no request for their sample, and offered
eight shapes 56 of them made one — which is both where three of the defects
were and a per-pivot record of what each card could declare.

Behavioural findings are in the docs file and are NOT fixed: the four
`BREACH_INDEX_*` services answer `{"found":false}` as a successful record
(`BREACH_INDEX_PHONE` for an IP address and a CVE id as well); a family of
pivots takes the DIGITS of any entity (`8.8.8.8` returned the Romanian company
with CUI 8888 and Swiss postcode 8888); `param:address` labels seven
blockchain-address rows as taking a `place`; `CLOUDFLARE_DNS_QUERY` mines the
echoed `Question` and discards `Answer`.

**What it does not cover.** One sample per pivot, and for 1,864 of them a
word: a `FETCH_FAILED` there is as often a 404 for an id that does not exist
as a dead source — 270 of the 459 are HTTP 404 or 400. Pages past
`--page-max` (3). Leaks (`detect_leaks=0`; a one-shot process leaks its
registry by design). Races (`make tsan`). The scheduled registry — where two
of the seven defects were. Anything behind a key: 194 pivots answered
`needs_credential` and their parse code never ran. `link_only`,
`says_failed`, `no_fetch` and the lexical count are heuristics for a human.
`local_egress` (55 calls here) is a verdict about the machine the sweep ran
on. And a recoverable UBSan report in vendored `third_party/sqlite3.c`
(`balance_nonroot`) is carried as a flag, not as a finding against this tree.
