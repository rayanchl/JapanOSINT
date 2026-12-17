# Four mechanics from OSINTsaas: outcome, prompt layout, provenance, sourced edges (2026-12-07)

The sibling project measured four things about its own search that apply here
word for word, and this tree had none of them. Ported as ideas, in this
tree's idiom; each pinned by a test that fails on the old code.

**1. A pivot's answer has three outcomes, not two** (`core/result_judge.{c,h}`,
`test_result_judge`, `test_rejudge`). Success was `rc >= 0 && records > 0` at
a flat confidence 70, so one record that echoed the entity, linked to a search
page or said `{"found":false}` was a finding. Now every accepted record is
judged and the run is **`data`** (some record says something the caller did
not send), **`empty`** (the upstream answered nothing: no records, a declared
`no_data`, records that only say "not found") or **`not_obtained`** (failed,
refused, no key, or only links / the entity echoed / engine bookkeeping / an
upstream error). `success` now means `outcome == data`; `outcome` and
`outcome_why` sit beside it in every search result, in `--dispatch` and in
`--rejudge`. **A collector declares rather than hopes**: the existing
`collector-status-notice` statuses decide a record-less run (`no_data` →
empty, `needs_credential` → not_obtained), and a record whose payload carries
`"jo_outcome"` is taken at its word — `jo_`, because 215 recorded notices
already carry a bare `outcome` key. The structural fallback is deliberately
timid: `type`, `status`, `description`, `source` are upstream fields and are
read as data; a value is "a link" only if it is a URL with no whitespace
(CONSOB's titles are a printed link FOLLOWED BY the company name — read as a
URL, the one real hit in that answer was demoted, and that is how the rule
was found); a row it cannot see into (a recording's counted-only rows, JSON
cut mid-value) counts as data. It cannot recognise a static template nobody
has told it about.

Measured by replaying the recorded sweeps (`pivot_sweep.py rejudge`, offline,
the live rule): 12-04 first sweep, **4 of 706** DATA lines change — the three
`BREACH_INDEX_*` `{"found":false}` answers become empty and callook's
`{"status":"INVALID"}` not_obtained, the exact false successes that sweep's
human reading found; the 12-04 rerun, 10 of 739 (the same two families, plus
`BREACH_INDEX_PHONE` asked six shapes); the 12-06 sweep (after the repair
fixed those collectors), **0 of 1,250**. Every changed line was read; no real
answer flipped. That is a small number on purpose — it says this tree's
records are mostly real, and that the judge now catches the next
`{"found":false}` without a human reading the sweep. Clients read `success`
and print `error` (`no_data` / `not_obtained`) when it is false; they were
not changed.

**2. The long prompts put their fixed part first and the query LAST**
(`core/prompts.c`, `core/llm.c`, `launch.sh`, `test_prompt_prefix`). The
analysis prompt's first line was the security rule carrying the per-call fence
id, so two searches shared not one token and llama-server re-evaluated the
whole prompt every time. The rule now describes the fence without its id
(`sb_add_rule_deferred`); a `FENCE_ID` line states the id after every fixed
part and immediately before the blocks, which come last. **No weaker**: the id
is still random per call, still checked against every value, still stated by
operator text before any untrusted byte — only operator text moved. Phase 2
the same, both blocks last. Chat requests now send `cache_prompt`; the
analysis is pinned with `id_slot` to slot 0 when `/props` reports two or more
`total_slots` (`JO_LLM_ANALYSIS_SLOT`, `JO_LLM_CACHE_PROMPT=0` for a server
that refuses unknown fields); `launch.sh` starts the main server with
`--parallel $LLAMA_PARALLEL` (default 2) and `--ctx-size LLAMA_CTX x
LLAMA_PARALLEL`, so per-slot context is unchanged and KV memory doubles.
Measured in TOKENS on a real tokenizer (Qwen2.5 chat template, the real
prompts built by the old and new `prompts.c` with the registry-order menu),
tokens a second search must evaluate: analysis **13,524 → 130** when menu and
examples are the same (no embedding server), **13,524 → 12,492** when the menu
differs; phase 2 **8,914 → 199** / **8,914 → 5,220**. *Second pass, same
day*: the 12,492 was the 27 KB static example block re-evaluated behind a
menu that preceded it; the examples now precede the menu, and the measured
figure is **5,143 of 14,534** (shared prefix 1,107 → 9,391; what is left is
the menu itself), same-menu 122 — see "Second pass" below, which also has the
wall-clock this paragraph said was unmeasured.

