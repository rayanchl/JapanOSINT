# Embedding server and 27B model, measured 2026-12-10/11

**Read this first.** The 27B figures come from a CPU-only container (4 CPUs, ~16 GB RAM) running a 3-bit quantisation (`Qwen3.8-27B-UD-IQ3_XXS`, 10.93 GB), not production's `Q8_0` (29 GB). So:
- the speeds say nothing about production;
- the model's choices are indicative only.

The embedding figures use production's model file (`bge-m3-Q8_0.gguf`, per `launch.sh`).

Both models were served by `llama_cpp.server` from PyPI (llama-cpp-python 0.3.38), not llama.cpp's `llama-server`. This session could not fetch llama.cpp's release binaries. That changes some results; each deviation is named where it applies.

TSVs: `measured-embed-and-27b-2026-12-10-{routing,prefix,27b,relevance}.tsv`.

## 1. Embedding server (bge-m3)

**Index build.**
- Indexing every entity-pivot card (2,285) into `service_vec` on a fresh scratch DB took 1,385 s, about 1.65 cards/s. That was on 2 shared CPUs, with the server at `n_batch 512`.
- The full 259,160-card registry was **not** indexed. At the same rate it would take about 44 h. That figure is an extrapolation, not a measurement.
- Routing chooses phase-1 menus among pivots, so the pivot index is the one search needs.
- A warm `--route-eval` over 63 queries then took 18.6 s.

**Routing quality.** `--route-eval docs/routing-eval.tsv` (63 queries, 103 expected pivots):

| Config | Bare | Sentences | Pivots offered | Menu |
|---|---|---|---|---|
| Typed routing + bge-m3 | 35/36 | 25/27 | 99/103 | mean 59 ids, all 63 ranked by the index |
| `JO_ROUTE_TYPED=0` + bge-m3 | 8/36 | 24/27 | 47/103 | mean 58 ids |
| No embedding server (either setting) | 29/36 | 23/27 | 92/103 | registry order, ~475 ids |

- Typed + bge-m3 matches the 2026-12-04 reading exactly. Its misses:
  - JA8089 (FLIGHT_TRACKER, ADSBDB_AIRCRAFT);
  - Rakuten (COMPANY_SEARCH);
  - Yamanaka (ACADEMIC_SEARCH).
- Similarity alone is much worse on bare entities than registry order, as the routing-eval header predicts: the similarity of "8.8.8.8" to a paragraph of English is noise.

**What a second search re-reads.** These are token counts on the 27B's own tokenizer, for the real phase-1 prompt with a semantic menu. The prompt is built by a scratch C harness linked against the engine's objects: `fewshot_select`, `osint_phase1_menu`, `prompt_analysis_with`.

| Second query, after 8.8.8.8 | Total | Shared prefix | Must evaluate |
|---|---:|---:|---:|
| 8.8.8.8 again | 5,687 | 5,562 | 125 |
| 1.1.1.1 (same type) | 5,902 | 1,551 | 4,351 |
| github.com (other type) | 5,187 | 1,435 | 3,752 |
| sentence, two entities | 5,908 | 1,210 | 4,698 |
| Toyota LEI sentence | 7,952 | 1,210 | 6,742 |

- The fixed prefix is about 1.2–1.6k tokens. These figures were built before main's fixed core of examples (2026-12-11, `docs/history/osintsaas-mechanics.md`), which lifts the shared prefix to about 2,036 tokens. Retrieved examples and menu differ by query, so a different query re-reads 64–85% of its prompt.
- The registry-order reading recorded earlier (122 and 5,143 of 14,534) was a 2.5× longer prompt. That is because a semantic menu is about 59 ids instead of about 475.

