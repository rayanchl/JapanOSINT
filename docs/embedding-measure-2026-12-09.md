# Embedding server and the production model, measured (2026-12-09)

Both measured on this machine: 4 CPU cores, 15 GB RAM, no GPU, on branch
`claude/japanosint-followups` (main 8e141d86 + the three fixes of that day).
Nothing here is a production configuration; what transfers and what does not
is said per section. Commands are the ones the repository already has; no
code was changed for these measurements.

## Setup, as production runs it

`launch.sh` `cmd_llama_embed`: llama-server (built from source in the
scratchpad) with `bge-m3-Q8_0.gguf`,
`--embedding --parallel 2 --ctx-size 16384 --batch-size 8192 --ubatch-size 8192`,
pooling from the GGUF metadata (`LLAMA_EMBED_POOLING` empty), `:8082`;
`JO_EMBED_URL=http://127.0.0.1:8082`, no query/doc prefixes, model detected
from `/v1/models`. The 2026-12-04 routing figures were taken with the same
model served by llama-cpp-python; this is the first reading through the
llama-server `launch.sh` starts.

## (a) The vector index build

`japanosint --run _svec_index` (the `service_vec_pod` tick, `JO_SVEC_MAX_PER_RUN`
default 4096, pivots first), on a fresh scratch DB:

| | |
|---|---|
| cards in the registry | 259,141 (2,280 pivot, 256,841 scheduled, 20 pod) |
| embedded in the first tick | **4,096 in 316 s** (≈ 13 cards/s), every pivot card included |
| pivot kind ready after the tick | yes (63 of 63 eval queries ranked by the index) |
| scheduled + pod still waiting | 255,045 |

The pivot index — the only part search routing reads — is built in one tick
of about five minutes. The whole registry is not: at the measured rate the
255,045 remaining cards are about **5.5 hours** of this embedding server, so
`GET /api/sources/search` over scheduled sources and
`service_vec_route_sources()` would not be ready on this hardware until then.
That build was not run; the figure is arithmetic from the measured rate, not
a measurement.

## (b) Routing quality, `--route-eval docs/routing-eval.tsv`

Same binary, same DB, 16,384-token analysis context:

| path | bare (36) | sentence (27) | all (63) | expected pivots offered (103) | mean menu |
|---|---|---|---|---|---|
| no embedding server (registry order, ids only) | 27 | 23 | 50 | 89 | 474 ids |
| **embedding server, type-first (default)** | **35** | **25** | **60** | **99** | 59 ids, with descriptions |
| embedding server, `JO_ROUTE_TYPED=0` (similarity only) | 9 | 24 | 33 | 50 | 58 ids |

Identical to the 2026-12-04 llama-cpp-python figures (35/36, 25/27, 99/103;
similarity-only 9/36): serving bge-m3 through llama-server changes nothing.
63 queries scored in 10 s (embedding included). Still missed with the
embedding server: `JA8089` (FLIGHT_TRACKER, ADSBDB_AIRCRAFT), "company
registration details for Rakuten" (COMPANY_SEARCH), "papers by Shinya
Yamanaka" (ACADEMIC_SEARCH). Without it the 13 misses are the domains, URLs,
CVEs, the MD5, the MAC and "weather in Osaka": the typed share cannot place
them inside a 7 KB ids-only budget that registry order fills first.

## (c) Per-query menu and examples, and what a second search re-evaluates

With the embedding server the analysis prompt carries **10 of 90 routing
examples** (the 8 nearest the query by embedding, plus 2 always included) and
**60 of 2,280 pivots with descriptions** (for an IP: 40 labelled for the
type, 20 by similarity). Without it: the same static example block and
**~476 pivots as bare ids** (registry order, 7 KB budget).

Measured on the REAL requests: the four analysis requests the pipeline sent
for `8.8.8.8`, `Shinya Yamanaka`, `who owns example.org and is 8.8.8.8
malicious` and `github.com`, captured on the wire (a logging proxy between the
server and llama-server), rendered with the production model's own chat
template (`/apply-template`) and tokenized by it (`/tokenize`), each compared
with the previous one. llama-server reuses the longest common token prefix.

| | prompt tokens | shared with previous search | re-evaluated by the next search |
|---|---|---|---|
| no embedding server | 12,325 – 12,338 | 12,119 – 12,129 | **196 – 215** |
| embedding server | 4,938 – 7,494 | 1,255 – 1,372 | **3,683 – 6,122** |
| the same query twice (either path) | | all | 0 |