**3. Every finding says how it was obtained** (`osint_provenance_json`,
`osint_obtained`). Each search result carries `provenance`: `obtained`
(`live_query`, `model_inferred` when the collector made a generation call
while it ran — `llm_generation_count()`, per thread — `link_only`, `refused`,
`not_configured`, `unknown`), `host` (the first host that answered 2xx/3xx),
`http_status` (that host's last status — the http client now keeps it),
`observed_at`, and `is_evidence` (data obtained by a live query, nothing
else). **`from_cache` is in the vocabulary and never emitted**: nothing caches
between a pivot and its upstream here (`core/respcache.c` caches OUR
responses). A data answer that made no request at all (a corpus read, a local
computation) is `unknown`, not live. The pivots' own rows are stored as the
upstream sent them; the search's run row (`osint_search_run`) now carries
`findings` — every result's outcome and provenance — and is what the graph's
edges name as evidence.

**4. A graph edge must have a source** (`core/entitystore.c`,
`record_findings_graph` in `core/pipeline.c`, `test_graph_edges`).
`es_add_relationship()` refuses an edge with no `evidence_uid` (returns -1,
counted by `es_edges_refused()`, logged); old rows with a NULL one stay
readable. The search no longer links every query entity to every discovered
entity as `pivot_discovered` at 1.0 — a person and a phone in one query, and a
company found in the PHONE lookup's answer, used to make the company as
related to the person as to the phone. Now: `asked-about --[reported_by]-->
discovered`, only from the pivot the round named, only when that result is
`data`, obtained (not link_only / refused / not_configured), and contains the
value; weight live 0.75, model_inferred 0.5, unknown 0.4. A discovery nothing
backs keeps its entity and mention and gets no edge. No schema change. iOS's
graph filter, label and arrow know `reported_by`.

NOT covered when this was written (the second pass below closes the first,
second and last): the judge was replayed on recordings, not run live; nothing
was run through a search with a model; the analysis menu and few-shot block
still vary per query when an embedding server is configured; the outcome is
not yet read by the sweep's summary as its own class beyond `NOT_OBTAINED`;
hpengine rows had no table field to declare `jo_outcome`.

### Second pass (2026-12-07): measured, and what measuring found

**The analysis prompt is reusable when the menu differs** (`core/prompts.c`,
`test_prompt_prefix`). The per-query menu sat in front of the static
example block, so only the 1,107-token head was shared. Order is now: rule,
instructions, types, chain_reason, **the examples**, then the menu, then the
fenced query. The examples name their services and never refer to the list;
the header says the descriptions follow and to route only to listed
services, and the test fails if an example says "above", "menu" or "listed".
Qwen2.5 tokenizer, the same two prompts and method as above, tokens a second
search evaluates: same menu **122**, menu differs **5,143 of 14,534** (was
12,492). With an embedding server the retrieved examples vary too and are no
worse placed before the menu.

**Wall-clock, measured** — llama.cpp `llama-server` built from source (CPU,
4 cores, `--parallel 2`, 16,384 per slot, `--jinja`), Qwen2.5-1.5B-Instruct
Q4_K_M, the real phase-1 path (menu budget from `/props`, registry-order
menu, dynamic `json_schema`, `cache_prompt`, `id_slot` 0). The deployed
request shape is accepted (HTTP 200 on every call). First analysis
(`8.8.8.8`): **12,235 prompt tokens evaluated in 155.7 s, 232.8 s in all**.
Second, a different query (`github.com`): **189 evaluated, 5.0 s; 32.2 s in
all** — the rest is generating ~85 tokens under the schema. Every later
query evaluated 114–220 tokens. A 1.5B model on a shared CPU, not the 27B
production model; the RATIO is the finding.

**What the model extracted vs what reconcile kept** (10 bare entities, 3
sentences). Right as returned: 8.8.8.8, github.com, John Smith, +81
3-1234-5678, alice@example.org, CVE-2021-44228, the MD5, the MAC, and all
three sentences ("who owns example.org and is 8.8.8.8 malicious" → both
entities; "find the company Toyota Motor Corporation and its LEI" → the
company with COMPANY_SEARCH, LEI_SEARCH; "check john.doe@gmail.com for
breaches and his github account jdoe" → the email and the username). Fixed by
reconcile: AS15169 typed `ip` → `asn` by shape, its eight ip pivots refused
and BGP_LOOKUP/BGPVIEW/RIPESTAT_GLOBAL/RDAP_ASN assigned. **Missed by
reconcile, now fixed**: the VIN 1HGCM82633A004352 came back typed `ip` with
three ip pivots, and nothing contradicted it — a value with no shape was the
model's. An authoritative type (ip, email, cve, asn, subnet, mac,
coordinates) on a value without that shape is now `unknown`, and pivots
labelled only for typed values are not called (`entity_type_contradicted_by_
shape`, `test_route_reconcile`). The fix is pinned by the unit test; the
model run was not repeated after it (the session's llama-server was gone).

**The few-shot examples now fit** (`grammars/fewshot_analysis.jsonl`,
`test_route_types`). They were rotating windows over per-type lists: IPs to
PORT_SCANNER (a `_probe` collector, not a pivot), companies to PRTIMES (a
feed) and ticker-only BUFFETT_CODE, every email to PASSWORD_CHECKER, VAT
numbers to name searches. Each now names services labelled for its type,
and the six reference types the model had never been shown (document,
package, security, date, country, identifier) each have one; 90 examples.
Two labels were wrong by their own descriptions: VAT_VALIDATOR is `tax_id`
(its `|company` REFUSED the tax_id it is for), PASSWORD_CHECKER is
unlabelled (it takes a password, not an email). The test now requires every
(entity, service) pair to be a registered pivot labelled 1 for the type —
"not judged" no longer passes — and fails 60 times on the old file.

**hpengine rows can declare an outcome**: `outcome_when =
"path=value:outcome,…"` stamps `jo_outcome` on a matching record, which is
kept whole (hptest 37h; `hp_outcome_when_check` runs over every registered
row in `test_result_judge`). Applied only where the recorded sweeps show it:
`IHR_HEGEMONY_PREFIXES` `count=0:empty`, `IN_GST_TAXPAYER`
`error=true:not_obtained`. Live: IHR asked 320193 → empty, asked 2497 → 972
records, data.

**The judge, run live** (`docs/pivot-judge-live-2026-12-07.{md,tsv}`): 150
keyless pivots, 83 collectors — data 72 / empty 31 / not_obtained 46. Every
answer read; seven misjudged, in three shapes, all claiming more than was
obtained: a collector's `{"error":"fetch_failed","success":false,…}`
envelope read as data; HTML rows storing a search page's own chrome (tabs,
language switches, "Download", "Supplier log in" — every URL carrying the
entity as a query value) read as data; a 403 with no records read as an
empty answer. Fixed (`says_failed`, `search_link`, `refused` — 404/410 stay
empty), and `--dispatch` recordings now keep `http_status` so the replay
applies the last rule. After: 66 / 30 / 53. Against the 12-06 recording the
fixes change 48 of 2,243 answers, every one read, none a real answer. And
**VAT_VALIDATOR reported every VAT number "not valid"**: VIES says
`isValid`, the collector read `valid`.

Still NOT covered: the production 27B model and a GPU; an embedding server
(retrieved menus and examples); a whole search end to end (phase 2, the
synthesis, the graph) — only phase 1 was run with a model; the judge cannot
see a static template it has not been told about (`TELEGRAM_CHANNEL_PREVIEW`
answers "Download" for any word).

**2026-12-10/11: the embedding server and the 27B, measured**
(`docs/measured-embed-and-27b-2026-12-10.md`, CPU only, served by llama-cpp-python 0.3.38 rather than llama-server).

- **Routing.** With bge-m3, typed routing reads 35/36, 25/27 and 99/103, the same as 12-04. Similarity alone reads 8/36, 24/27 and 47/103; registry order 29/36, 23/27 and 92/103.
- **Index build.** The 2,285-card pivot index takes 1,385 s.
- **Prompt length.** A semantic menu shrinks the phase-1 prompt to about 5.2–8k tokens. A different second query still re-evaluates 64–85% of it.
- **The 27B at IQ3_XXS:**
  - It typed every entity right in 5 phase-1 queries and chose 14 of the 15 expected pivots.
  - It **reused no prefix at all**. The server reported "partial kv removal not supported" on this hybrid (SSM) architecture, even for an identical prompt.
  - So the cache-friendly prompt layout is unproven on the production model until llama-server's behaviour on it is read.
- **Relevance check.** It caught 2 of 4 off-topic answers. It missed MEMPOOL_MINING_POOLS because bge-m3's unrelated pairs reach 0.44, above `relevance_sim_min` 0.40. The threshold labelling is meant to settle that value.

These prompt figures predate the fixed core of examples below (main, the same day). That change does not touch the 27B reading: on a hybrid model this server reuses no prefix of any length.

Still NOT covered after this: production Q8_0 on production hardware under llama-server; prefix reuse there; phase 2 and synthesis with a model.

### Third pass (2026-12-11): a fixed core of examples ahead of the retrieved ones

**With an embedding server the example block now opens with a fixed core**
(`core/fewshot.c`, `grammars/fewshot_analysis.jsonl` `"core": true`,
`test_prompt_prefix` part 4, `test_fewshot`). `fewshot_select()` merged the
8 nearest examples and the 2 spine examples into file order, so the block
opened with whatever was retrieved and two searches shared nothing past the
instructions. Now: every `core` example (one canonical example each of ip,
domain, email, person, company, phone) and every `spine` one, in file order
and identical for every query, then at most `FEWSHOT_RETRIEVED` (4) of the
`FEWSHOT_TOP_K` (8) nearest that are not already fixed, then the menu, then
the fenced query. The fence is unchanged (only examples moved). The static
path (no embedding server) is untouched.

Measured with bge-m3 Q8 served by `llama-server --embedding --parallel 2
--ctx-size 16384 --batch-size 8192 --ubatch-size 8192` (launch.sh's
`cmd_llama_embed`), on a scratch DB whose pivot index and few-shot index were
rebuilt against that server; prompts built by the new `japanosint
--analysis-prompt <query>` (the pipeline's own selection, budget, menu and
prompt functions), rendered with the chat template and tokenized by
llama-server's `/apply-template` + `/tokenize` — the method of the 12-09
measurement, but with the **Qwen2.5-1.5B tokenizer** (the 27B GGUF is not on
this machine; the same tokenizer is used before and after). Eight searches in
sequence (`8.8.8.8`, `Shinya Yamanaka`, `who owns example.org and is 8.8.8.8
malicious`, `github.com`, `john.doe@example.org`, `Toyota Motor
Corporation`, `+81 3-1234-5678`, `CVE-2021-44228`), each against the one
before:

| | prompt tokens | shared with the previous search | re-evaluated by the next search |
|---|---|---|---|
| before | 4,814 – 8,298 | 1,195 – 1,311 | **3,619 – 7,103** (mean 5,217) |
| after | 5,005 – 8,451 | 2,036 | **2,969 – 6,415** (mean 4,635) |
| no embedding server, before / after | 12,213 – 12,223 | | 192 – 211 / 195 – 211 |

11 % fewer tokens re-evaluated per later search, at +153 – +311 tokens per
prompt (12 examples instead of 10). `--route-eval docs/routing-eval.tsv`
with the embedding server is unchanged: 35/36 bare, 25/27 sentences, 99/103
pivots; mean menu 59 ids; menu budget 30,659–31,704 → 29,997–30,525 bytes
(`JA8089`'s menu 49 → 46 ids, a miss both ways).

**What is left is the menu**, and it is most of it: ~2,900–6,400 tokens of a
later search are the 60-service menu. It shares nothing even between two
searches of one TYPE (`8.8.8.8` then `1.1.1.1`: 3,859 re-evaluated) because
the typed share and the similarity picks are interleaved by score, so the
first line already differs. A stable order for the typed share (listed first,
in a fixed order, then the similarity picks) would make same-type searches
share most of the menu; not done here — the order is a relevance cue to the
model, and that change wants a model run, not only a token count.

### Third pass (2026-12-11), continued: an answer given for ANY entity

**The judge can now be told what a source answers for anything**
(`core/answer_template.{c,h}`, `rj_record_shape` in `core/result_judge.c`,
`native/data/answer-templates.tsv`, `pivot_sweep.py run --impossible` and
`template`, `test_answer_template`). One answer cannot show it is a page
template; a second question can. Every answer now has a SHAPE — an
order-independent hash of its records' text with the entity blanked, request
echoes and engine keys skipped, and values that are only http(s) links dropped
(a session token in a Download link must not make two template answers
differ). `--dispatch` prints it (`shape=<records>:<hex>`), `--rejudge` returns
it. The sweep calls each pivot with two impossible values in its sample's shape
(the first is `probe_hp_batch.py --check-filter`'s, one copy) and compares:
records for both and one shape is `TEMPLATE`. Those rows go in the table, and
the dispatcher judges exactly that (source, records, shape) `not_obtained`,
why `template` — an answer one record or one word different is judged as
before. A missing table demotes nothing.

Measured live (ASan build, 6 jobs, 1 s per host) over every (pivot, type) the
2026-12-06 sweep judged DATA — 1,250 pivots, 2,500 calls
(`docs/answer-template-probe-2026-12-11.tsv`): HONOURED 1,055 (an impossible
value answered nothing), **TEMPLATE 118**, ANSWERS_DIFFER 61, UNMEASURED 16.
The templates are page chrome (language switches, pagination, "Skip to
search"), "not found" / error lines read as data, and ignored filters (the
same 20–300 records for any word: NIH_REPORTER, FR_BODACC, CA_PARLIAMENT,
US_TREASURY_AUCTIONS…). 117 went into the table (TELEGRAM_CHANNEL_PREVIEW's
row was fixed instead).

**False positives, replayed on the recorded sweeps** (`pivot_sweep.py
rejudge`, with and without the table; the difference is the table's): 58 of
2,695 recorded DATA answers change, on 25 pivots, all DATA → NOT_OBTAINED
(12-04 first, 12-04 rerun, 12-06 ×3). Every one was read: chrome (UZ_OPENINFO
`OPENINFO.UZ`, NL_DNB `Nederlands`/`English`, NZ_COMPANIES `Skip to search`,
US_NLRB `Follow`/`Page 2`, EN_LIGHTHOUSE `100`/`次へ`, CUSTOMS_TRADE,
JPX_SHORT_SELLING, NRC_*), records an ignored filter returns for anything
(NIH_REPORTER, FR_BODACC, CA_PARLIAMENT, PL_EZAMOWIENIA_BZP, GULF_REGISTRY,
PHP_RELEASES, RIPESTAT_RPKI_VALIDATION), "not found" lines (HAMDB `NOT_FOUND`,
PY_DNCP `No encontrado`, IHR `count 0`), title/id-key mismatch notices
(IN_GST_TAXPAYER, AT_RIS_JUDGMENTS, US_EPA_ENFORCEMENT_CASES), DATA_EXTRACTOR
echoing `test@example.com` back (the impossible probes share `@example.com`).
None is a real finding about the entity. One is borderline:
GREYNOISE_COMMUNITY's "not observed scanning" for 8.8.8.8 is an honest
negative that now reads not_obtained rather than empty.

**TELEGRAM_CHANNEL_PREVIEW fixed at the row** (`href_must =
"https://t.me/"`, hptest 69/69b): a non-channel name gets t.me's Contact page,
whose telegram.org Download link and `tg://resolve` were the 2-record
"finding" for any word. Now empty; a real channel keeps its link and posts
(`durov` 38 → 30 records, the 8 dropped are telegram.org chrome).
HACKERTARGET_REVERSE_IP and OPENIBAN_VALIDATE (found by the same probe over
batch 70) were cured with `outcome_when` instead of the table.

Not covered: the 1,034 pivots the 12-06 sweep did not judge DATA were not
probed (a template that answers nothing cannot be a false finding, but one
that was refused that day could be); a template whose text varies per call
(a timestamp, a counter) has no stable shape and is not caught; the table is
as old as its measurement — a source that starts honouring its filter keeps a
dead row until the probe is re-run.
