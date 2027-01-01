/* core/osint_dispatch.c — see header. Registry-filtered OSINT dispatcher. */
#include "lib/joclock.h"
#include "osint_dispatch.h"
#include "thresholds.h"         /* operator-tunable similarity cut-offs */
#include "httpclient.h"
#include "llm.h"
#include "prompts.h"
#include "intel.h"          /* intel_sink_rebind — per-service row attribution */
#include "scheduler.h"      /* sched_is_quarantined — the breaker applies here too */
#include "evidence.h"       /* evidence_scope_begin/end */
#include "content_change.h" /* content_change_scope_begin/end */
#include "maint_detect.h"   /* anomaly_detect */
#include "relevance.h"      /* run-time rule-4d check on a pivot's answer */
#include "result_judge.h"   /* data / empty / not_obtained */
#include "answer_template.h" /* answers a source gives for any entity */
#include "service_vec.h"    /* the resolver's embedding fallback asks the router */
#include "qembed.h"
#include "keysapi.h"        /* a workspace's own key for its pivots */
#include "source_family.h"
#include "progress.h"         /* progress_source_begin/_end (no-op outside a search) */
#include "../lib/hpengine.h" /* hp_source_get, hp_run_key_set */
#include "../lib/derive_pivot.h" /* a scheduled row answering an entity */
#include <openssl/crypto.h>  /* OPENSSL_cleanse */
#include <time.h>
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <strings.h>      /* strcasecmp — POSIX; see osint_lookup on id case */
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "lib/joenv.h"

void osint_result_free(osint_result *r) {
  if (!r) return;
  free(r->data); free(r->error); free(r->sources_json); free(r->resolved_from);
  free(r->relevance);
  r->data = r->error = r->sources_json = r->resolved_from = NULL;
  r->relevance = NULL;
  r->resolver = NULL;
}

const char *osint_obtained(const osint_result *r) {
  if (!r || !r->outcome) return "unknown";       /* never dispatched */
  const char *why = r->outcome_why;
  if (!strcmp(r->outcome, "data")) {
    /* A collector that asked the model produced, at best, the model's reading
     * of what it fetched: a claim, not an observation. */
    if (r->llm_calls > 0) return "model_inferred";
    /* No request at all: a local computation or a read of the stored corpus.
     * Neither is a live query, and which one it was is not known here. A run
     * whose every contacted host refused did not obtain its rows from a live
     * answer either, so that is not live_query: it needs a host that ANSWERED. */
    return r->hosts_ok > 0 ? "live_query" : "unknown";
  }
  if (!strcmp(r->outcome, "empty"))
    return r->hosts_ok > 0 ? "live_query" : "unknown";
  /* not_obtained: say WHY nothing was obtained, as precisely as it is known */
  if (!strcmp(why, "not_configured")) return "not_configured";
  if (!strcmp(why, "link_only") || !strcmp(why, "echo_only")) return "link_only";
  if (!strcmp(why, "refused") || !strcmp(why, "says_failed")) return "refused";
  if (r->hosts > 0 && r->hosts_ok == 0) return "refused";
  return "unknown";
}

cJSON *osint_provenance_json(const osint_result *r) {
  cJSON *p = cJSON_CreateObject();
  const char *how = osint_obtained(r);
  cJSON_AddStringToObject(p, "obtained", how);
  if (r && r->host[0]) cJSON_AddStringToObject(p, "host", r->host);
  else cJSON_AddNullToObject(p, "host");
  if (r && r->http_status > 0) cJSON_AddNumberToObject(p, "http_status", r->http_status);
  else cJSON_AddNullToObject(p, "http_status");
  if (r && r->observed_at[0]) cJSON_AddStringToObject(p, "observed_at", r->observed_at);
  else cJSON_AddNullToObject(p, "observed_at");
  cJSON_AddBoolToObject(p, "is_evidence",
                        r && r->success && r->outcome && !strcmp(r->outcome, "data") &&
                        (!strcmp(how, "live_query") || !strcmp(how, "from_cache")));
  return p;
}

int osint_canon(const char *name, char *out, size_t n) {
  /* n==0 must be a safe no-op, not a write into a zero-capacity buffer: `size_t
   * w < n - 1` below underflows n-1 to SIZE_MAX when n==0, and the loop would
   * write past `out` for as long as `name` has bytes. Every current caller
   * passes sizeof(a fixed local buffer), so this has never fired in practice,
   * but the function is public API (osint_dispatch.h) and must not assume it
   * always will. */
  if (n == 0) return 0;
  if (!name) { out[0] = 0; return 0; }
  while (*name == ' ' || *name == '\t' || *name == '\n' || *name == '\r') name++;
  size_t w = 0;
  for (; name[w] && w < n - 1; w++) out[w] = (char)toupper((unsigned char)name[w]);
  while (w && (out[w-1]==' '||out[w-1]=='\t'||out[w-1]=='\n'||out[w-1]=='\r')) w--;
  out[w] = 0;
  return w > 0;
}

/* Unified: ANY registered source is OSINT-dispatchable (a JapanOSINT
 * collector and an OSINTsaas service are indistinguishable here).
 *
 * CASE. `canon` has been UPPERCASED by osint_canon(), and registry_get() is a
 * strcmp hash — so a source whose id contains a lower-case letter could never
 * be found here at all. That held for 9,941 of 18,884 ids, and it was
 * invisible because every hand-written service in the osint collector happens
 * to be spelled in capitals, so the two conventions never met. They met when
 * 16 generated entity pivots were admitted to this path (registry.c's
 * NEVER-RUNS note): `cve-program-record-api` canonicalises to
 * `CVE-PROGRAM-RECORD-API`, missed, and osint_resolve_near() could not rescue
 * it either — a pure case difference has an edit distance of one per letter,
 * 22 for that id, against a ceiling of 2.
 *
 * A case difference is not a near miss to be guessed at; it is the same id. So
 * it is resolved HERE rather than in the near resolver, and the caller is not
 * told its name was corrected. Exact match still wins, and the fallback
 * resolves only a UNIQUE case-fold match — `RELIEFWEB` (an osint pivot) and
 * `reliefweb` (a scheduled government feed) are two different sources that
 * differ only in case, and guessing between them is exactly what this repo
 * refuses to do elsewhere. The pivot gate in the caller still applies, so a
 * case-resolved scheduled feed is refused as `not_a_pivot` — which is the
 * accurate answer, where `not_implemented` was not. */
static const source_def *osint_lookup(const char *canon) {
  const source_def *exact = registry_get(canon);
  if (exact) return exact;
  if (!canon || !*canon) return NULL;
  const source_def **all = registry_all();
  int cnt = registry_count();
  const source_def *fold = NULL;
  for (int i = 0; i < cnt; i++) {
    if (!all[i] || !all[i]->id || strcasecmp(all[i]->id, canon) != 0) continue;
    if (fold) return NULL;                 /* ambiguous: refuse, never guess */
    fold = all[i];
  }
  return fold;
}

/* ---- resolving a name the registry does not have -------------------------
 *
 * The model picks service names from an enum built out of the live registry,
 * so a miss should be impossible — and yet a miss was the one outcome this
 * function had no answer for: `not_implemented`, end of story, for
 * `DOMAIN_WHOIS_LOOKUP` as much as for `ASK_THE_ORACLE`. The static-schema
 * fallback path (pipeline.c, when both dynamic schemas fail) can genuinely put
 * a retired name in front of the model, and a client calling POST /api/search
 * by hand can misspell anything.
 *
 * The rule this implements: resolve ONLY when there is exactly one obvious
 * candidate, and always say that a substitution happened.
 *
 *   1. Structural normalisation — '-' and ' ' become '_', a trailing _LOOKUP,
 *      _SEARCH, _CHECK, _API or _PIVOT is dropped, doubled underscores
 *      collapse. `domain-whois` and `DOMAIN_WHOIS_LOOKUP` both land on
 *      DOMAIN_WHOIS. This is spelling, not guessing.
 *   2. Edit distance ≤ 2 over registered ids of similar length, accepted only
 *      when the best candidate is strictly better than the second best. Two
 *      equally-near names mean we do not know which was meant, and answering
 *      would be a coin flip presented as a result. The budget shrinks with
 *      the name (resolve_edit_budget): two edits in a three-letter id is most
 *      of the id, and `ENS` was answered by `DNS` (audit 2026-12-12).
 *
 * There is deliberately no fuzzy substring rule ("contains WHOIS"): it matches
 * a dozen services and picks by registry order, which is precisely the bias
 * service_vec.c exists to remove. An embedding-ranked variant belongs in the
 * ROUTER (service_vec_catalogue), where the query is a question and ranking is
 * the job; here the input is a name that was meant to be exact. */
static void resolve_normalise(const char *in, char *out, size_t n) {
  size_t w = 0;
  for (size_t i = 0; in[i] && w + 1 < n; i++) {
    char c = in[i];
    if (c == '-' || c == ' ' || c == '.') c = '_';
    if (c == '_' && (w == 0 || out[w-1] == '_')) continue;   /* collapse */
    out[w++] = (char)toupper((unsigned char)c);
  }
  while (w && out[w-1] == '_') w--;
  out[w] = 0;
  static const char *const SUFFIX[] = { "_LOOKUP", "_SEARCH", "_CHECK",
                                        "_API", "_PIVOT", "_QUERY", NULL };
  for (int i = 0; SUFFIX[i]; i++) {
    size_t sl = strlen(SUFFIX[i]);
    if (w > sl + 2 && !strcmp(out + w - sl, SUFFIX[i])) { out[w - sl] = 0; break; }
  }
}

/* Levenshtein, bounded: returns `max + 1` as soon as the whole row exceeds the
 * bound, so a 16,000-id scan stays cheap. */
static int resolve_edit(const char *a, const char *b, int max) {
  int la = (int)strlen(a), lb = (int)strlen(b);
  if (la - lb > max || lb - la > max) return max + 1;
  if (lb > 96) return max + 1;
  int prev[97], cur[97];
  for (int j = 0; j <= lb; j++) prev[j] = j;
  for (int i = 1; i <= la; i++) {
    cur[0] = i;
    int best = cur[0];
    for (int j = 1; j <= lb; j++) {
      int cost = (a[i-1] == b[j-1]) ? 0 : 1;
      int v = prev[j] + 1;
      if (cur[j-1] + 1 < v) v = cur[j-1] + 1;
      if (prev[j-1] + cost < v) v = prev[j-1] + cost;
      cur[j] = v;
      if (v < best) best = v;
    }
    if (best > max) return max + 1;
    for (int j = 0; j <= lb; j++) prev[j] = cur[j];
  }
  return prev[lb];
}

/* How many edits a name of this length may be from a registered id and still
 * be "the same name, misspelt": none under 5 characters, one under 10, two
 * from there. A short id differs from its neighbours by one or two letters
 * BY DESIGN (ENS / DNS / NS), so a near miss there is another service. */
static int resolve_edit_budget(size_t len) {
  return len < 5 ? 0 : len < 10 ? 1 : 2;
}