**Relevance check.** `--dispatch` on 9 pivots, 4 answers known to be off-topic and 5 on-topic (`-relevance.tsv`):
- **Flagged correctly:** GE_NBG_CURRENCIES(Toyota) and METEIREANN_STATION_OBS(Toyota).
- **Missed:** MEMPOOL_MINING_POOLS(Toyota) was not flagged. 4 of its 20 labels scored ≥ 0.40 against "Toyota". On bge-m3, unrelated pairs score 0.27–0.44 here, so `relevance_sim_min` = 0.40 is too low for this model. The threshold labelling under way will measure the value.
- **Not judged:** JPX_SHORT_SELLING(Toyota) returned site navigation with no labels. Separately, its log shows a pre-existing rule-2 defect: `emitted 25 of 45 matching anchors — 20 DISCARDED by the caller's cap`. That is not fixed here.
- **On-topic answers:** all 5 were left unflagged, which is correct. 4 of them only because they had fewer than 5 records.
- **Resource effect:** a first pass made while the embedding server was busy indexing gave no verdict (15 s embed timeout). Production has a separate `JO_EMBED_QUERY_URL` for this.

## 2. The 27B model, phase 1

**Setup.**
- 4 threads, `n_ctx` 12,288 (16,384 did not fit), KV cache q8_0, flash attention, no AMX weight repack.
- `use_mlock` off. It defaults to on in `llama_cpp.server`, and with it on the cgroup OOM-killed the server during prompt evaluation in five attempts.

**Deviations from the real path.**
- `llama_cpp.server` refuses `response_format.type = json_schema` and has no `/props`. So the engine's five phase-1 request bodies were recorded and replayed through a shim, with the schema sent as `json_object` + schema.
- That grammar applies from the first token. llama-server's is lazy, so any reasoning before the JSON was likely suppressed.
- The bodies themselves are the engine's own: menu, examples, schema enum and sampling.

| Query | Prompt tokens | Prompt eval | Output | Wall | Expected pivots chosen |
|---|---:|---:|---:|---:|---|
| 8.8.8.8 | 5,738 | 677 s | 116 tok, 19.3 s/tok | 2,974 s | 4/4 |
| 1.1.1.1 | 5,950 | 674 s | 97 tok, 8.3 s/tok | 1,482 s | 2/3 (chose SHODAN_INTERNETDB, not the offered SHODAN_SEARCH) |
| github.com | 5,235 | 541 s | 112 tok, 6.7 s/tok | 1,298 s | 4/4 |
| who owns example.org and is 8.8.8.8 malicious | 5,959 | 791 s | 137 tok, 8.7 s/tok | 2,091 s | 2/2, both entities typed right |
| find the company Toyota Motor Corporation and its LEI | 8,003 | 980 s | 76 tok, 9.5 s/tok | 1,711 s | 2/2 (COMPANY_SEARCH, LEI_SEARCH) |

- Every entity was found and typed correctly.
- Every service chosen was on the menu; the schema enum enforces this.
- The first query's slow generation (19 s/token) came with page-cache pressure from the 10.3 GB of file-backed model pages.

**A second search reused nothing.** This is the main finding.
- For each query the server found the shared prefix: 1,596, 1,480 and 1,255 tokens, and 5,958 of 5,959 when one prompt was sent again.
- Each time it logged `prefix-match found but partial kv removal not supported, re-evaluating full prompt`.
- Qwen3.8 is a hybrid architecture (`qwen35`, with recurrent/SSM layers). Recurrent state cannot be truncated back to a prefix the way an attention KV cache can. So on this server every search pays for its whole prompt, even the same search repeated.
- Production uses the same architecture. Whether llama.cpp's `llama-server` recovers the prefix on hybrid models (for example with saved state checkpoints) was **not** measured here.
- The cache-friendly prompt layout (fixed text first, query last; `test_prompt_prefix`) only pays off if it does. The next reading on the production host should check `timings.prompt_n` on a repeated search.

## What is still not covered

- The production Q8_0 model on production hardware, with llama-server and its lazy json_schema grammar.
- Prefix reuse on hybrid models under llama-server.
- The full 259k-card index build.
- Phase 2, synthesis and the graph with a model.
