# Embedding thresholds on bge-m3-Q8_0 (2026-12-23)

The live indexes use `bge-m3-Q8_0` (1024-d); the only earlier reading
(`docs/measured-thresholds-2026-10-23.md`) was taken on
`multilingual-e5-large-q8_0`. This is the first measurement against the live
model, run on a consistent SQLite backup of `data/japanmap.db` (1.66 GB) and
the live bge-m3 server at `http://127.0.0.1:8082`.

**Nothing here is written back to any threshold.**

Raw tool output: `docs/measured-thresholds-bge-m3-2026-12-23.tsv`, produced by

    python3 native/tools/measure_thresholds.py \
        --embed-url http://127.0.0.1:8082 \
        --db /tmp/jo-measure-bge.db --cap 200 \
        --out docs/measured-thresholds-bge-m3-2026-12-23.tsv

The tool reported the model as `models/bge-m3-Q8_0.gguf`.

## 1. The per-key labelled run read UNLABELLED — the live copy has no label pools

The tool's per-key rows are all `UNLABELLED` and it made **0 embedding
requests**. That is a fact about the label sources in this database, not a
finding about any cut-off:

| label pool | rows in the backup |
| --- | --- |
| `intel_items.cluster_id` (simhash) | **48 rows, 48 distinct cluster ids** — one source (`irish-rail-train-positions`), no pair shares a cluster |
| `entities` | **0 rows** |
| `camera_stills` | **0 rows** |

`docs/threshold-labels.jsonl` (human positives for the query↔record/source
keys) does not exist. So none of the per-key `best_cutoff` / precision / recall
columns can be filled on this database without inventing labels, which the
tool deliberately refuses to do.

## 2. What CAN be measured without labels: the unrelated-by-construction band

As in the 2026-10-23 reading, negatives need no human labels: a sentence
question against a record from an unrelated source, and against an unrelated
scheduled source card, is not a match by construction. Using the same
`Embedder` class the tool uses (unit vectors, no query/document prefixes),
against `bge-m3-Q8_0`:

* **Question ↔ unrelated record — 725 pairs**: all 29 `sentence` queries in
  `docs/routing-eval.tsv` × one record from each of 25 sources evenly spaced
  across the 376 sources holding non-collector record text (`title <> ''`,
  excluding `collector-%` rows).
* **Question ↔ unrelated source card — 725 pairs**: the same 29 queries × 25
  `scheduled` cards evenly spaced across the 254,743 cards from
  `native/bin/japanosint --dump-source-cards`.

| pair type | n | min | p05 | p25 | median | p75 | p95 | p99 | max |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| question ↔ unrelated record, cosine | 725 | 0.1148 | 0.1968 | 0.2555 | **0.2980** | 0.3445 | 0.4399 | 0.5111 | **0.5311** |
| question ↔ unrelated record, L2 | 725 | 0.9684 | 1.0584 | 1.1450 | 1.1849 | 1.2203 | 1.2674 | 1.2914 | **1.3306** |
| question ↔ unrelated source card, cosine | 725 | 0.1355 | 0.2230 | 0.2916 | **0.3247** | 0.3634 | 0.4175 | 0.4488 | **0.4636** |

A smaller 300-pair run (12 queries × 25 records, the old sample shape) gives
the same band (cosine 0.1467–0.5311, median 0.2988).

### What the values in force admit of UNRELATED pairs, on bge-m3

| key | in force | unrelated pairs admitted |
| --- | --- | --- |
| `relevance_sim_min` | 0.40 | **59 / 725 = 8.1%** (records) |
| `suggest_min_cos` | 0.50 | **12 / 725 = 1.7%** (records) |
| `resolve_emb_min_cos` | 0.60 | 0 / 725 = 0.0% (records) |
| `repair_sem_cos_floor` | 0.70 | 0 / 725 = 0.0% (records) |
| `entity_vec_cos_floor` | 0.80 | 0 / 725 = 0.0% (records) |
| `alert_sem_threshold` | 0.82 | 0 / 725 = 0.0% (records) |
| `story_tau` | 0.85 | 0 / 725 = 0.0% (records) |
| `route_min_cos` | 0.55 | 0 / 725 = 0.0% (source cards) |
| `corpus_vec_max_distance` | 1.4142 (L2) | **725 / 725 = 100.0%** (max observed L2 1.3306) |

## 3. What this says, and what it does not

* **bge-m3's unrelated band is much lower than e5's.** On e5 the 300
  question↔record pairs scored 0.6874–0.8448 (median 0.7641); on bge-m3 the
  same construction scores 0.1148–0.5311 (median 0.2980). A cosine cut-off
  above ~0.53 now rejects every unrelated pair in this sample, where e5
  needed ~0.85.
* **One shipped cut-off still filters nothing:** `corpus_vec_max_distance`'s
  √2 = 1.4142 L2 ceiling admits 100% of unrelated pairs (observed max
  1.3306), the same finding as on e5.
* **Two cut-offs sit inside the unrelated tail:** `relevance_sim_min` 0.40
  admits 8.1% of unrelated question↔record pairs and `suggest_min_cos` 0.50
  admits 1.7%; the other cosine cut-offs rejected every sampled unrelated
  pair.
* **Rejecting negatives is only half of calibration.** Whether 0.60, 0.70,
  0.80, 0.82, 0.85 or 0.97 also rejects TRUE matches on bge-m3 cannot be
  known without positive pairs labelled independently of these thresholds.
  The e5 story_tau = 0.85 reading does NOT transfer automatically: bge-m3's
  cosine scale is visibly compressed (unrelated pairs are ~0.4 lower), so
  the same numeric cut-off may be stricter on bge-m3. Use
  `native/tools/threshold_label.py` to label positives and
  `measure_thresholds.py --labels` to re-measure before changing any value.
* `entity_vec_cos_floor`, `camera_dup_cosine_min` and `alert_sem_threshold`
  could not be sampled as positives here: `entities` and `camera_stills` are
  empty and no alert rules exist in this backup.

**No threshold value was changed.** The per-key calibration state therefore
remains `uncalibrated-for-bge-m3` (no positive labels on the live model); the
server calibration note now states the measured unrelated band alongside that
fact.