/* Defined with the routing catalogue below; the resolver needs the same rule. */
static int is_entity_pivot(const source_def *d);

/* ONLY ENTITY PIVOTS ARE CANDIDATES. The loop below used to consider every
 * registered id — ~8k of them, most of them SCHEDULED bulk rows that fetch the
 * same collection whatever entity they are handed. A name one edit away from
 * such a row would then answer "what do we have on X" with a whole bulk feed
 * attributed to X: house rule 4d's confident wrong answer, reached by a typo.
 * A name that is meant to be pivoted on an entity can only mean a pivot. */
int osint_resolve_near(const char *canon, char *out, size_t n) {
  if (!canon || !*canon || !out || n == 0) return 0;
  char norm[128];
  resolve_normalise(canon, norm, sizeof norm);
  if (!*norm) return 0;

  const source_def *hit = registry_get(norm);
  if (hit && strcmp(hit->id, canon) && is_entity_pivot(hit)) {  /* (1) spelling */
    snprintf(out, n, "%s", hit->id);
    return 1;
  }

  const source_def **all = registry_all();          /* (2) one clear winner */
  int budget = resolve_edit_budget(strlen(norm));
  if (budget <= 0) return 0;             /* too short to call anything a typo */
  int cnt = registry_count(), best = budget + 1, bestn = 0;
  const char *bestid = NULL;
  for (int i = 0; i < cnt; i++) {
    if (!all[i] || !all[i]->id || !is_entity_pivot(all[i])) continue;
    int d = resolve_edit(norm, all[i]->id, budget);
    if (d > budget) continue;
    if (d < best) { best = d; bestid = all[i]->id; bestn = 1; }
    else if (d == best) bestn++;
  }
  if (!bestid || bestn != 1) return 0;   /* nothing near, or a tie: say so */
  snprintf(out, n, "%s", bestid);
  return 1;
}

/* ── the embedding fallback ──────────────────────────────────────────────
 *
 * The note above keeps fuzzy matching out of this resolver because a fuzzy
 * rule that picks by registry order is a coin flip. An embedding match is not
 * registry order — but it is still a guess at what a name MEANT, so it runs
 * only where spelling found nothing (or a tie), asks the router's own public
 * query (service_vec_catalogue: the same index, the same model gate, entity
 * pivots only) for a handful of candidates, and accepts one only when it is
 * both close to the name and clearly closer than the runner-up. A near-tie is
 * "we do not know", exactly as it is for edit distance. The vectors scored
 * are the router's stored ones, read through lib/vecindex; service_vec.c is
 * not touched. */
#define RESOLVE_EMB_K        5      /* candidates asked of the router        */
/* The winner must be at least resolve_emb_min_cos near (default 0.60) and
 * resolve_emb_margin nearer than #2 (default 0.10) — both operator-tunable,
 * core/thresholds.c (JO_RESOLVE_EMB_MIN_COS / JO_RESOLVE_EMB_MARGIN). */

/* A read-only view of the router's table (never registered, never written). */
static const vecindex_spec resolve_svec_view = {
  .name = "service", .table = SVEC_TABLE, .key_col = "id",
  .meta_table = SVEC_META_TABLE };

static int resolve_by_embedding(db_handle *db, const char *canon, char *out,
                                size_t n) {
  if (!db || !qembed_enabled()) return 0;            /* inert */
  char norm[128];
  resolve_normalise(canon, norm, sizeof norm);
  if (!*norm) return 0;
  /* DOMAIN_WHOIS_OWNER -> "domain whois owner": the words the cards hold. */
  char words[160];
  const char *px = getenv("JO_EMBED_QUERY_PREFIX");  /* as service_vec.c does */
  int w = snprintf(words, sizeof words, "%s", px ? px : "");
  for (size_t i = 0; norm[i] && w + 1 < (int)sizeof words; i++)
    words[w++] = norm[i] == '_' ? ' ' : (char)tolower((unsigned char)norm[i]);
  words[w] = 0;

  char **ids = NULL; int nids = 0;
  char *cat = service_vec_catalogue(db, words + (px ? strlen(px) : 0),
                                    RESOLVE_EMB_K, NULL, &ids, &nids);
  free(cat);
  if (!ids || nids <= 0) { service_vec_free_ids(ids, nids); return 0; }

  const char *texts[1] = { words };
  float *qv = NULL; int qd = 0; llm_status st;
  if (qembed_texts(texts, 1, &qv, &qd, &st) != 0) {
    service_vec_free_ids(ids, nids);
    return 0;
  }
  double best = -2, second = -2;
  int bi = -1;
  for (int i = 0; i < nids; i++) {
    float *v = NULL; int d = 0;
    if (vecindex_load(db, &resolve_svec_view, ids[i], &v, &d) != 0 || d != qd) {
      free(v);
      continue;
    }
    double c = vec_cosine(qv, v, d);
    free(v);
    if (c > best) { second = best; best = c; bi = i; }
    else if (c > second) second = c;
  }
  free(qv);
  int ok = bi >= 0 && best >= threshold_get("resolve_emb_min_cos") &&
           (second < -1 || best - second >= threshold_get("resolve_emb_margin"));
  const source_def *hit = ok ? registry_get(ids[bi]) : NULL;
  ok = hit && is_entity_pivot(hit);
  if (bi >= 0)
    fprintf(stderr, "[dispatch] embedding resolver: \"%s\" nearest %s "
                    "cos=%.3f, runner-up %.3f — %s\n", canon, ids[bi], best,
            second < -1 ? 0.0 : second, ok ? "accepted" : "not clear, refused");
  if (ok) snprintf(out, n, "%s", hit->id);
  service_vec_free_ids(ids, nids);
  return ok;
}

int osint_resolve_near_db(db_handle *db, const char *canon, char *out, size_t n,
                          int *by_emb) {
  if (by_emb) *by_emb = 0;
  if (osint_resolve_near(canon, out, n)) return 1;   /* spelling first */
  if (!canon || !*canon || !out || n == 0) return 0;
  /* A name too short for even one edit (under 5 characters: ENS, DNS, NS)
   * is a name whose neighbours are OTHER services by design; meaning is no
   * better a guide there than spelling, so nothing is substituted. */
  { char norm[128];
    resolve_normalise(canon, norm, sizeof norm);
    if (resolve_edit_budget(strlen(norm)) <= 0) return 0; }
  if (!resolve_by_embedding(db, canon, out, n)) return 0;
  if (by_emb) *by_emb = 1;
  return 1;
}

int osint_is_implemented(const char *name) {
  char c[JO_SOURCE_ID_MAX];
  return osint_canon(name, c, sizeof c) && osint_lookup(c) != NULL;
}

int osint_handler_key(const char *name, char *out, size_t n) {
  return osint_canon(name, out, n);   /* unified: canonical id == key (v1) */
}

/* Append `s` to a growing heap buffer, doubling as needed. On OOM the buffer is
 * freed and *buf set NULL (caller checks). */
static void sl_append(char **buf, size_t *len, size_t *cap, const char *s) {
  if (!*buf) return;
  size_t sl = strlen(s);
  if (*len + sl + 1 > *cap) {
    while (*len + sl + 1 > *cap) *cap *= 2;
    char *p = realloc(*buf, *cap);
    if (!p) { free(*buf); *buf = NULL; return; }
    *buf = p;
  }
  memcpy(*buf + *len, s, sl + 1);
  *len += sl;
}

/* WHICH SOURCES ARE ACTUALLY ROUTABLE BY THE ANALYSIS LLM.
 *
 * The filter used to be `collector == "osint"` alone, and the comment above it
 * claimed that already excluded "scheduled map-layer collectors [that] are not
 * entity-dispatchable and would only be noise". It did not. 2,642 of the 4,177
 * sources tagged collector="osint" declare update_interval_sec > 0 — they are
 * SCHEDULED bulk feeds (gnews-mon-*, DELPHI_EPIDATA_*, ES_AEMPS_CIMA_*) that
 * fetch the same body whatever entity you hand them. Recommending one as the
 * answer to "who owns example.com" routes an entity at a feed that cannot
 * pivot on it.
 *
 * House rule 3 states the distinction this restores: a row is an entity pivot
 * because it takes an entity token, and a row is scheduled because it declares
 * an interval. update_interval_sec == 0 is the registry's own word for
 * "on-demand pivot", which is exactly the set this catalogue is for. */
static int is_entity_pivot(const source_def *d) {
  return registry_is_entity_pivot(d);     /* the ONE rule — source.h */
}

/* THE PROMPT IS A CONSUMER THAT PHYSICALLY CANNOT TAKE EVERYTHING.
 *
 * This catalogue was emitted in full — every entity-pivot service, each with
 * its whole description — straight into the phase-1 analysis prompt. Measured
 * on this registry that is a 207,353-token request, and llama-server answers
 * it with
 *
 *   request (207353 tokens) exceeds the available context size (16384 tokens)
 *
 * on EVERY search, with every model, at every realistic context size. The
 * analysis call therefore never once succeeded; llm_chat returned NULL,
 * core/pipeline.c read that as "no entities", and the whole investigation
 * collapsed to one keyword corpus lookup while reporting a clean completed
 * run. That is the actual reason the search tab's LLM "was not firing", and it
 * was invisible because nothing looked at WHY the call failed.
 *
 * docs/SOURCE_EXHAUSTIVENESS.md's carve-out applies exactly here: an LLM
 * prompt may bound its own view, but the bound must be the consumer's, it must
 * be explicit, and it must be stated in-band. So the catalogue degrades in
 * announced steps rather than being cut off mid-list:
 *
 *   1. every service WITH its description, when that fits the budget;
 *   2. else every service as a BARE ID, with a line saying the descriptions
 *      were dropped — losing prose about 1,535 services is a far smaller loss
 *      than losing 90% of the services, and every one stays recommendable;
 *   3. else as many ids as fit, with a line saying K of N.
 *
 * The caller gets `note` back so the run can report which step it took instead
 * of the model quietly routing from a partial menu.
 *
 * WHAT STEP 3 COSTS, SO NOBODY REACHES FOR THIS KNOB BLIND. Truncation takes
 * the FIRST K in registry order, and registry order is link order: the
 * batch-generated regional registries register first and the hand-written
 * entity services register LAST. Measured over 1,535 pivots, DNS_RECORDS was
 * #1201, IP_GEOLOCATION #1288, JP_CORPUS_LOOKUP #1293, SOCIAL_EMAIL #1484 and
 * DOMAIN_WHOIS #1529 — the exact indices drift with every batch, the position
 * at the tail does not. So lowering the budget past step 2 drops precisely the
 * services a person typically wants. Step 2 exists so that shrinking the
 * prompt does not have to mean shrinking the menu; prefer dropping
 * descriptions, and treat step 3 as the last resort it is. */
/* The most the catalogue may spend and still leave a request the server can
 * accept — measured from its real context (see osint_set_catalogue_budget).
 * 0 = nobody measured. */
static int g_budget_ceiling;

void osint_set_catalogue_budget(int chars) {
  g_budget_ceiling = chars > 0 ? chars : 0;
}