So the embedding server makes the FIRST search 40–60 % cheaper and every
LATER search 17–30× more expensive in prompt evaluation. At the 14.3 tokens/s
prompt evaluation measured below, a second search costs ~14 s of prompt
without the embedding server and **~4.5–7 min with it** on this machine. The
cause is order: since the second pass of 2026-12-07 the examples come before
the menu (`core/prompts.c`), which is right when the examples are static —
and with an embedding server they are not, so the shared prefix ends where the
examples start (~1,300 tokens: rule, instructions, types). The menu after them
differs per query as well, so moving the examples behind the menu would
recover at most the ~2 always-included examples. This was a known open item
("the analysis menu and few-shot block still vary per query when an embedding
server is configured", `docs/history/osintsaas-mechanics.md`); it is now a
number. Nothing was changed: fewer, more relevant examples and a described
menu are what routing quality (b) is bought with, and whether a static
example block would keep that quality has not been measured.

## (d) Relevance check (`relev_check`), live

`japanosint --dispatch <id> <entity>` with `JO_EMBED_URL` set:

| pivot | entity | records | verdict |
|---|---|---|---|
| NSF_AWARDS_SEARCH | graphene | 500 (truncation notice) | none (lexical pass) |
| NSF_AWARDS_SEARCH | Shinya Yamanaka | 21 | **relevance-suspect**: 0 contain the entity, 0 semantically related |
| NHTSA_RECALLS_VEHICLE | 2018 Toyota Camry | 8 | none |
| CINII_RESEARCH_ARTICLES_SEARCH_PIVOT | Shinya Yamanaka | 891 | none |
| JPC_JSTAGE_KEYWORD_PIVOT | graphene | 2,000 (truncation notice) | none |
| OPENFEC_COMMITTEES | Toyota | 0 | not obtained (HTTP 429 on DEMO_KEY) |
| jp-ndl-authority-person | Shinya Yamanaka | 0 | empty |
| JPC_JSTAGE_AUTHOR_PIVOT | 山中伸弥 | 0 | empty |

The one verdict is right: NSF's keyword search answered "Shinya Yamanaka"
with 21 unrelated awards (head-motion CSF dynamics, kaon decays, pollen
records). No false accusation in eight dispatches; too few to say anything
about the 0.40 cut-off, which still has no labelled pairs behind it.

## The production model on this machine

`launch.sh` names **Qwen3.8-27B Q8_0** (`LLAMA_MODEL`, 29 GB) with
`--parallel 2 --ctx-size 32768 --jinja --reasoning-format auto -fa auto`.
Q8 and Q4 (16 GB) do not fit in 15 GB of RAM. The same model's
`unsloth/Qwen3.8-27B-GGUF` **UD-Q2_K_XL (9.95 GB)** downloaded in 146 s and
loaded in 10 s with the production arguments (2 slots × 16,384).

**This is not the production configuration**: a 2-bit quant on 4 CPU cores
with no GPU and the weights barely fitting in RAM. What transfers: prompt
token counts and cache reuse (same tokenizer and chat template as Q8), the
request shape being accepted, and the RATIO of first to later searches. What
does not: absolute speeds, and anything about answer quality — a 2-bit quant
answers worse than Q8, so a wrong entity here would not indict the model and a
right one would not clear it.

Measured:

- **The deployed request shape is accepted** (HTTP 200: chat completions with
  `response_format` json_schema, `cache_prompt`, `id_slot` 0; `/props` read for
  the budget: n_ctx 16,384 per slot).
- **Prompt evaluation 14.3 tokens/s** on the real analysis prompt (`8.8.8.8`,
  5,345 tokens in 373 s); 17.3 tokens/s on a 561-token bench.
- **Generation 1.09 tokens/s** on the bench; **0.33–0.40 tokens/s** inside a
  real search, where the 12.6 GB process, the embedding server, the API server
  and the page cache compete for 15 GB and iowait reached 40–53 % (mmapped
  weights being re-read from disk).
- **No analysis completed inside the pipeline's budget.** The analysis is a
  reasoning call (max_tokens 2,048; the schema applies to the final channel
  only, `core/llm.c`), so it generates its reasoning first: one run had 206
  tokens after 15 minutes and had not reached the answer. With
  `JO_LLM_TIMEOUT_MS=420000` the `8.8.8.8` search timed out
  (`DEGRADED at analysis: llm_timeout`) and reconcile did the right thing
  with nothing from the model: `entity_taken_from_query_shape` and
  IP_GEOLOCATION, IP_REPUTATION, ASN_LOOKUP, REVERSE_DNS assigned by rule, each
  disclosed as a stage NOTICE. The `Shinya Yamanaka` search timed out at 300 s
  still in prompt evaluation (4,138 of 7,494 tokens).
- First vs second analysis (cache reuse): see (c) — token counts, from the
  real requests. The live second search was consistent with them: it
  evaluated from the start of the examples, not from the menu.

A last attempt sent the captured `8.8.8.8` analysis request straight to
llama-server with a 21-minute budget, the API server stopped: 4,837 of its
5,352 prompt tokens were restored from llama-server's cache, 515 evaluated in
47 s — and then **102 tokens of reasoning in 20 minutes (0.08 tokens/s)**,
no answer. That closed the 60-minute box for this model (download, two
pipeline runs, this run).

Whether the json_schema output and reconcile give the right entities and
services **with this model** is therefore not established here: it needs the
model to finish an analysis, which at these speeds is tens of minutes per
query. On the production host (Q8, GPU) it is the measurement to take next,
with the three queries above.

One operational observation: llama-server builds of this vintage keep a
host-RAM prompt cache across slots, and a later request restored ~90 % of an
earlier `8.8.8.8` prompt from it after slot 0 had been overwritten. That RAM
is taken from the same 15 GB; on a host where the weights only just fit,
`--cache-ram` is a knob worth setting deliberately.