static int catalogue_budget_chars(void) {
  int v = jo_env_int_strict("JO_PROMPT_SERVICE_CATALOGUE_CHARS", 0, 1, INT_MAX);
  if (v > 0) {
    /* AN OPERATOR'S NUMBER IS RESPECTED UP TO WHAT THE SERVER CAN ACTUALLY
     * ACCEPT, AND THE CLAMP IS ANNOUNCED.
     *
     * "Explicit config always wins" sounds like respect and is not: this repo's
     * own .env carries JO_PROMPT_SERVICE_CATALOGUE_CHARS=32768, written when
     * 32 KB was the default and the preamble was ~9 KB. The preamble is now
     * ~32 KB, so honouring that line builds a 64,674-byte prompt against a
     * 16,384-token context and llama-server answers 400 — EVERY search
     * degrades. Obeying the number defeats the intent behind it, which was
     * "show the model a big menu", not "fail".
     *
     * So the value is honoured until it would make the request impossible,
     * then clamped — loudly, once, naming the line to edit. */
    if (g_budget_ceiling > 0 && v > g_budget_ceiling) {
      static int told;
      if (!told) {
        told = 1;
        fprintf(stderr,
          "[dispatch] JO_PROMPT_SERVICE_CATALOGUE_CHARS=%d exceeds what this "
          "LLM server can accept (%d bytes once the prompt around the "
          "catalogue is counted); using %d. The request would otherwise be "
          "refused with HTTP 400 and the analysis stage would degrade. Lower "
          "or remove that line in .env to silence this.\n",
          v, g_budget_ceiling, g_budget_ceiling);
      }
      return g_budget_ceiling;
    }
    return v;
  }
  if (g_budget_ceiling > 0) return g_budget_ceiling;
  /* THE DEFAULT IS A FLOOR, NOT AN ESTIMATE.
   *
   * This used to be 32768, justified as "≈ 8k tokens; with the ~9 KB few-shot
   * preamble the request lands near 11k tokens, inside the 16384 default
   * context". That was true when written and silently stopped being true as
   * the preamble grew to ~32 KB: measured 2026-09-13 the finished prompt was
   * 64,674 bytes against n_ctx 16,384 and llama-server answered HTTP 400,
   * killing the analysis stage for EVERY query (the prompt size is dominated
   * by the catalogue and the examples, not by what the user typed).
   *
   * So the number that matters is now computed per call from the server's own
   * n_ctx minus the MEASURED preamble (core/pipeline.c), and this constant is
   * only what remains when there is no server to ask. It is deliberately small
   * enough to fit a 16k context alongside a 32 KB preamble rather than large
   * enough to look generous. */
  return 12288;
}

/* The ORDER in which entity pivots are offered when the menu is bounded.
 * The bounded menu keeps the FIRST K, and the registry's link order puts the
 * hand-written pivots (collector "osint_<category>": DNS_RECORDS, DOMAIN_WHOIS,
 * JP_CORPUS_LOOKUP …) at the tail, so they were the first dropped while the
 * ~tens of thousands of generated rows beside them filled the budget. They come
 * first now, each group in registry order. Used by BOTH the printed catalogue
 * and the schema enum, because "the first N" must be the same N in both. When
 * nothing is cut the order is immaterial. Returns the pivot count; `idx` must
 * hold registry_count() ints. */
/* An entity pivot the MENU may offer: every pivot except a platform member,
 * which is offered as its family (core/source_family.h). Members stay
 * dispatchable by id — this governs what the model is shown, not what runs. */
static int is_offered_pivot(const source_def *d) {
  return is_entity_pivot(d) && !source_family_of(d->id);
}

static int pivot_order(int *idx) {
  const source_def **all = registry_all();
  int n = registry_count(), k = 0;
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < n; i++) {
      if (!is_offered_pivot(all[i])) continue;
      int hand = all[i]->collector && !strncmp(all[i]->collector, "osint_", 6);
      if ((pass == 0) == hand) idx[k++] = i;
    }
  return k;
}

char *osint_services_list_bounded(osint_catalogue_note *note) {
  const source_def **all = registry_all();
  int n = registry_count();
  int budget = catalogue_budget_chars();

  int total = 0;
  size_t full_len = 0;
  for (int i = 0; i < n; i++) {
    if (!is_offered_pivot(all[i])) continue;
    total++;
    const char *desc = (all[i]->description && *all[i]->description)
                         ? all[i]->description : "(no description)";
    full_len += strlen(all[i]->id) + strlen(desc) + 16;
  }
  int with_desc = (full_len <= (size_t)budget);

  size_t cap = 4096, len = 0;
  char *buf = malloc(cap);
  int *order = malloc((size_t)(n > 0 ? n : 1) * sizeof *order);
  if (!buf || !order) { free(buf); free(order); return NULL; }
  buf[0] = 0;
  int shown = 0;
  int norder = pivot_order(order);
  for (int oi = 0; oi < norder; oi++) {
    const source_def *d = all[order[oi]];
    /* Stop on the budget rather than half-writing a line: a truncated service
     * id is a name that does not exist, and the model would route to it. */
    size_t need = strlen(d->id) + 2;
    const char *desc = NULL;
    if (with_desc) {
      desc = (d->description && *d->description) ? d->description
                                                 : "(no description)";
      need += strlen(desc) + 12;
    }
    if (len + need > (size_t)budget) break;
    sl_append(&buf, &len, &cap, d->id);
    if (with_desc) {
      sl_append(&buf, &len, &cap, " \xE2\x80\x94 "); /* " — " (em dash, UTF-8) */
      sl_append(&buf, &len, &cap, desc);
      sl_append(&buf, &len, &cap, d->free_tier ? " (free)\n" : " (paid)\n");
    } else {
      sl_append(&buf, &len, &cap, "\n");
    }
    if (!buf) { free(order); return NULL; }   /* OOM mid-build */
    shown++;
  }
  free(order);

  /* Say it IN the prompt. The model is told what it is not being shown, so it
   * routes knowing the menu is partial instead of assuming it saw everything —
   * the same in-band labelling results_view_for_prompt() applies to records. */
  char banner[384];
  if (shown < total)
    snprintf(banner, sizeof banner,
      "\n[CATALOGUE BOUNDED: showing %d of %d registered entity-pivot "
      "services (hand-written pivots first, then registry order)%s. Services "
      "not listed here are NOT available for this answer: recommend only from "
      "what is listed.]\n",
      shown, total, with_desc ? "" : ", as bare ids with descriptions omitted "
                                     "so that every service stays listed");
  else if (!with_desc)
    snprintf(banner, sizeof banner,
      "\n[CATALOGUE BOUNDED: all %d registered entity-pivot services are "
      "listed, as bare ids — their descriptions did not fit the prompt "
      "budget and were omitted, not the services.]\n", total);
  else
    banner[0] = '\0';
  if (banner[0]) sl_append(&buf, &len, &cap, banner);

  if (note) {
    note->total        = total;
    note->shown        = shown;
    note->descriptions = with_desc;
    note->truncated    = (shown < total);
  }
  return buf;
}

char *osint_services_list(void) { return osint_services_list_bounded(NULL); }

/* cJSON array of the entity-pivot service ids the schema enum may contain.
 *
 * `limit` > 0 takes the FIRST `limit` of them, which is exactly the set
 * osint_services_list_bounded() printed — both walk pivot_order() with the
 * same predicate, so "the first N" is the same N in both places.
 * That equality is the point: the enum is what the model is ALLOWED to say and
 * the catalogue is what it was TOLD about, and letting those two disagree
 * means either offering names it was never shown the meaning of, or rejecting
 * names it was explicitly offered. 0 means no limit. */
static cJSON *osint_service_id_array(int limit) {
  cJSON *a = cJSON_CreateArray();
  const source_def **all = registry_all();
  int n = registry_count(), taken = 0;
  int *order = malloc((size_t)(n > 0 ? n : 1) * sizeof *order);
  if (!order) return a;
  int norder = pivot_order(order);
  for (int oi = 0; oi < norder; oi++) {
    if (limit > 0 && taken >= limit) break;
    cJSON_AddItemToArray(a, cJSON_CreateString(all[order[oi]]->id));
    taken++;
  }
  free(order);
  return a;
}

/* The first `limit` entity-pivot ids in pivot_order() — the SAME ids
 * osint_services_list_bounded() printed when it reported `shown == limit`, as
 * strings the caller owns (service_vec_free_ids-compatible: free each, then
 * the array). Exists so the registry-order menu can be inspected and scored
 * (`japanosint --route-eval`) without a second walk that could disagree with
 * the first. Returns the count; 0 with *out NULL on OOM or an empty
 * registry. limit <= 0: all. */
int osint_service_ids_first(int limit, char ***out) {
  if (!out) return 0;
  *out = NULL;
  cJSON *a = osint_service_id_array(limit);
  int n = a ? cJSON_GetArraySize(a) : 0;
  char **ids = n > 0 ? calloc((size_t)n, sizeof *ids) : NULL;
  int k = 0;
  cJSON *it;
  if (ids) cJSON_ArrayForEach(it, a)
    if (cJSON_IsString(it) && (ids[k] = strdup(it->valuestring))) k++;
  cJSON_Delete(a);
  if (!k) { free(ids); return 0; }
  *out = ids;
  return k;
}

/* The enum builder both public entry points share. `ids` is the permitted
 * vocabulary and is consumed here. Split out so the semantic router can pass
 * the exact ids IT listed: the schema is what the model is ALLOWED to answer
 * and the catalogue is what it was SHOWN, and those two sets diverging is a
 * silent failure — the model would read about a service it cannot name. */
static char *osint_schema_with_ids(cJSON *ids) {
  const char *base = schema_load("osint_analysis");
  if (!base || !*base) { cJSON_Delete(ids); return NULL; }
  cJSON *s = cJSON_Parse(base);
  if (!s) { cJSON_Delete(ids); return NULL; }
  cJSON *props = cJSON_GetObjectItem(s, "properties");

  /* properties.recommended_services.items.enum */
  cJSON *rs = props ? cJSON_GetObjectItem(props, "recommended_services") : NULL;
  cJSON *rsi = rs ? cJSON_GetObjectItem(rs, "items") : NULL;
  if (rsi) {
    cJSON_DeleteItemFromObject(rsi, "enum");
    cJSON_AddItemToObject(rsi, "enum", cJSON_Duplicate(ids, 1));
  }
  /* properties.entities.items.properties.services.items.enum */
  cJSON *ent = props ? cJSON_GetObjectItem(props, "entities") : NULL;
  cJSON *enti = ent ? cJSON_GetObjectItem(ent, "items") : NULL;
  cJSON *entp = enti ? cJSON_GetObjectItem(enti, "properties") : NULL;
  cJSON *esvc = entp ? cJSON_GetObjectItem(entp, "services") : NULL;
  cJSON *esvci = esvc ? cJSON_GetObjectItem(esvc, "items") : NULL;
  if (esvci) {
    cJSON_DeleteItemFromObject(esvci, "enum");
    cJSON_AddItemToObject(esvci, "enum", cJSON_Duplicate(ids, 1));
  }

  cJSON_Delete(ids);
  char *out = cJSON_PrintUnformatted(s);
  cJSON_Delete(s);
  return out;
}

char *osint_analysis_schema_dynamic_limited(int limit) {
  return osint_schema_with_ids(osint_service_id_array(limit));
}

/* What an enum built from a menu may name: an entity pivot, or a scheduled
 * row the dispatcher will run as a DERIVED pivot (osint_derived_pivot, the
 * dispatcher's own rule). The menus list derived pivots in a section of their
 * own; an id the dispatcher would refuse is never admitted. */
static int schema_may_name(const source_def *d) {
  char url[4096];
  return is_entity_pivot(d) || osint_derived_pivot(d, url, sizeof url, NULL);
}

/* The semantic router's counterpart: the vocabulary is exactly the `n` ids it
 * put in the catalogue, in the order it ranked them. An id that is not a
 * registered entity pivot is skipped rather than trusted — the enum must never
 * be able to name something the dispatcher cannot run. */
char *osint_analysis_schema_dynamic_ids(const char *const *ids, int n) {
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    if (!ids[i]) continue;
    const source_def *d = registry_get(ids[i]);
    if (d && schema_may_name(d)) cJSON_AddItemToArray(a, cJSON_CreateString(ids[i]));
  }
  if (cJSON_GetArraySize(a) == 0) { cJSON_Delete(a); return NULL; }
  return osint_schema_with_ids(a);
}

/* The follow-up round's answer shape, built here rather than read from a
 * file because its only variable part is the enum, and the enum is the point:
 * what the model may name is exactly the menu it was shown that round. */
static char *osint_phase2_schema_with_ids(cJSON *ids) {
  if (!ids || cJSON_GetArraySize(ids) == 0) { cJSON_Delete(ids); return NULL; }
  cJSON *s = cJSON_CreateObject();
  cJSON_AddStringToObject(s, "type", "object");
  cJSON *p = cJSON_AddObjectToObject(s, "properties");
  cJSON_AddStringToObject(cJSON_AddObjectToObject(p, "needs_newphase"),
                          "type", "boolean");
  cJSON_AddStringToObject(cJSON_AddObjectToObject(p, "reason"), "type", "string");
  cJSON *cs = cJSON_AddObjectToObject(p, "chain_services");
  cJSON_AddStringToObject(cs, "type", "array");
  cJSON *it = cJSON_AddObjectToObject(cs, "items");
  cJSON_AddStringToObject(it, "type", "object");
  cJSON *ip = cJSON_AddObjectToObject(it, "properties");
  cJSON *svc = cJSON_AddObjectToObject(ip, "service");
  cJSON_AddStringToObject(svc, "type", "string");
  cJSON_AddItemToObject(svc, "enum", ids);              /* takes ownership */
  static const char *const str_fields[] = { "entity", "entity_type",
                                            "source_service" };
  for (int i = 0; i < 3; i++)
    cJSON_AddStringToObject(cJSON_AddObjectToObject(ip, str_fields[i]),
                            "type", "string");
  static const char *const ireq[] = { "service", "entity", "entity_type",
                                      "source_service" };
  cJSON_AddItemToObject(it, "required", cJSON_CreateStringArray(ireq, 4));
  static const char *const req[] = { "needs_newphase", "reason",
                                     "chain_services" };
  cJSON_AddItemToObject(s, "required", cJSON_CreateStringArray(req, 3));
  char *out = cJSON_PrintUnformatted(s);
  cJSON_Delete(s);
  return out;
}

char *osint_phase2_schema_dynamic_ids(const char *const *ids, int n) {
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    if (!ids[i]) continue;
    const source_def *d = registry_get(ids[i]);
    if (d && schema_may_name(d)) cJSON_AddItemToArray(a, cJSON_CreateString(ids[i]));
  }
  return osint_phase2_schema_with_ids(a);
}

char *osint_phase2_schema_dynamic_limited(int limit) {
  return osint_phase2_schema_with_ids(osint_service_id_array(limit));
}

/* dual sink: persist through the real intel_sink (live intel_items) AND
 * capture the emitted result JSON for the pipeline's Phase-2 chaining. */
typedef struct { char *name; int records; } src_acc;

typedef struct {
  intel_sink  base;          /* what the source sees */
  intel_sink *real;          /* the true intel_sink (may be NULL) */
  /* captured result JSON — EVERY emitted payload, in emit order. Keeping only
   * the last one (what this did before) silently discarded N-1 of N fetched
   * records at the dispatcher seam; see docs/SOURCE_EXHAUSTIVENESS.md. */
  cJSON      *caps;          /* JSON array, created lazily */
  /* `collector-*-notice` payloads (intel_item_is_notice): kept — nothing the
   * service emitted is discarded — but APART from the records, because a
   * notice is data about the run and not a finding. A keyless pivot whose only
   * emit was its needs-credential notice used to come back success=1,
   * records=1, confidence 70, fetch_log ok. */
  cJSON      *notes;         /* JSON array, created lazily */
  int         n_emit;      /* RECORDS the sink accepted (notices excluded) */
  int         n_notices;   /* notices the sink accepted */
  int         n_refused;   /* rows the sink refused (emit() < 0) */
  char        notice_status[48];  /* first collector-status-notice's status */
  int         any_new;
  /* per-emit source attribution, deduped by name (empty name = "the service
   * itself", resolved to the canonical id at finalize). */
  src_acc    *srcs;
  int         n_srcs, cap_srcs;
  /* the first RELEV_SAMPLE_MAX accepted records, for relev_check() */
  relev_sample rs;
  /* every accepted RECORD judged by core/result_judge.c, against the entity
   * the pivot was asked about (`entity`, may be NULL) */
  rj_tally    tally;
  const char *entity;
  /* the running row's hpengine `outcome_when`, or NULL: the row's declaration
   * of what a record IS, handed to the judge (core/result_judge.h). It is the
   * row that declares, never the record. */
  const char *outcome_when;
  /* A PLATFORM FAMILY run (core/source_family.h): the family's id, else NULL.
   * Its members run on several threads and each may file its own status
   * notice; "the first notice decides" then made the family's outcome a
   * matter of thread timing (157 honest empties and one bot wall read empty
   * or not_obtained run to run, audit 2026-12-12). The family's OWN notice,
   * filed once after every member finished, decides instead (family_status),
   * and its member counts ride in-band in the result (`family`). */
  const char *family_id;
  char        family_status[48];
  int         fam_members, fam_asked, fam_failed, fam_answered, fam_seen;
  int         fam_quarantined, fam_not_run, fam_not_asked;
} dual_sink;

/* `id` when it is a family ROW (registered by platform_families.c), else NULL.
 * A HOSTED family's id is a hand-written collector whose fan-out is one leg
 * among others (SOCIAL_USERNAME): the fan-out's notice speaks for that leg
 * only, so it neither decides the run's status nor supplies its counts. */
static const char *dispatch_family_id(const char *id) {
  const source_family *f = id ? source_family_get(id) : NULL;
  return (f && !f->hosted) ? id : NULL;
}

/* The family notice's status, made deterministic. Records decide nothing here
 * (any data means data: rj_verdict reads the records first). With no record,
 * a failed member means the platform was NOT fully read: "members_failed"
 * (not_obtained) — never the "no_data" an honest empty earns, which only
 * every asked member answering can. */
static void family_take_notice(dual_sink *d, const cJSON *p) {
  const cJSON *st = cJSON_GetObjectItem(p, "status");
  const cJSON *m  = cJSON_GetObjectItem(p, "members");
  const cJSON *a  = cJSON_GetObjectItem(p, "members_asked");
  const cJSON *f  = cJSON_GetObjectItem(p, "members_failed");
  d->fam_seen    = 1;
  d->fam_members = cJSON_IsNumber(m) ? m->valueint : 0;
  d->fam_asked   = cJSON_IsNumber(a) ? a->valueint : 0;
  d->fam_failed  = cJSON_IsNumber(f) ? f->valueint : 0;
  const cJSON *ok = cJSON_GetObjectItem(p, "members_answered");
  d->fam_answered = cJSON_IsNumber(ok) ? ok->valueint : -1;   /* -1: not stated */
  /* Members the platform has that were meant to be read and were not: a
   * quarantined member is skipped, a not-run one never started (cancel,
   * client failure). Both leave the platform NOT fully read, exactly as a
   * failed member does; members_not_asked (the index gate) is a choice of
   * what to ask, not a failure to read. */
  const cJSON *q  = cJSON_GetObjectItem(p, "members_quarantined");
  const cJSON *nr = cJSON_GetObjectItem(p, "members_not_run");
  const cJSON *na = cJSON_GetObjectItem(p, "members_not_asked");
  d->fam_quarantined = cJSON_IsNumber(q) ? q->valueint : 0;
  d->fam_not_run     = cJSON_IsNumber(nr) ? nr->valueint : 0;
  d->fam_not_asked   = cJSON_IsNumber(na) ? na->valueint : -1;   /* -1: not stated */
  int not_read = d->fam_failed + d->fam_quarantined + d->fam_not_run;
  const char *s = cJSON_IsString(st) ? st->valuestring : "";
  if (!strcmp(s, "no_data") && not_read > 0) {
    int answered = d->fam_answered >= 0 ? d->fam_answered
                                        : d->fam_asked - not_read;
    s = answered <= 0 ? "fetch_failed" : "members_failed";
  }
  snprintf(d->family_status, sizeof d->family_status, "%s", s);
}

/* The family's member counts, in-band beside its records: how many members
 * the platform has, how many were asked, how many answered (with data or an
 * honest empty), how many failed, and how many were not asked at all. NULL
 * for a run that is not a family or never filed its notice. */
static cJSON *family_counts(const dual_sink *d) {
  if (!d->family_id || !d->fam_seen) return NULL;
  int with_data = 0;
  for (int i = 0; i < d->n_srcs; i++)
    if (d->srcs[i].name && *d->srcs[i].name &&
        strcmp(d->srcs[i].name, d->family_id) != 0) with_data++;
  cJSON *o = cJSON_CreateObject();
  if (!o) return NULL;
  int not_read = d->fam_failed + d->fam_quarantined + d->fam_not_run;
  int answered = d->fam_answered >= 0 ? d->fam_answered
                                      : d->fam_asked - not_read;
  if (answered < 0) answered = 0;
  int unanswered = d->fam_not_asked >= 0 ? d->fam_not_asked
                 : d->fam_members - answered - not_read;
  cJSON_AddStringToObject(o, "family", d->family_id);
  cJSON_AddNumberToObject(o, "members", d->fam_members);
  cJSON_AddNumberToObject(o, "asked", d->fam_asked);
  cJSON_AddNumberToObject(o, "answered", answered);
  cJSON_AddNumberToObject(o, "answered_with_records", with_data);
  cJSON_AddNumberToObject(o, "failed", d->fam_failed);
  cJSON_AddNumberToObject(o, "quarantined", d->fam_quarantined);
  cJSON_AddNumberToObject(o, "not_run", d->fam_not_run);
  /* not asked (the index gate); stated by the notice, else derived */
  cJSON_AddNumberToObject(o, "unanswered", unanswered > 0 ? unanswered : 0);
  cJSON_AddStringToObject(o, "rule", "any member's data is the family's data; "
                          "with none, a failed, quarantined or not-run member "
                          "makes it not_obtained");
  return o;
}

/* The declaration of the hpengine row behind `id`; NULL for a hand-written
 * collector, an unknown id, or a row that declares none. */
static const char *row_outcome_when(const char *id) {
  const hp_source *h = (id && *id) ? hp_spec_get(id) : NULL;
  return h ? h->outcome_when : NULL;
}

/* Bump the record count for `name`, or append it. `name` may be "". */
static void acc_add(dual_sink *d, const char *name) {
  for (int i = 0; i < d->n_srcs; i++)
    if (strcmp(d->srcs[i].name, name) == 0) { d->srcs[i].records++; return; }
  if (d->n_srcs >= d->cap_srcs) {
    int nc = d->cap_srcs ? d->cap_srcs * 2 : 4;
    src_acc *p = realloc(d->srcs, (size_t)nc * sizeof *p);
    if (!p) return;
    d->srcs = p; d->cap_srcs = nc;
  }
  d->srcs[d->n_srcs].name = strdup(name ? name : "");
  d->srcs[d->n_srcs].records = 1;
  d->n_srcs++;
}

static int dual_emit(struct intel_sink *s, const intel_item *it) {
  dual_sink *d = (dual_sink *)s->ctx;
  int rc = d->real ? d->real->emit(d->real, it) : 1;
  int notice = intel_item_is_notice(it);
  /* A FETCH-FAILURE disclosure is stored as a record (the run line counts it,
   * CLAUDE.md rule 1), but it is not an ANSWER: counted as one here, a pivot
   * whose upstream refused it reported success=1, confidence 70 and
   * record_count 1 — the disclosure handed to the analyst as a finding about
   * the entity. It rides with the notices, and names the outcome. */
  int failure = it && it->record_type &&
                !strcmp(it->record_type, "collector-fetch-failure");
  if (failure) {
    notice = 1;
    if (!d->notice_status[0])
      snprintf(d->notice_status, sizeof d->notice_status, "fetch_failed");
  }
  /* capture the service's payload: body preferred, else properties. Every
   * record is appended — parsed when it is JSON so downstream keeps the
   * structure, otherwise kept verbatim as a string. Notices go to their own
   * array (see `notes`). */
  const char *payload = (it->body && *it->body) ? it->body
                       : (it->properties_json ? it->properties_json : NULL);
  if (payload) {
    cJSON **dst = notice ? &d->notes : &d->caps;
    if (!*dst) *dst = cJSON_CreateArray();
    if (*dst) {
      cJSON *p = cJSON_Parse(payload);
      if (notice && p && d->family_id && it->sub_source_id &&
          !strcmp(it->sub_source_id, d->family_id) && it->record_type &&
          !strcmp(it->record_type, "collector-status-notice"))
        family_take_notice(d, p);
      if (notice && p && !d->notice_status[0] && it->record_type &&
          !strcmp(it->record_type, "collector-status-notice")) {
        const cJSON *st = cJSON_GetObjectItem(p, "status");
        if (cJSON_IsString(st) && st->valuestring[0])
          snprintf(d->notice_status, sizeof d->notice_status, "%s",
                   st->valuestring);
      }
      cJSON_AddItemToArray(*dst, p ? p : cJSON_CreateString(payload));
    }
  }
  /* attribute this row to an underlying source: the collector's explicit
   * sub_source_id, else "" — finalize fills "" from the real HTTP host(s) the
   * collector contacted (automatic for every HTTP collector), or the service
   * name for purely local ones. */
  /* Count only what the real sink ACCEPTED. These counters become
   * `record_count` and the per-source `records` figures in the API response,
   * and intel.c's emit() returns <0 when the row was not written — so
   * incrementing unconditionally made the response state a number of stored
   * records the store had rejected. The capture above is deliberately NOT
   * gated: we really did fetch that payload, and dropping it silently would
   * trade one wrong number for a discarded record. A refusal is carried
   * instead, so the shortfall is visible rather than absorbed. */
  if (rc < 0) {
    d->n_refused++;
  } else if (notice) {
    d->n_notices++;            /* not a record: no attribution, no success */
  } else {
    acc_add(d, (it->sub_source_id && *it->sub_source_id) ? it->sub_source_id : "");
    d->n_emit++;
    rj_tally_add_declared(&d->tally, it, d->entity, d->outcome_when);
    relev_sample_add(&d->rs, it);       /* no-op once the sample is full */
    if (rc > 0) d->any_new = 1;
  }
  return rc;
}

/* The notice status the verdict reads: a family's own, when it filed one
 * (deterministic, see dual_sink), else the first notice's. */
static const char *ds_notice_status(const dual_sink *d) {
  return d->family_status[0] ? d->family_status : d->notice_status;
}

/* The run verdict is core/scheduler.c's run_status(), exported as
 * sched_run_status(). This file used to carry a hand copy "byte-for-byte the
 * same" — one more copy to drift (audit 2026-11-07). */

static int dispatch_impl(db_handle *db, llm_client *llm, const char *service,
                         const char *entity, const char *entity_type,
                         intel_sink *persist, osint_result *out,
                         int operator_call, const char *tenant_id);

/* THE verdict on one dispatch, from what the run returned and what the sink
 * counted: success needs a non-negative return AND at least one RECORD (a
 * notice or a fetch-failure disclosure is not one — dual_emit). Returns the
 * error to report when it is not a success, NULL when it is. A notice-only
 * run says what the notice said (needs_credential, fetch_failed), not a
 * generic no_data: that is the actionable fact.
 *
 * One function because two callers must agree: dispatch_impl() on a live run
 * and osint_rejudge() on a recorded one. It was inline in the former. */
/* 1 when no host answered 2xx/3xx and the last status says REFUSED rather
 * than "no such thing": transport (0), 401, 403, 407, 429, 5xx. 404 and 410
 * are left out on purpose — openFDA, RDAP and most lookup-by-id APIs answer
 * "nothing matches" with them, which is an honest empty. */
static int refused_by_status(int hosts, int hosts_ok, long status) {
  if (hosts <= 0 || hosts_ok > 0) return 0;
  return status <= 0 || status == 401 || status == 403 || status == 407 ||
         status == 429 || status >= 500;
}

static const char *dispatch_verdict(const char *service, int rc, int n_emit,
                                    const char *notice_status,
                                    const rj_tally *tally, int refused,
                                    int *success,
                                    rj_outcome *outcome, const char **why) {
  /* THE OUTCOME DECIDES SUCCESS (2026-12-07). Records are no longer enough:
   * a run whose records only echo the entity, link to a search page or say
   * "not found" obtained nothing, and calling it a success at 70 handed the
   * analyst an empty answer dressed as a finding (core/result_judge.h). */
  *outcome    = rj_verdict(tally, rc, n_emit, notice_status, why);
  /* No records, no notice, rc 0 — "the upstream answered nothing" — unless
   * nobody answered at all. A hand-written pivot that got a 403 and returned
   * 0 read as EMPTY (ITUNES_PODCAST_SEARCH, live run of 2026-12-07), an
   * answer that was never given. `refused` is refused_by_status(). */
  if (refused && n_emit == 0 && *outcome == RJ_EMPTY && *why &&
      !strcmp(*why, "no_records")) {
    *outcome = RJ_NOT_OBTAINED;
    *why = "refused";
  }
  /* The answer this source gives for ANY entity (2026-12-11): records whose
   * shape — their text with the entity blanked, links dropped — is exactly
   * the one measured for two impossible entities (core/answer_template.h).
   * Only the exact measured answer is demoted. */
  if (*outcome == RJ_DATA && tally && rc >= 0) {
    char hex[17];
    rj_tally_shape_hex(tally, hex);
    if (hex[0] && answer_template_known(service, tally->shape_n, hex)) {
      *outcome = RJ_NOT_OBTAINED;
      *why = "template";
    }
  }
  *success    = (rc >= 0 && n_emit > 0 && *outcome == RJ_DATA) ? 1 : 0;
  /* Records judged data from a run that then FAILED (rc < 0): the rows were
   * obtained and stay, but the run is not a success, and the reason says so —
   * outcome=data with no why beside success=false read as a clean answer.
   * osint_provenance_json() gives is_evidence only to a success. */
  if (!*success && rc < 0 && *outcome == RJ_DATA) *why = "run_failed_after_records";
  if (*success) return NULL;
  if (rc < 0) return "service_error";
  /* records that were judged to say nothing: the outcome is the error */
  if (n_emit > 0) return *outcome == RJ_EMPTY ? "no_data" : "not_obtained";
  if (notice_status && notice_status[0]) return notice_status;
  return *outcome == RJ_NOT_OBTAINED ? "not_obtained" : "no_data";
}

cJSON *osint_rejudge(const cJSON *rec) {
  if (!cJSON_IsObject(rec)) return NULL;
  const cJSON *items = cJSON_GetObjectItem(rec, "items");
  const cJSON *jent = cJSON_GetObjectItem(rec, "entity");
  const cJSON *jrc = cJSON_GetObjectItem(rec, "rc");
  const cJSON *jh = cJSON_GetObjectItem(rec, "hosts");
  const cJSON *jho = cJSON_GetObjectItem(rec, "hosts_ok");
  if (!cJSON_IsNumber(jrc) || (items && !cJSON_IsArray(items))) return NULL;
  const char *entity = cJSON_IsString(jent) ? jent->valuestring : NULL;
  int rc = jrc->valueint;
  int hosts = cJSON_IsNumber(jh) ? jh->valueint : 0;
  int hosts_ok = cJSON_IsNumber(jho) ? jho->valueint : 0;
  /* The answering host's last status, when the recording has it (sweeps from
   * 2026-12-07 on); without it the refusal rule cannot be replayed and is
   * not applied, rather than guessed. */
  const cJSON *jst = cJSON_GetObjectItem(rec, "http_status");
  int refused = cJSON_IsNumber(jst)
      ? refused_by_status(hosts, hosts_ok, (long)jst->valuedouble) : 0;

  dual_sink ds = {0};
  ds.base.ctx = &ds;
  ds.base.emit = dual_emit;                    /* real == NULL: nothing stored */
  ds.entity = entity;
  { const cJSON *rid = cJSON_GetObjectItem(rec, "id");
    const char *sid = cJSON_IsString(rid) ? rid->valuestring : NULL;
    ds.outcome_when = row_outcome_when(sid);
    ds.family_id = dispatch_family_id(sid); }
  relev_sample lex = {0};
  const cJSON *row;
  cJSON_ArrayForEach(row, items) {
    if (!cJSON_IsObject(row)) continue;
#define RJ_STR(k) (cJSON_IsString(cJSON_GetObjectItem(row, k)) \
                   ? cJSON_GetObjectItem(row, k)->valuestring : NULL)
    intel_item it = {0};
    it.record_type     = RJ_STR("record_type");
    it.title           = RJ_STR("title");
    it.summary         = RJ_STR("summary");
    it.body            = RJ_STR("body");
    it.properties_json = RJ_STR("properties");
    it.sub_source_id   = RJ_STR("sub_source_id");
#undef RJ_STR
    const cJSON *jn = cJSON_GetObjectItem(row, "n");
    int n = cJSON_IsNumber(jn) && jn->valueint > 0 ? jn->valueint : 1;
    for (int k = 0; k < n; k++) {
      int before = ds.n_emit;
      dual_emit(&ds.base, &it);
      if (ds.n_emit > before) relev_sample_add_offline(&lex, &it);
    }
  }

  int success = 0;
  rj_outcome oc = RJ_DATA;
  const char *owhy = NULL;
  const cJSON *jid = cJSON_GetObjectItem(rec, "id");
  const char *err = dispatch_verdict(cJSON_IsString(jid) ? jid->valuestring : NULL,
                                     rc, ds.n_emit, ds_notice_status(&ds), &ds.tally,
                                     refused, &success, &oc, &owhy);
  const char *why = NULL;
  const char *status = sched_run_status(rc, ds.n_emit, hosts, hosts_ok, &why);
  /* as dispatch_impl writes fetch_log: a refusal judged here is an error */
  if (!strcmp(status, "ok") && oc == RJ_NOT_OBTAINED && owhy &&
      (!strcmp(owhy, "refused") || !strcmp(owhy, "says_failed"))) {
    status = "error";
    why = "upstream refused (dispatcher verdict: not_obtained)";
  }

  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "success", success);
  if (err) cJSON_AddStringToObject(o, "error", err);
  else cJSON_AddNullToObject(o, "error");
  cJSON_AddNumberToObject(o, "records", ds.n_emit);
  cJSON_AddNumberToObject(o, "notices", ds.n_notices);
  cJSON_AddStringToObject(o, "outcome", rj_outcome_name(oc));
  if (owhy) cJSON_AddStringToObject(o, "outcome_why", owhy);
  else cJSON_AddNullToObject(o, "outcome_why");
  { char hex[17];
    rj_tally_shape_hex(&ds.tally, hex);
    if (hex[0]) cJSON_AddStringToObject(o, "shape", hex);
    else cJSON_AddNullToObject(o, "shape"); }
  cJSON_AddStringToObject(o, "status", status);
  if (why) cJSON_AddStringToObject(o, "why", why);
  else cJSON_AddNullToObject(o, "why");
  int carrying = success ? relev_lexical(&lex, entity) : -1;
  if (carrying >= 0) {
    cJSON *l = cJSON_AddObjectToObject(o, "lexical");
    cJSON_AddNumberToObject(l, "sampled", lex.n);
    cJSON_AddNumberToObject(l, "carrying", carrying);
  } else cJSON_AddNullToObject(o, "lexical");
  { cJSON *fc = family_counts(&ds);
    if (fc) cJSON_AddItemToObject(o, "family", fc); }

  relev_sample_free(&lex);
  relev_sample_free(&ds.rs);
  for (int i = 0; i < ds.n_srcs; i++) free(ds.srcs[i].name);
  free(ds.srcs);
  cJSON_Delete(ds.caps);
  cJSON_Delete(ds.notes);
  return o;
}

int osint_dispatch(db_handle *db, llm_client *llm, const char *service,
                   const char *entity, const char *entity_type,
                   intel_sink *persist, osint_result *out) {
  return dispatch_impl(db, llm, service, entity, entity_type, persist, out, 0,
                       NULL);
}

int osint_dispatch_tenant(db_handle *db, llm_client *llm, const char *service,
                          const char *entity, const char *entity_type,
                          intel_sink *persist, osint_result *out,
                          const char *tenant_id) {
  return dispatch_impl(db, llm, service, entity, entity_type, persist, out, 0,
                       tenant_id);
}

int osint_dispatch_operator(db_handle *db, llm_client *llm, const char *service,
                            const char *entity, const char *entity_type,
                            intel_sink *persist, osint_result *out) {
  return dispatch_impl(db, llm, service, entity, entity_type, persist, out, 1,
                       NULL);
}

/* Qualifies every uid with the workspace (dispatch_impl, "workspace-private"):
 * "<source>|ws:<tenant>|<remote_key>", or "ws:<tenant>|<explicit uid>". The
 * key is never cut: the sink's own make_uid() hashes an over-long uid instead
 * of truncating it, so this allocates exactly what it needs. */
typedef struct {
  intel_sink base;
  intel_sink *inner;
  const char *source_id, *tenant;
} ws_uid_sink;

static int ws_uid_emit(intel_sink *self, const intel_item *it) {
  ws_uid_sink *w = (ws_uid_sink *)self->ctx;
  const char *explicit_uid = (it->uid && *it->uid) ? it->uid : NULL;
  const char *key = explicit_uid ? explicit_uid : it->remote_key;
  if (!key || !*key) return w->inner->emit(w->inner, it);  /* refused there */
  size_t n = strlen(w->source_id) + strlen(w->tenant) + strlen(key) + 8;
  char *uid = malloc(n);
  if (!uid) return -1;
  if (explicit_uid) snprintf(uid, n, "ws:%s|%s", w->tenant, explicit_uid);
  else              snprintf(uid, n, "%s|ws:%s|%s", w->source_id, w->tenant, key);
  intel_item c = *it;
  c.uid = uid;
  int rc = w->inner->emit(w->inner, &c);
  free(uid);
  return rc;
}

/* ── a workspace's key for a HAND-WRITTEN collector (2026-11-16) ─────────
 * An hp row names its credential up front (key_env), so dispatch_impl
 * resolves it before the run. A hand-written collector names its credential
 * only when it reads it, through jo_getenv()/jo_env() (source.h). So for such
 * a run the dispatcher installs a resolver on the run's thread that answers
 * from the workspace's saved keys, and decides where the rows go and what to
 * scrub LAZILY: from the first emit after a workspace key was handed out, rows
 * are the workspace's (tenant + "ws:" uid, as for an hp row) and every value
 * handed out is redacted. A collector reads its key before it fetches, so
 * nothing it fetched with the key is emitted before that. */
#define WS_KEY_MAX 8
typedef struct {
  db_handle *db;
  const char *tenant;
  struct { char name[96]; char *val; } k[WS_KEY_MAX];
  int n;
  int used;                       /* a workspace key was handed out */
} ws_key_resolver;

static const char *ws_key_resolve(void *ctx, const char *name) {
  ws_key_resolver *r = (ws_key_resolver *)ctx;
  for (int i = 0; i < r->n; i++)
    if (!strcmp(r->k[i].name, name)) return r->k[i].val;   /* cached, hit or miss */
  if (r->n >= WS_KEY_MAX || strlen(name) >= sizeof r->k[0].name) return NULL;
  /* keysapi_tenant_secret answers only names on the known-credential list, so
   * configuration (JO_*) can never be supplied by a workspace. */
  char *v = keysapi_tenant_secret(r->db, r->tenant, name);
  snprintf(r->k[r->n].name, sizeof r->k[0].name, "%s", name);
  r->k[r->n].val = v;
  r->n++;
  if (v) r->used = 1;
  return v;
}

static void ws_key_resolver_free(ws_key_resolver *r) {
  for (int i = 0; i < r->n; i++)
    if (r->k[i].val) { OPENSSL_cleanse(r->k[i].val, strlen(r->k[i].val)); free(r->k[i].val); }
  r->n = 0;
}

/* Redacts every value the resolver has handed out so far (a scrub chain built
 * per item, since the set can grow during the run). */
typedef struct { intel_sink base; intel_sink *inner; ws_key_resolver *r; } ws_dyn_scrub;
static int ws_dyn_scrub_emit(intel_sink *self, const intel_item *it) {
  ws_dyn_scrub *w = (ws_dyn_scrub *)self->ctx;
  keysapi_scrub_sink chain[WS_KEY_MAX];
  intel_sink *next = w->inner;
  for (int i = w->r->n - 1; i >= 0; i--) {
    if (!w->r->k[i].val) continue;
    keysapi_scrub_sink_init(&chain[i], next, w->r->k[i].val);
    next = &chain[i].base;
  }
  return next->emit(next, it);
}

/* Where a hand-written collector's rows go: the shared corpus until a
 * workspace key has been handed out, the workspace's own rows from then on. */
typedef struct { intel_sink base; ws_key_resolver *r; intel_sink *shared, *ws; } ws_route;
static int ws_route_emit(intel_sink *self, const intel_item *it) {
  ws_route *w = (ws_route *)self->ctx;
  intel_sink *dst = w->r->used ? w->ws : w->shared;
  return dst->emit(dst, it);
}

int osint_derived_pivot(const source_def *def, char *url, size_t cap,
                        derive_info *di) {
  derive_info tmp;
  if (!di) di = &tmp;
  memset(di, 0, sizeof *di);
  if (url && cap) url[0] = 0;
  if (!def || !url || cap == 0 || is_entity_pivot(def) ||
      def->update_interval_sec <= 0)
    return 0;
  const hp_source *h = hp_source_get(def->id);
  if (!h || !h->url) return 0;
  return derive_pivot_url(h->url, h->post_body != NULL, url, cap, di) &&
         di->enabled;
}

static int dispatch_impl(db_handle *db, llm_client *llm, const char *service,
                         const char *entity, const char *entity_type,
                         intel_sink *persist, osint_result *out,
                         int operator_call, const char *tenant_id) {
  memset(out, 0, sizeof *out);
  /* Until a source has run, nothing has been obtained; every early return
   * below (not_implemented, not_a_pivot, quarantined) keeps this. */
  out->outcome = rj_outcome_name(RJ_NOT_OBTAINED);
  snprintf(out->outcome_why, sizeof out->outcome_why, "not_run");
  char canon[JO_SOURCE_ID_MAX];
  if (!osint_canon(service, canon, sizeof canon)) {
    out->error = strdup("not_implemented");
    return 0;
  }
  snprintf(out->service, sizeof out->service, "%s", canon);

  /* THE NAME AS TYPED FIRST. `reliefweb` (a scheduled feed) and `RELIEFWEB`
   * (an osint pivot) are two sources; upper-casing before the exact lookup
   * answered a question about the first with the second. Only when the typed
   * spelling is not an id does the upper-cased / case-fold lookup apply. */
  const source_def *def = NULL;
  {
    char typed[JO_SOURCE_ID_MAX];
    const char *s = service;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    size_t w = 0;
    for (; s[w] && w < sizeof typed - 1; w++) typed[w] = s[w];
    while (w && (typed[w-1]==' '||typed[w-1]=='\t'||typed[w-1]=='\n'||typed[w-1]=='\r')) w--;
    typed[w] = 0;
    if (w && strcmp(typed, canon) != 0 && (def = registry_get(typed)) != NULL)
      snprintf(out->service, sizeof out->service, "%s", def->id);
  }
  if (!def) def = osint_lookup(canon);
  /* AN EXACT ID IS NOT PERMISSION TO RUN IT ON AN ENTITY. The near-name
   * resolver below was already limited to entity pivots, but an exact hit was
   * returned for ANY registered source — so a model (or a hand-written POST
   * /api/search) naming a scheduled bulk feed got that whole feed back,
   * attributed to the entity it was asked about (rule 4d), and naming
   * PORT_SCANNER got a connect scan its collector="_probe" was meant to keep
   * out of the request path. Refused by name, before anything runs. */
  /* A DERIVED PIVOT (lib/derive_pivot.h, 2026-12-09): a scheduled hp row on
   * a platform whose search parameter has been MEASURED to honour the filter
   * answers the entity through its own URL with that parameter set. Only an
   * exact id reaches this — the near-name resolver stays pivot-only. */
  char drv_url[4096];
  derive_info drv = {0};
  int derived = osint_derived_pivot(def, drv_url, sizeof drv_url, &drv);
  if (def && !operator_call && !is_entity_pivot(def) && !derived) {
    fprintf(stderr, "[dispatch] \"%s\" is registered but is not an entity "
                    "pivot (collector=%s, interval=%d); refused\n", canon,
            def->collector ? def->collector : "(none)", def->update_interval_sec);
    out->error = strdup("not_a_pivot");
    return 0;
  }
  if (!def && entity && *entity) {
    /* One clear candidate, or nothing: see osint_resolve_near(). The name the
     * caller used is kept so the answer can say what it actually ran. */
    char near[128];
    int by_emb = 0;
    if (osint_resolve_near_db(db, canon, near, sizeof near, &by_emb)) {
      const source_def *nd = osint_lookup(near);
      if (nd) {
        out->resolved_from = strdup(canon);
        if (by_emb) out->resolver = "embedding";
        snprintf(out->service, sizeof out->service, "%s", nd->id);
        fprintf(stderr, "[dispatch] \"%s\" is not registered; ran \"%s\" "
                        "(reported as resolved_from%s)\n", canon, nd->id,
                by_emb ? ", resolver embedding" : "");
        def = nd;
      }
    }
  }
  if (!def || !entity || !*entity) {
    out->error = strdup("not_implemented");   /* graceful, == JS */
    return 0;
  }

  /* The circuit breaker applies here too. It used to be enforced only in
   * scheduler_loop(), so a source benched for repeated failure or abuse stayed
   * fully reachable through POST /api/search — and because this path also
   * skipped anomaly_detect (fixed below), pivot traffic could never bench it
   * either. Honouring it here closes both halves of that loop. */
  if (db && sched_is_quarantined(db, def->id)) {
    out->error = strdup("quarantined");
    return 0;
  }

  /* Store this service's rows under ITS OWN id, not under the pipeline's
   * run-wide "osint-search" sink. See intel_sink_rebind() for why. Falls back
   * to the caller's sink when it is not an intel sink (main.c --dispatch and
   * the offline tests both pass one that is, but this must not assume it). */
  /* THE WORKSPACE'S OWN KEY, looked up FIRST because it decides where the
   * rows go (see the key block below for how the key itself is handled). */
  const hp_source *hps = hp_source_get(def->id);
  char *tkey = (tenant_id && *tenant_id && hps && hps->key_env)
               ? keysapi_tenant_secret(db, tenant_id, hps->key_env) : NULL;

  /* A run made with a workspace's own key stores its records as THAT
   * WORKSPACE'S (2026-11-14, the owner's decision "workspace-private"): a paid
   * or licensed key's results stay with whoever holds the key. They are
   * written under the workspace's tenant AND under a workspace-qualified uid
   * (ws_uid_emit), because the upsert never rewrites tenant_id: under the
   * plain uid a record the shared corpus already holds would stay shared, and
   * one stored here first would hide the shared copy from every other
   * workspace. Reads already give a workspace "its own rows + the shared
   * corpus", so its members see both. A run with no workspace key — the
   * environment's, or none — stores in the shared corpus as before. */
  intel_sink own;
  int own_ok = tkey ? intel_sink_rebind_tenant(persist, def->id, tenant_id, &own)
                    : intel_sink_rebind(persist, def->id, &own);
  ws_uid_sink wsu = { .base = { .ctx = &wsu, .emit = ws_uid_emit },
                      .inner = own_ok ? &own : persist,
                      .source_id = def->id, .tenant = tenant_id };

  /* A hand-written collector dispatched for a workspace (no hp key_env to
   * resolve up front): the lazy resolver above, with the workspace's own sink
   * prepared beside the shared one so the route can switch at the first emit
   * after a key is handed out. */
  int lazy = tenant_id && *tenant_id && strcmp(tenant_id, "legacy") &&
             strcmp(tenant_id, "platform") && !hps && !tkey;   /* hp rows: key_env above */
  ws_key_resolver wkr = { .db = db, .tenant = tenant_id };
  intel_sink own_t;
  int own_t_ok = lazy ? intel_sink_rebind_tenant(persist, def->id, tenant_id, &own_t) : 0;
  ws_uid_sink wsu_t = { .base = { .ctx = &wsu_t, .emit = ws_uid_emit },
                        .inner = own_t_ok ? &own_t : persist,
                        .source_id = def->id, .tenant = tenant_id };
  ws_route route = { .base = { .ctx = &route, .emit = ws_route_emit }, .r = &wkr,
                     .shared = own_ok ? &own : persist, .ws = &wsu_t.base };
  if (lazy && !own_t_ok) lazy = 0;      /* cannot keep the rows private: env only */

  dual_sink ds = {0};
  ds.base.ctx = &ds;
  ds.base.emit = dual_emit;
  ds.entity = entity;
  ds.outcome_when = row_outcome_when(def->id);
  ds.family_id = dispatch_family_id(def->id);
  ds.real = lazy ? &route.base
          : (tkey && own_ok) ? &wsu.base : own_ok ? &own : persist;

  http_client *http = http_client_new();
  volatile int cancel = 0;
  source_ctx ctx = {0};
  /* def->id, never `canon`. After osint_resolve_near() matched a misspelled
   * name onto a registered source, `canon` is the misspelling — and hp_run()
   * finds its table row by an exact lookup of ctx->source_id, so the resolved
   * source failed every time (rc=-1), wrote fetch_log status=error against
   * the HEALTHY source it resolved to and opened an anomaly on it: a model
   * that kept misspelling a name could get a working source quarantined. */
  ctx.source_id   = def->id;
  ctx.entity      = entity;
  ctx.entity_type = entity_type;
  ctx.db          = db;
  ctx.http        = http;
  ctx.llm         = llm;
  ctx.cancel      = &cancel;

  /* THE WORKSPACE'S OWN KEY (2026-11-12, the repository owner's decision: "use
   * them for pivots"). A pivot dispatched for a workspace resolves the row's
   * key_env from that workspace's saved key (core/keysapi.c) before the
   * environment; scheduled runs never come through here and keep the env. The
   * plaintext lives only for this run: handed to hpengine through a
   * thread-local, scrubbed out of everything the collector emits — the
   * response's captured records AND the stored rows — because core/intel.c
   * redacts environment values only and these rows land in the SHARED corpus,
   * then cleansed and freed. A hand-written collector reads its key through
   * jo_env() (lib/jocore.h), which this does not reach yet. */
  ctx.tenant_id = tenant_id;
  if (tkey) hp_run_key_set(hps->key_env, tkey);
  keysapi_scrub_sink scrub_run, scrub_real;
  keysapi_scrub_sink_init(&scrub_run, &ds.base, tkey);
  keysapi_scrub_sink_init(&scrub_real, ds.real, tkey);
  /* The hand-written-collector path: its keys are only known once read, so
   * the scrub is the dynamic one over whatever the resolver handed out. */
  ws_dyn_scrub dyn_run  = { .base = { .ctx = &dyn_run,  .emit = ws_dyn_scrub_emit },
                            .inner = &ds.base, .r = &wkr };
  ws_dyn_scrub dyn_real = { .base = { .ctx = &dyn_real, .emit = ws_dyn_scrub_emit },
                            .inner = ds.real, .r = &wkr };
  intel_sink *run_sink  = lazy ? &dyn_run.base  : &scrub_run.base;
  intel_sink *real_sink = lazy ? &dyn_real.base : &scrub_real.base;
  if (lazy) jo_env_resolver_set(ws_key_resolve, &wkr);

  /* The four observability systems the scheduled path has always had and this
   * one never did. evidence and content-change are thread-local scopes that
   * core/httpclient.c's hooks read (they have no db_handle or source_id of
   * their own and fail closed when nothing is bound) — so without these, a
   * pivot fetch produced no chain-of-custody blob and no diff, silently.
   * Mirrors core/scheduler.c:scheduler_run_source(). */
  struct timespec t0, t1;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  evidence_scope_begin(db, def->id, entity);
  content_change_scope_begin(db, def->id);

  if (derived) {
    hp_run_derived_set(drv_url, drv.array_path, drv.id_keys, drv.title_keys,
                       drv.page_param, drv.page_size);
    fprintf(stderr, "[dispatch] %s: derived pivot (%s) %s\n", def->id, drv.family, drv_url);
  }
  /* Generation calls the collector makes while it runs (this thread): any
   * at all makes its answer model_inferred (osint_provenance_json). */
  long llm_before = llm_generation_count();
  progress_source_begin(def->id);     /* the search run view: "querying <id>" */
  int rc = def->run(&ctx, run_sink);
  /* Why the hpengine row asked nothing (hp_last_not_asked, thread-local):
   * read before anything else can run an hpengine row on this thread. */
  const char *not_asked = hps ? hp_last_not_asked() : NULL;
  progress_source_end(def->id);
  out->llm_calls = (int)(llm_generation_count() - llm_before);
  if (derived) hp_run_derived_set(NULL, NULL, NULL, NULL, NULL, 0);
  if (tkey) hp_run_key_set(NULL, NULL);
  if (lazy) jo_env_resolver_set(NULL, NULL);

  content_change_scope_end();
  evidence_scope_end();
  clock_gettime(CLOCK_MONOTONIC, &t1);
  long duration_ms = (t1.tv_sec - t0.tv_sec) * 1000L +
                     (t1.tv_nsec - t0.tv_nsec) / 1000000L;

  /* Transport evidence must be read BEFORE the client is freed. */
  int hosts = http_client_host_count(http), hosts_ok = 0;
  for (int i = 0; i < hosts; i++) {
    int ok = 0;
    if (http_client_host_at(http, i, NULL, &ok) && ok) hosts_ok++;
  }
  unsigned long long bytes_in = http_client_bytes_in(http);
  /* The scheduler's disclosure, for the path that never filed one: a bespoke
   * or VJSON pivot that was refused left NOTHING in the database, so "what do
   * we have on X" could not tell a refusal from an honest no. Same triggers,
   * same record, written to the real sink only — it is not an answer, so it
   * must not enter the response's records (see dual_emit). */
  if (db && !source_def_is_internal(def))   /* a pod or probe: the declared kind */
    sched_disclose_if_silent(real_sink, def, entity, rc, ds.n_emit,
                             ds.n_notices, http);
  if (tkey) { OPENSSL_cleanse(tkey, strlen(tkey)); free(tkey); tkey = NULL; }
  int lazy_used = lazy && wkr.used;
  ws_key_resolver_free(&wkr);

  rj_outcome oc = RJ_DATA;
  const char *owhy = NULL;
  /* Refused only when EVERY contacted host refused: the first host's status
   * alone called a run refused whose second host answered an honest 404. */
  int refused = hosts > 0;
  for (int i = 0; i < hosts && refused; i++)
    refused = refused_by_status(hosts, hosts_ok, http_client_host_status(http, i));
  const char *verdict_err = dispatch_verdict(def->id, rc, ds.n_emit, ds_notice_status(&ds),
                                             &ds.tally, refused, &out->success,
                                             &oc, &owhy);
  /* NOT ASKED: the row was given an entity it cannot use (wrong shape, no
   * value for a required token, not placeable in the URL path) and spent no
   * request. No answer was given, so it is never empty/no_records: it is
   * not_obtained, with the engine's reason in the error. */
  if (not_asked && rc >= 0 && ds.n_emit == 0) {
    oc = RJ_NOT_OBTAINED;
    owhy = "not_asked";
    out->success = 0;
    if (!out->error) {
      char nb[192];
      snprintf(nb, sizeof nb, "not_asked: %s", not_asked);
      out->error = strdup(nb);
    }
  }
  out->outcome = rj_outcome_name(oc);
  rj_tally_shape_hex(&ds.tally, out->shape);
  snprintf(out->outcome_why, sizeof out->outcome_why, "%s", owhy ? owhy : "");
  /* The host the answer came from: the first that answered 2xx/3xx, else the
   * first contacted. With several hosts this names one of them; `sources`
   * beside it lists them all. */
  { int pick = -1;
    for (int i = 0; i < hosts && pick < 0; i++) {
      int ok = 0;
      if (http_client_host_at(http, i, NULL, &ok) && ok) pick = i;
    }
    if (pick < 0 && hosts > 0) pick = 0;
    if (pick >= 0) {
      const char *h = http_client_host_at(http, pick, NULL, NULL);
      snprintf(out->host, sizeof out->host, "%s", h ? h : "");
      out->http_status = http_client_host_status(http, pick);
    }
    jo_iso_now_s(out->observed_at, sizeof out->observed_at); }
  out->run_rc = rc; out->emitted = ds.n_emit; out->refused = ds.n_refused;
  out->hosts = hosts; out->hosts_ok = hosts_ok;
  /* House rule 4d at run time: did the upstream answer THE QUESTION, or hand
   * back its whole collection? A disclosure beside the records, never a
   * filter on them. NULL (no note) without an embedding server. */
  if (out->success) {
    cJSON *rv = relev_check(&ds.rs, entity, ds.n_emit);
    if (rv) {
      out->relevance = cJSON_PrintUnformatted(rv);
      fprintf(stderr, "[osint] %s(%s) relevance-suspect: %s\n", def->id, entity,
              cJSON_GetObjectItem(rv, "note")->valuestring);
      cJSON_Delete(rv);
    }
  }
  relev_sample_free(&ds.rs);
  /* Hand over EVERY captured record, with its own count so a consumer can
   * bound its view without guessing how much it is not seeing. Notices ride
   * alongside under their own key and count — kept, never counted as data. */
  out->records = ds.caps ? cJSON_GetArraySize(ds.caps) : 0;
  out->notices = ds.n_notices;
  if (ds.caps || ds.notes) {
    cJSON *wrap = cJSON_CreateObject();
    cJSON_AddNumberToObject(wrap, "record_count", out->records);
    cJSON_AddItemToObject(wrap, "records",              /* wrap takes ownership */
                          ds.caps ? ds.caps : cJSON_CreateArray());
    ds.caps = NULL;
    if (ds.notes) {
      cJSON_AddNumberToObject(wrap, "notice_count", cJSON_GetArraySize(ds.notes));
      cJSON_AddItemToObject(wrap, "notices", ds.notes);
      ds.notes = NULL;
    }
    cJSON *fc = family_counts(&ds);             /* a family: its member counts */
    if (fc) cJSON_AddItemToObject(wrap, "family", fc);
    out->data = cJSON_PrintUnformatted(wrap);
    cJSON_Delete(wrap);
  }
  if (!out->success && !out->error)            /* see dispatch_verdict() */
    out->error = strdup(verdict_err);

  /* Build the source attribution array, in precedence order:
   *  1. explicit sub_source_id labels from the emits (corpus per-source,
   *     weather/ip providers, any future tagging) — most precise;
   *  2. else the real HTTP host(s) the collector contacted (automatic for
   *     every HTTP collector, incl. ones that returned no data — those show
   *     the host + an error/empty status);
   *  3. else the service itself (purely local collectors). */
  int n_labeled = 0;
  for (int i = 0; i < ds.n_srcs; i++)
    if (ds.srcs[i].name && *ds.srcs[i].name) n_labeled++;
  int nh = http_client_host_count(http);

  cJSON *arr = cJSON_CreateArray();
  if (n_labeled > 0) {
    for (int i = 0; i < ds.n_srcs; i++) {
      if (!ds.srcs[i].name || !*ds.srcs[i].name) continue;  /* skip "" bucket */
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "name", ds.srcs[i].name);
      cJSON_AddStringToObject(o, "status", "ok");
      cJSON_AddNumberToObject(o, "records", ds.srcs[i].records);
      cJSON_AddItemToArray(arr, o);
    }
  } else if (nh > 0) {
    for (int i = 0; i < nh; i++) {
      int reqs = 0, ok = 0;
      const char *h = http_client_host_at(http, i, &reqs, &ok);
      if (!h) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "name", h);
      cJSON_AddStringToObject(o, "status",
                              (out->success && ok) ? "ok" : (ok ? "empty" : "error"));
      /* `records` is NULL here, and that is the honest value.
       *
       * This branch fires when the collector labelled none of its emits with a
       * sub_source_id, so all we know is the set of HOSTS it contacted — the
       * host log records requests, not which record came from where. It used
       * to write `ds.n_emit` into every host row, i.e. the service's TOTAL
       * repeated once per host: SOCIAL_EMAIL contacted 60 hosts and emitted
       * 187 records, and the attribution said 187 records for instagram.com,
       * 187 for github.com, 187 for each of the other 58 — 11,220 records
       * claimed out of 187 real ones, including for the hosts whose status was
       * "error" and which returned nothing at all. A per-host figure we do not
       * have is not something to fill in with the total; house rule 1 says a
       * missing measurement degrades to an explicit unknown.
       *
       * `requests` IS measured per host, so it is reported, and the service's
       * real total stays where it is actually true — record_count on the
       * service result. A collector that wants per-source counts already has
       * the way to get them: label its emits with sub_source_id and it lands
       * in the labelled branch above. */
      cJSON_AddItemToObject(o, "records", cJSON_CreateNull());
      cJSON_AddNumberToObject(o, "requests", reqs);
      cJSON_AddItemToArray(arr, o);
    }
  } else {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", def->id);
    cJSON_AddStringToObject(o, "status",
                            out->success ? "ok" : (rc < 0 ? "error" : "empty"));
    cJSON_AddNumberToObject(o, "records", out->success ? ds.n_emit : 0);
    if (!out->success && out->error) cJSON_AddStringToObject(o, "detail", out->error);
    cJSON_AddItemToArray(arr, o);
  }
  out->sources_json = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  for (int i = 0; i < ds.n_srcs; i++) free(ds.srcs[i].name);
  free(ds.srcs);
  cJSON_Delete(ds.caps);        /* NULL unless the wrap above never ran */
  cJSON_Delete(ds.notes);

  http_client_free(http);   /* after reading its host log */
  /* The distinct rows this run left, read BEFORE the rebound sink is freed —
   * the scheduler's fetch_log.stored and sources-row figures (rule 4b). */
  int stored_exact = 1;
  /* a hand-written collector that used a workspace key stored into the
   * workspace's own sink, not the shared one */
  intel_sink *counted = lazy_used ? &own_t : &own;
  int counted_ok = lazy_used ? own_t_ok : own_ok;
  long stored = counted_ok ? intel_sink_stored(counted, &stored_exact) : -1;
  long stored_notices = counted_ok ? intel_sink_stored_notices(counted) : 0;
  if (own_ok) intel_sink_free(&own);
  if (own_t_ok) intel_sink_free(&own_t);

  /* Stage 0+1, exactly as scheduler_run_source() does it: log the run and let
   * the breaker see it. Without this a pivot source could fail every time and
   * never be benched, because the only code path that writes fetch_log was the
   * scheduler's. Same internal-kind guard — internal pods emit nothing and would trip
   * duration_outlier on their own LLM calls. A run that asked nothing
   * (outcome_why "not_asked") made no fetch, so it writes no fetch_log row:
   * "ok, 0 records" there would read as an empty source. */
  if (db && def->collector && !source_def_is_internal(def) &&
      strcmp(out->outcome_why, "not_asked")) {
    const char *why = NULL;
    const char *status = sched_run_status(rc, ds.n_emit, hosts, hosts_ok, &why);
    /* The dispatcher's own verdict counts: a run that returned 0 after every
     * host refused (403, 429, 5xx, transport) is judged not_obtained/refused
     * above, and sched_run_status — which sees only rc — called it ok, so the
     * breaker and the trust score never saw the refusal. */
    if (!strcmp(status, "ok") && out->outcome &&
        !strcmp(out->outcome, rj_outcome_name(RJ_NOT_OBTAINED)) &&
        (!strcmp(out->outcome_why, "refused") || !strcmp(out->outcome_why, "says_failed"))) {
      status = "error";
      why = "upstream refused (dispatcher verdict: not_obtained)";
    }
    long flid = fetch_log_write(db, def->id, status, ds.n_emit, duration_ms, why);
    sched_fetch_log_set_bytes(db, flid, bytes_in);   /* as the scheduler records it */
    if (stored >= 0) sched_fetch_log_set_stored(db, flid, stored, stored_exact);
    sched_sources_row_record(db, def->id, status,
                             stored >= 0 ? stored - stored_notices : ds.n_emit,
                             duration_ms, why);
    anomaly_detect(db, def->id, flid, status, ds.n_emit, duration_ms);
  }

  fprintf(stderr, "[osint] %s(%s) success=%d outcome=%s%s%s emit=%d notices=%d "
                  "sources=%d hosts=%d\n",
          def->id, entity, out->success, out->outcome,
          out->outcome_why[0] ? "/" : "", out->outcome_why,
          ds.n_emit, ds.n_notices, n_labeled, nh);
  if (ds.n_refused)
    fprintf(stderr, "[osint] %s: %d record(s) refused by the store\n",
            def->id, ds.n_refused);
  return 0;
}
