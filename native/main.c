/* JapanOSINT native backend — entry point.
 * Default (no flags): boot self-test (open DB, apply schema, integrity check,
 * optional llama-server health) and exit. Real flags:
 *   (default)/--selftest  run the boot self-test and exit
 *   --serve               run the HTTP server + background scheduler
 *   --sched               run the scheduler loop in the foreground
 *   --run <id> [entity]   run one registered source through the real sink
 *   --dispatch <id> <entity>  run one source through the OSINT dispatcher and
 *                         print the captured {record_count,records} JSON
 *   --route-eval <file> [ctx]  score the phase-1 service menu against a
 *                         labelled set (docs/routing-eval.tsv); no LLM
 *   --list-sources        list the registered sources and exit
 *   --schedule            how each source is actually scheduled, as TSV
 *   --dump-source-cards   print every source's index card (core/source_card.h)
 *   --list-pivots         every entity pivot with its entity types, as TSV
 *   --rejudge <file>      re-decide recorded dispatch answers offline
 *   --ingest <id> <file> [--type email|username|phone|password|auto]
 *                         offline breach-dump ingest (no DB, no network)
 *   --live-db             with JO_DB unset, open the built-in (live) database;
 *                         --serve/--sched imply it, other modes need JO_DB
 *   --help                print the usage text and exit
 *
 * An unrecognised flag or a missing operand is an error (exit 2), never a
 * silent fall-through to the self-test — see the validation block in main(). */
#include "lib/joenv.h"
#include "core/reporoot.h"
#include "core/db.h"
#include "core/cadence.h"
#include "core/source_interval.h"
#include "core/url_override.h"
#include "core/httpclient.h"
#include "core/llm.h"
#include "core/httpd.h"
#include "core/scheduler.h"
#include "core/source_aggs.h"
#include "core/collectortab.h"
#include "lib/derive_pivot.h"
#include "core/osint_dispatch.h"
#include "core/pipeline.h"
#include "core/fewshot.h"
#include "core/prompts.h"
#include "core/intel.h"
#include "core/keysapi.h"
#include "core/breach_index.h"
#include "core/breach_meta.h"
#include "core/alert_deliver.h"
#include "core/alert_eval.h"
#include "core/uploadapi.h"
#include "core/evidence.h"
#include "core/fts_schema.h"    /* fts_reindex_start/stop */
#include "core/source_card.h"
#include "core/feeddisc.h"
#include "core/route_types.h"   /* route_pivot_label — --list-pivots */
#include "lib/hpengine.h"       /* hp_spec_get — --list-pivots */
#include "core/layertab.h"       /* layertab_layer_for_source — --layer-coverage */
#include "source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <strings.h>           /* strcasecmp — --type validation below */
#include <unistd.h>            /* _exit — see the serve-path shutdown below */

/* Load JO_REPO_ROOT/.env (KEY=VALUE lines) into the environment, mirroring
 * the Node entrypoint's `node --env-file=../.env`. Existing env wins; quotes
 * stripped; blank/`#` lines skipped. */
static void load_dotenv(void) {
  const char *p = getenv("JO_ENV_FILE");
  char path[1024];
  if (p && *p) snprintf(path, sizeof path, "%s", p);
  else snprintf(path, sizeof path, "%s/.env", JO_REPO_ROOT);
  FILE *f = fopen(path, "r");
  if (!f) return;
  char line[4096];
  while (fgets(line, sizeof line, f)) {
    char *s = line;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#' || *s == '\n' || *s == '\0') continue;
    char *eq = strchr(s, '=');
    if (!eq) continue;
    *eq = '\0';
    char *key = s, *val = eq + 1;
    char *end = key + strlen(key);
    while (end > key && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
    /* A trailing comment is not part of the value. The template writes
     * `KEY=          # what it is` for an unset key, and until 2026-12-06 this
     * parser kept the comment as the VALUE: an unset API key read as set
     * (to its own description), PLATFORM_OPERATOR_EMAILS read as
     * "# comma-separated, e.g. you@example.com" so no one was an operator,
     * and an unset BREAK_GLASS_JWT_SECRET became a string published in the
     * template. An unquoted value ends at a '#' that starts it or follows a
     * blank; a '#' inside a value (a URL fragment, a password) is kept. */
    while (*val == ' ' || *val == '\t') val++;
    if (*val != '"' && *val != '\'') {
      for (char *h = val; *h; h++)
        if (*h == '#' && (h == val || h[-1] == ' ' || h[-1] == '\t')) { *h = '\0'; break; }
    }
    size_t vl = strlen(val);
    while (vl && (val[vl - 1] == '\n' || val[vl - 1] == '\r' ||
                  val[vl - 1] == ' ' || val[vl - 1] == '\t')) val[--vl] = '\0';
    if (vl >= 2 && ((val[0] == '"' && val[vl - 1] == '"') ||
                    (val[0] == '\'' && val[vl - 1] == '\''))) {
      val[vl - 1] = '\0'; val++;
    }
    if (*key) setenv(key, val, 0); /* 0 = don't overwrite real env */
  }
  fclose(f);
}

/* Usage text. Kept in one place so the file header above, --help and the error
 * path below cannot drift apart. */
static void usage(FILE *out) {
  fputs(
    "usage: japanosint [MODE]\n"
    "  (no flags) | --selftest    run the boot self-test and exit\n"
    "  --serve                    HTTP server + background scheduler\n"
    "  --sched                    run the scheduler loop in the foreground\n"
    "  --run <id> [entity]        run one registered source through the real sink\n"
    "  --dispatch <id> <entity>   run one source through the OSINT dispatcher and\n"
    "                             print the captured {record_count,records} JSON\n"
    "  --route-eval <file> [ctx]\n"
    "                             score the phase-1 service menu against a labelled\n"
    "                             set (docs/routing-eval.tsv): population<TAB>query<TAB>\n"
    "                             pivot ids that must ALL be on the menu, '|'-separated.\n"
    "                             Prints every miss and a per-population summary; no\n"
    "                             LLM. [ctx] = the analysis model's context in tokens\n"
    "                             (default 16384), from which the menu budget is derived\n"
    "  --analysis-prompt <query> [ctx]\n"
    "                             print the phase-1 analysis prompt a search for\n"
    "                             <query> would send (examples, menu and fenced query\n"
    "                             chosen exactly as the pipeline chooses them); no LLM.\n"
    "                             For measuring what two searches share (prefix reuse)\n"
    "  --live-db                  with JO_DB unset, open the built-in database\n"
    "                             (<repo>/data/japanmap.db, the live one); --serve\n"
    "                             and --sched imply it, every other mode refuses to\n"
    "                             open a database unless JO_DB names one\n"
    "  --list-sources             list the registered sources and exit\n"
    "  --list-urls                TSV: id, kind, engine, category, collector,\n"
    "                             interval, method, url for every source\n"
    "  --source-meta              TSV of every scheduled row's cadence and what it reads\n"
    "                             (for tools/static_cadence_sweep.py)\n"
    "  --schedule                 TSV: how each source is actually scheduled (interval\n"
    "                             that runs, what decided it, health, next due)\n"
    "  --layer-coverage           TSV: the map layer each source resolves to, and its declared coordinates\n"
    "  --collector-census         TSV of collector key, source count, top categories (for tools/gen_collectors_def.py)\n"
    "  --dump-source-cards        print id<TAB>kind<TAB>category<TAB>card for every\n"
    "                             source: the exact text the service index embeds\n"
    "                             (\\n \\t \\\\ escaped), for tools/batch_exclusions.py\n"
    "  --list-pivots              TSV of every entity pivot: id, collector, engine,\n"
    "                             entity types and their provenance, hp shape gate,\n"
    "                             key_env, method, url; no database, no network\n"
    "  --rejudge <file>           re-decide recorded dispatch answers (JSONL, one\n"
    "                             osint_rejudge() input per line) with today's code;\n"
    "                             no source is run, no database, no network\n"
    "  --host-agents              the per-host User-Agent table (core/host_agents.def) as TSV\n"
    "  --discover-feeds <file> [--jobs N]\n"
    "                             ask each site in <file> (URL or host per line) which\n"
    "                             RSS/Atom feeds its homepage declares, fetch them and\n"
    "                             print a TSV verdict per feed (PASS, TAKEOVER_SUSPECT,\n"
    "                             REGISTERED, ...); no database\n"
    "  --ingest <id> <file> [--type email|username|phone|password|auto]\n"
    "           [--materialize] [--dry-run]\n"
    "                             offline breach-dump ingest (no DB, no network)\n"
    "  --help                     this text\n", out);
}

/* Is argv[i] the start of the NEXT flag rather than an operand? Source ids and
 * entities (domains, IPs, emails, corporate numbers) never begin with "--", so
 * this separates "the operand is missing" from "the operand is unusual". */
static int is_flag(const char *a) { return a && a[0] == '-' && a[1] == '-'; }

/* --collector-census: sort by collector, then category, so one pass counts both. */
static int census_cmp(const void *x, const void *y) {
  const source_def *a = *(const source_def *const *)x, *b = *(const source_def *const *)y;
  int r = strcmp(a->collector ? a->collector : "", b->collector ? b->collector : "");
  if (r) return r;
  return strcmp(a->category ? a->category : "", b->category ? b->category : "");
}

int main(int argc, char **argv) {
  /* The registry is complete once the constructors have run; index it (and
   * report any DUPLICATE id) before anything looks a source up. */
  registry_freeze();
  /* Order matters: the api-keys.json overlay is applied FIRST so it wins over
   * .env, matching keysapi.c's resolved_env(). Both use overwrite=0, so a real
   * shell export still beats either. */
  keysapi_apply_overlay_env();
  load_dotenv();

  /* ARGUMENT VALIDATION, BEFORE ANY SIDE EFFECT.
   *
   * Every mode below is selected by scanning argv for its flag and was silently
   * skipped when its operands were absent. The fall-through landed on the
   * no-flag default -- the boot self-test -- so
   *
   *     japanosint --run "$SOURCE_ID"      # SOURCE_ID unset or empty
   *     japanosint --dispatch DNS_RECORDS  # entity forgotten
   *     japanosint --colllect-everything   # flag typo
   *
   * each printed "[selftest] PASS" and exited 0. An operator script or a CI
   * step asking for a collection run got the strongest success signal this
   * binary can emit while collecting precisely nothing, and the typo case
   * survives review longest because it looks like it worked.
   *
   * That is the same silent-nothing failure the house rules exist against (an
   * EMPTY_RESULTSET source, a row that is registered but unreachable): a run
   * that did no work must not be indistinguishable from one that did. So an
   * unrecognised flag and a missing operand are hard errors with a usage
   * message, and the self-test stays what it always was -- what you get when
   * you ask for nothing in particular.
   *
   * Validated here rather than at each use site so the failure is reported
   * before db_open() creates a database file. */
  /* `--selftest` is in this list for a reason worth recording. The file header
   * has always advertised it and `make selftest` has always invoked it, but it
   * was never parsed — it worked only because an unrecognised flag used to fall
   * through to the no-flag default, which IS the self-test.
   * docs/backend-structure-and-pipeline-report.md:108 already noted the flag
   * "is never parsed". Rejecting unknown flags above turns that latent nothing
   * into a hard failure of the CI step that runs it, so the flag is now real:
   * an explicit request for the run that used to happen by accident. */
  static const char *KNOWN[] = {
    "--serve", "--sched", "--list-sources", "--list-urls", "--schedule", "--source-meta", "--layer-coverage", "--collector-census", "--dump-source-cards",
    "--discover-feeds", "--jobs", "--host-agents",
    "--run", "--dispatch", "--list-pivots", "--rejudge", "--route-eval", "--analysis-prompt",
    "--ingest", "--type", "--materialize", "--dry-run",
    "--selftest", "--live-db", "--help", "-h", NULL
  };
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] != '-') continue;              /* an operand, not a flag */
    if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
      usage(stdout);
      return 0;
    }
    int known = 0;
    for (int k = 0; KNOWN[k]; k++)
      if (!strcmp(argv[i], KNOWN[k])) { known = 1; break; }
    if (!known) {
      fprintf(stderr, "japanosint: unknown option %s\n", argv[i]);
      usage(stderr);
      return 2;
    }
    /* Required operands. `--run`'s trailing entity is optional, so only its
     * first operand is checked. */
    int need = !strcmp(argv[i], "--run")      ? 1
             : !strcmp(argv[i], "--dispatch") ? 2
             : !strcmp(argv[i], "--route-eval") ? 1
             : !strcmp(argv[i], "--analysis-prompt") ? 1
             : !strcmp(argv[i], "--ingest")   ? 2
             : !strcmp(argv[i], "--rejudge")  ? 1
             : !strcmp(argv[i], "--type")     ? 1 : 0;
    for (int n = 1; n <= need; n++) {
      if (i + n >= argc || is_flag(argv[i + n])) {
        fprintf(stderr, "japanosint: %s needs %d operand%s\n",
                argv[i], need, need == 1 ? "" : "s");
        usage(stderr);
        return 2;
      }
    }
  }

  /* --host-agents: core/host_agents.def as TSV, for tools/probe_hp_batch.py. */
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--host-agents")) { http_host_agents_dump(stdout); return 0; }

  /* --discover-feeds <file> [--jobs N]: no database. core/feeddisc.c. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--discover-feeds")) continue;
    if (i + 1 >= argc) { fprintf(stderr, "usage: --discover-feeds <file> [--jobs N]\n"); return 2; }
    int jobs = 16;
    for (int j = 1; j + 1 < argc; j++)
      if (!strcmp(argv[j], "--jobs")) jobs = atoi(argv[j + 1]);
    http_client_global_init();
    return feeddisc_main(argv[i + 1], jobs);
  }

  /* --dump-source-cards: no database, no network — the registry and the one
   * card builder only, so tools/batch_exclusions.py --semantic embeds exactly
   * the text the service index embeds (core/source_card.h). One line per
   * source; the card's own newline/tab/backslash are escaped so a line is a
   * row. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--dump-source-cards")) continue;
    const source_card *cards = NULL;
    int n = source_cards_all(&cards);
    for (int k = 0; cards && k < n; k++) {
      if (!cards[k].text) continue;
      printf("%s\t%s\t%s\t", cards[k].def->id, source_kind_name(cards[k].kind),
             cards[k].category ? cards[k].category : "");
      for (const char *p = cards[k].text; *p; p++) {
        if (*p == '\n') fputs("\\n", stdout);
        else if (*p == '\t') fputs("\\t", stdout);
        else if (*p == '\\') fputs("\\\\", stdout);
        else putchar(*p);
      }
      putchar('\n');
    }
    return 0;
  }

  /* --list-pivots: no database, no network. THE list the pivot sweep
   * (tools/audit-harness/pivot_sweep.py) takes its work from: every row
   * registry_is_entity_pivot() accepts — the one definition the dispatcher and
   * the service index use — with the entity types its card derives and the
   * facts they were derived from (core/source_card.h). `want`, `key_env`,
   * `method` and the url template are the hp row's own declaration; a
   * hand-written collector has none and prints "-". Nothing here is inferred:
   * an unlabelled pivot prints an empty type list, as the card holds it. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--list-pivots")) continue;
    static const char *const WANT[] = { "any", "domain", "ip", "email", "numeric",
      "hash", "icao24", "eth", "btc", "asn" };
    const source_card *cards = NULL;
    int n = source_cards_all(&cards);
    printf("id\tcollector\tengine\tentity_types\tprovenance\twant\tkey_env\tmethod\turl"
           "\troute_types\troute_sample\n");
    for (int k = 0; cards && k < n; k++) {
      const source_def *d = cards[k].def;
      if (!registry_is_entity_pivot(d)) continue;
      const hp_source *h = hp_spec_get(d->id);
      printf("%s\t%s\t%s\t", d->id, d->collector ? d->collector : "-",
             d->engine ? d->engine : "native");
      int first = 1;
      for (int b = 0; b < SC_ET_COUNT; b++)
        if (cards[k].entity_types & (1u << b)) {
          printf("%s%s", first ? "" : ",", source_entity_type_name(b));
          first = 0;
        }
      const char *url = h && h->url ? h->url : d->url ? d->url : "-";
      printf("\t%s\t%s\t%s\t%s\t",
             cards[k].entity_provenance ? cards[k].entity_provenance : "",
             h ? ((unsigned)h->want < sizeof WANT / sizeof *WANT ? WANT[h->want] : "?") : "-",
             h && h->key_env ? h->key_env : "-",
             h ? (h->post_body ? "POST" : "GET") : "-");
      for (const char *p = url; *p; p++)        /* a url never holds these; a row must stay a row */
        putchar(*p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
      /* core/route_types.h's finer label and the table's sample — the
       * sweep's sample comes from here when the card cannot say */
      char lab[256];
      const char *smp = route_pivot_sample(d->id);
      printf("\t%s\t", route_pivot_label(d->id, lab, sizeof lab));
      for (const char *p = smp ? smp : ""; *p; p++)
        putchar(*p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
      putchar('\n');
    }
    return 0;
  }

  /* --rejudge <file>: no database, no network, no source run. Each input
   * line is one osint_rejudge() object (core/osint_dispatch.h) plus an opaque
   * "key" that is echoed back, so the caller can join the answer to its own
   * record. One output line per input line, in order; a line that does not
   * parse answers {"key":…,"rejudge_error":…} rather than being skipped — a
   * replay that silently judged fewer lines than it was given would report
   * "nothing changed" about answers it never read. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--rejudge")) continue;
    FILE *f = fopen(argv[i + 1], "r");        /* /dev/stdin for a pipe */
    if (!f) { fprintf(stderr, "japanosint: cannot open %s\n", argv[i + 1]); return 1; }
    char *line = NULL; size_t cap = 0; ssize_t len;
    while ((len = getline(&line, &cap, f)) >= 0) {
      if (len == 0 || line[0] == '\n') continue;
      cJSON *rec = cJSON_Parse(line);
      cJSON *out = rec ? osint_rejudge(rec) : NULL;
      if (!out) {
        out = cJSON_CreateObject();
        cJSON_AddStringToObject(out, "rejudge_error",
                                rec ? "not a rejudge record" : "not JSON");
      }
      const cJSON *key = rec ? cJSON_GetObjectItem(rec, "key") : NULL;
      if (cJSON_IsString(key)) cJSON_AddStringToObject(out, "key", key->valuestring);
      char *txt = cJSON_PrintUnformatted(out);
      if (txt) puts(txt);
      free(txt);
      cJSON_Delete(out);
      cJSON_Delete(rec);
    }
    free(line);
    fclose(f);
    return 0;
  }

  int selftest = 1; /* P1 default */
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--serve")) selftest = 0;

  /* Which database a process opens when JO_DB is unset (core/db.c
   * db_default_path). The compiled-in default is the LIVE database, so only
   * the modes that exist to run against it (--serve, --sched) or an explicit
   * --live-db may fall back to it; every other mode, and every test or tool
   * that links core/db.c, must name its file with JO_DB or is refused. */
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--serve") || !strcmp(argv[i], "--sched") ||
        !strcmp(argv[i], "--live-db"))
      db_allow_default_path();

  /* Offline breach-dump ingest (no DB, no network):
   *   --ingest <source_id> <file> [--type email|username|phone|password|auto]
   * Runs the streaming ingest pipeline (core/breach_index.c) into the sharded
   * local index under $JO_BREACH_DIR. Password ingest expects Pwned Passwords
   * "SHA1HEX:count" lines. See docs/breach-check-pipeline.md. */
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--ingest")) {
      if (i + 2 >= argc) {
        fprintf(stderr, "usage: --ingest <source_id> <file> "
                        "[--type email|username|phone|password|auto] "
                        "[--materialize] [--dry-run]\n");
        return 2;
      }
      const char *sid = argv[i + 1], *file = argv[i + 2];
      breach_type t = BT_AUTO;
      int materialize = 0, dry_run = 0;
      for (int j = 1; j < argc; j++) {
        if (!strcmp(argv[j], "--type") && j + 1 < argc) {
          /* breach_type_parse() answers BT_AUTO for anything it does not
           * recognise, which is the right default for a caller that supplied
           * no type at all (the HTTP ingest path) and the wrong answer for one
           * that spelled a type out. `--type passwrod` silently ingested a
           * Pwned-Passwords "SHA1HEX:count" file in auto mode — every line
           * classified by shape rather than as a password hash — and exited 0.
           * An explicit type that did not survive the parse is a typo, so say
           * so rather than quietly substituting a different mode. */
          t = breach_type_parse(argv[j + 1]);
          if (t == BT_AUTO && strcasecmp(argv[j + 1], "auto") != 0) {
            fprintf(stderr, "japanosint: unknown --type %s "
                            "(email|username|phone|password|auto)\n", argv[j + 1]);
            return 2;
          }
        }
        if (!strcmp(argv[j], "--materialize")) materialize = 1;
        if (!strcmp(argv[j], "--dry-run")) dry_run = 1;
      }
      /* --materialize also indexes each datapoint as searchable intel in the
       * breach_items table; without it, ingest stays offline/DB-free.
       * --dry-run persists nothing and just projects the row/disk cost. */
      db_handle mdb = {0};
      db_handle *dbp = NULL;
      if (materialize && !dry_run) {
        if (db_open(&mdb, NULL, NULL) != 0) {
          fprintf(stderr, "[ingest] cannot open database for --materialize\n");
          return 1;
        }
        dbp = &mdb;
      }
      /* _ex, not breach_index_ingest (2026-11-12): the _ex form is the
       * superset that also returns the lines lib/bigfile.c skipped as
       * over-long (never read, NOT in rows_in). The HTTP job path
       * (core/breach_jobs.c) already carried that count as data; the CLI
       * summary dropped it, so a skip showed only as a separate stderr line.
       * It is appended to the summary when non-zero, after the existing
       * fields, so the line's established prefix is unchanged. */
      unsigned long long in = 0, nw = 0, sk = 0;
      int rc = breach_index_ingest_ex(sid, file, t, &in, &nw, &sk,
                                      dbp, materialize, dry_run);
      if (dbp) db_close(&mdb);
      if (rc != 0) { fprintf(stderr, "[ingest] cannot open %s\n", file); return 1; }
      char skipped[96] = "";
      if (sk) snprintf(skipped, sizeof skipped,
                       " rows_skipped=%llu (over-long, not ingested)", sk);
      if (dry_run) {
        /* rough breach_items footprint: ~150 B/row incl. the FTS index. */
        double mb = (double)nw * 150.0 / (1024.0 * 1024.0);
        printf("[ingest:dry-run] source=%s type=%s rows_in=%llu rows_new=%llu "
               "est_breach_items=%llu est_disk=%.1f MB (nothing written)%s\n",
               sid, breach_type_name(t), in, nw, nw, mb, skipped);
      } else {
        printf("[ingest] source=%s type=%s rows_in=%llu rows_new=%llu%s%s\n",
               sid, breach_type_name(t), in, nw,
               materialize ? " (materialized to breach_items)" : "", skipped);
      }
      return 0;
    }
  }

  /* --list-sources: the registry is compiled in, so this needs no database.
   * It used to run after db_open() below, and launch.sh calls it on every
   * start to count the registered sources — so each start opened the live
   * database first, and with a large write-ahead log left by an unclean stop
   * that meant reading the whole log (66 GB, about half an hour over /mnt/c,
   * measured 2026-12-05) before the launcher could even start the server.
   * `interval` is the compiled-in default, as it always was here; --schedule
   * is the command that reports the interval that actually runs. */
  /* --list-urls: no database, no network. Every registered source with the
   * URL it is read from — the hp row's own template when it has one, else the
   * source_def's url (for a hand-written collector that is the human-facing
   * portal, not the request, and the `engine` column says which it is). The
   * input of tools/audit_pivot_capability.py, which asks of every scheduled
   * row whether its upstream could answer an entity, and of every pivot
   * whether its collection could be read whole. */
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--list-urls")) continue;
    const source_def **a = registry_all();
    printf("id\tkind\tengine\tcategory\ttopic\tcollector\tinterval\tmethod\turl"
           "\tderive_family\tderive_enabled\tderived\n");
    for (int k = 0; k < registry_count(); k++) {
      const source_def *d = a[k];
      const hp_source *h = hp_spec_get(d->id);
      const char *kind = d->collector && d->collector[0] == '_' ? "pod"
                       : registry_is_entity_pivot(d) ? "pivot"
                       : d->update_interval_sec > 0 ? "scheduled" : "never";
      const char *url = h && h->url ? h->url : d->url ? d->url : "-";
      printf("%s\t%s\t%s\t%s\t%s\t%s\t%d\t%s\t", d->id, kind,
             d->engine ? d->engine : "native", d->category ? d->category : "-",
             source_topic_of(d->category),
             d->collector ? d->collector : "-", d->update_interval_sec,
             h ? (h->post_body ? "POST" : "GET") : "-");
      for (const char *p = url; *p; p++)
        putchar(*p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
      /* The derived-pivot template is the ENGINE's (lib/derive_pivot.c), so
       * the audit tool measures exactly what a derived run would send. Only an
       * hp row can RUN a derived URL (hp_run_derived_set); another engine's
       * row gets its family and template for the audit, never `enabled`. */
      char dv[4096];
      derive_info di;
      memset(&di, 0, sizeof di);
      size_t dn = strcmp(url, "-") ? derive_pivot_url(url, h && h->post_body, dv, sizeof dv, &di) : 0;
      if (!h) di.enabled = 0;
      printf("\t%s\t%d\t", di.family ? di.family : "-", di.enabled);
      for (const char *p = dn ? dv : "-"; *p; p++)
        putchar(*p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
      putchar('\n');
    }
    return 0;
  }

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--list-sources")) continue;
    const source_def **a = registry_all();
    for (int k = 0; k < registry_count(); k++)
      printf("%-22s collector=%-12s interval=%d kind=%s\n",
             a[k]->id, a[k]->collector, a[k]->update_interval_sec,
             source_def_kind_name(source_def_kind_of(a[k])));
    return 0;
  }

  db_handle db = {0};
  if (db_open(&db, NULL, NULL) != 0) return 1;
  cadence_init(&db);         /* the system-wide cadence policy (core/cadence.h) */
  source_interval_init(&db);  /* per-source interval overrides (core/source_interval.h) */
  url_override_reload(&db);   /* apply any verified collector URL-swap repairs */

  /* P4: --run <source_id> [entity]  → run one source through the real sink. */
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--run") && i + 1 < argc) {
      const source_def *d = registry_get(argv[i + 1]);
      if (!d) { fprintf(stderr, "unknown source %s\n", argv[i + 1]); db_close(&db); return 2; }
      const char *ent = (i + 2 < argc) ? argv[i + 2] : NULL;
      int rc = scheduler_run_source(&db, d, ent);
      db_close(&db);
      return rc == 0 ? 0 : 1;
    }
    /* --dispatch <source_id> <entity> → run one source through the OSINT
     * dispatcher (not the scheduler) and print the captured result JSON. This
     * is the seam the exhaustive-use rule cares about: `record_count` must
     * equal the number of records the source emitted, and `records` must carry
     * all of them (docs/SOURCE_EXHAUSTIVENESS.md). */
    if (!strcmp(argv[i], "--dispatch") && i + 2 < argc) {
      http_client *hc = http_client_new();
      llm_client lc; llm_init(&lc, hc);
      intel_sink sink = intel_sink_make(&db, argv[i + 1], "legacy");
      osint_result r;
      osint_dispatch_operator(&db, &lc, argv[i + 1], argv[i + 2], NULL, &sink, &r);
      printf("service=%s success=%d records=%d notices=%d\n%s\n", r.service,
             r.success, r.records, r.notices, r.data ? r.data : "(no data)");
      if (r.resolved_from) printf("resolved_from=%s\n", r.resolved_from);
      if (r.error) printf("error=%s\n", r.error);
      /* What the verdict above was decided from, LAST so the lines before it
       * keep their positions: the pivot sweep records it and `--rejudge`
       * replays it (osint_result.run_rc). */
      printf("run: rc=%d emitted=%d refused=%d hosts=%d hosts_ok=%d\n",
             r.run_rc, r.emitted, r.refused, r.hosts, r.hosts_ok);
      /* The outcome and provenance (2026-12-07), after the run line so a
       * reader of the lines above sees them where they always were. */
      { cJSON *pv = osint_provenance_json(&r);
        char *pj = pv ? cJSON_PrintUnformatted(pv) : NULL;
        printf("outcome=%s%s%s provenance=%s\n", r.outcome ? r.outcome : "-",
               r.outcome_why[0] ? "/" : "", r.outcome_why, pj ? pj : "null");
        free(pj); cJSON_Delete(pv); }
      /* The answer's shape, last (2026-12-11): what `pivot_sweep.py
       * template` compares between two impossible entities
       * (core/answer_template.h). "-" when it cannot be compared. */
      printf("shape=%d:%s\n", r.emitted, r.shape[0] ? r.shape : "-");
      osint_result_free(&r);
      intel_sink_free(&sink);
      http_client_free(hc);
      db_close(&db);
      return 0;
    }
    /* --route-eval <file> [ctx] → what the analysis model would be OFFERED
     * for each labelled query, scored against the pivots that query needs.
     * It calls osint_phase1_menu(), the function the pipeline itself calls,
     * so the number is about the product and not about a re-implementation
     * of it. No LLM is involved: a pivot that is not on the menu cannot be
     * chosen however good the model is, and that is the part measured here.
     * Whether the service index answered is printed with the result, because
     * a registry-order number and a semantic one are different measurements.
     * Exit 1 when the SET is wrong (an expected id that is not a registered
     * entity pivot), never for a low score — this is a measurement, not a
     * gate. */
    /* --analysis-prompt <query> [ctx] → the phase-1 prompt, byte for byte as
     * osint_pipeline_run() builds it: the same fewshot_select(), the same
     * budget, the same osint_phase1_menu(), the same prompt_analysis_with().
     * The fence id is random per call, as in a search. Written for measuring
     * how much of one search's prompt the next one shares (llama-server
     * reuses the longest common token prefix); no LLM is called. */
    if (!strcmp(argv[i], "--analysis-prompt") && i + 1 < argc) {
      const char *q = argv[i + 1];
      int ctx_tokens = (i + 2 < argc && !is_flag(argv[i + 2]))
                       ? atoi(argv[i + 2]) : 16384;
      size_t ctx_chars = llm_ctx_chars_of(ctx_tokens, 2048);
      fewshot_note fsn;
      char *fsblock = fewshot_select(&db, q, &fsn);
      long budget = osint_phase1_menu_budget(ctx_chars, q, fsblock, NULL);
      char **ids = NULL; int n = 0;
      osint_catalogue_note cat; osint_menu_info mi;
      char *menu = osint_phase1_menu(&db, q, (size_t)budget, &cat, &ids, &n, &mi);
      char *p = prompt_analysis_with(q, menu ? menu : "", fsblock);
      fprintf(stderr, "analysis-prompt: %zu bytes; examples %s (%d of %d, %d by "
                      "similarity); menu %d ids, %s; budget %ld bytes\n",
              p ? strlen(p) : (size_t)0, fsblock ? "retrieved" : "static",
              fsn.chosen, fsn.total, fsn.by_similarity, n,
              mi.semantic ? "semantic" : "registry order", budget);
      if (p) fputs(p, stdout);
      free(p); free(menu); free(fsblock);
      for (int k = 0; k < n; k++) free(ids[k]);
      free(ids);
      db_close(&db);
      return p ? 0 : 1;
    }
    if (!strcmp(argv[i], "--route-eval") && i + 1 < argc) {
      /* The budget is derived exactly as a search derives it, from a context
       * size in TOKENS: launch.sh's default LLAMA_CTX unless one is given. */
      int ctx_tokens = (i + 2 < argc && !is_flag(argv[i + 2]))
                       ? atoi(argv[i + 2]) : 32768;
      size_t ctx_chars = llm_ctx_chars_of(ctx_tokens, 2048);
      long bud_min = -1, bud_max = 0, menu_sum = 0;
      FILE *f = fopen(argv[i + 1], "r");
      if (!f) { perror(argv[i + 1]); db_close(&db); return 2; }
      enum { NPOP = 8 };
      char popn[NPOP][32]; int popq[NPOP] = {0}, popok[NPOP] = {0}, npop = 0;
      int want_ids = 0, got_ids = 0, bad_ids = 0, nsem = 0, nq = 0;
      long der_sum = 0; int nder = 0;
      char line[4096];
      while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        char *q = strchr(line, '\t');
        char *exp = q ? strchr(q + 1, '\t') : NULL;
        if (!q || !exp) { fprintf(stderr, "route-eval: malformed line: %s\n", line); bad_ids++; continue; }
        *q++ = 0; *exp++ = 0;
        int pi = 0;
        while (pi < npop && strcmp(popn[pi], line)) pi++;
        if (pi == npop) {
          if (npop == NPOP) { fprintf(stderr, "route-eval: too many populations\n"); bad_ids++; continue; }
          snprintf(popn[npop++], sizeof popn[0], "%.31s", line);
        }
        char **ids = NULL; int n = 0;
        osint_catalogue_note cat; osint_menu_info mi;
        char *fsblock = fewshot_select(&db, q, NULL);
        long budget = osint_phase1_menu_budget(ctx_chars, q, fsblock, NULL);
        free(fsblock);
        if (bud_min < 0 || budget < bud_min) bud_min = budget;
        if (budget > bud_max) bud_max = budget;
        char *menu = osint_phase1_menu(&db, q, (size_t)budget, &cat, &ids, &n, &mi);
        free(menu);
        nq++; popq[pi]++; menu_sum += n;
        if (mi.semantic) nsem++;
        /* The derived-pivot section is the tail of `ids` (osint_phase1_menu);
         * listed so a reader can judge what was offered, not only count it. */
        if (mi.derived > 0) {
          der_sum += mi.derived; nder++;
          printf("DERIVED\t%s\t%s\t", popn[pi], q);
          for (int k = n - mi.derived; k < n; k++)
            printf("%s%s", k > n - mi.derived ? "|" : "", ids[k]);
          printf("\n");
        }
        char missing[2048] = ""; int miss = 0;
        for (char *save = NULL, *e = strtok_r(exp, "|", &save); e;
             e = strtok_r(NULL, "|", &save)) {
          const source_def *d = registry_get(e);
          if (!d || !registry_is_entity_pivot(d)) {
            fprintf(stderr, "route-eval: '%s' (query '%s') is not a registered "
                            "entity pivot — fix the set\n", e, q);
            bad_ids++;
            continue;
          }
          want_ids++;
          int on = 0;
          for (int k = 0; k < n && !on; k++) on = !strcmp(ids[k], e);
          if (on) got_ids++;
          else {
            size_t ml = strlen(missing);
            snprintf(missing + ml, sizeof missing - ml, "%s%s", miss ? "|" : "", e);
            miss++;
          }
        }
        if (!miss) popok[pi]++;
        else printf("MISS\t%s\t%s\tnot on the menu: %s\t(menu of %d, %s)\n",
                    popn[pi], q, missing, n,
                    mi.semantic ? "semantic" : "registry order");
        for (int k = 0; k < n; k++) free(ids[k]);
        free(ids);
      }
      fclose(f);
      int allok = 0;
      for (int k = 0; k < npop; k++) {
        printf("%-10s all expected pivots on the menu: %d of %d queries\n",
               popn[k], popok[k], popq[k]);
        allok += popok[k];
      }
      printf("total      all expected pivots on the menu: %d of %d queries; "
             "%d of %d expected pivots offered\n", allok, nq, got_ids, want_ids);
      printf("menu       %d of %d queries ranked by the service index%s; mean "
             "menu %ld ids; menu budget %ld-%ld bytes (a %d-token context less "
             "the measured prompt)\n", nsem, nq,
             nsem == nq ? "" : " (the rest fell back to registry order)",
             nq ? menu_sum / nq : 0, bud_min < 0 ? 0 : bud_min, bud_max, ctx_tokens);
      printf("derived    %d of %d queries offered derived pivots; %ld in all "
             "(JO_DERIVED_ROUTE_K; they share the mean menu above)\n",
             nder, nq, der_sum);
      db_close(&db);
      return bad_ids ? 1 : 0;
    }
    if (!strcmp(argv[i], "--schedule")) {
      /* How every registered source is ACTUALLY scheduled, from the functions
       * the dispatcher itself plans with (sched_next_delay / sched_next_due)
       * under the policy, overrides and health state in this database — one
       * TSV row per source. `runs_every` is the figure that runs; the columns
       * before it are what composed it. */
      const source_def **a = registry_all();
      sched_policy pol; sched_policy_load(&pol);
      time_t now = time(NULL);
      printf("id\tcollector\tsource_kind\tkind\tdeclared\tadaptive\tmeasured\toverride\t"
             "runs_every\tbasis\tfailures\tlast_run\tnext_due_in\texempt\n");
      for (int k = 0; k < registry_count(); k++) {
        const source_def *d = a[k];
        sched_state st; sched_state_load_one(&db, d->id, &st);
        int sched = d->update_interval_sec > 0, pod = sched_is_pod(d);
        long ov = sched ? source_interval_for(d->id) : 0;
        long base = sched_row_base(&st, d);
        /* a pod or a realtime row runs outside the policy: the same rule
         * source_interval_default() applies (cadence_exempt_reason) */
        const char *exempt = sched ? cadence_exempt_reason(d) : NULL;
        const char *basis = !sched ? "on-demand" : ov > 0 ? "override"
                          : st.quarantined ? "quarantine-probe"
                          : st.consecutive_failures > 0 ? "backoff"
                          : exempt ? exempt   /* pod / realtime: runs as declared, outside the global interval */
                          : strcmp(cadence_mode_for_def(d, base), "declared")
                          ? cadence_mode_for_def(d, base)
                          : base != d->update_interval_sec ? "measured" : "declared";
        time_t due = sched_next_due(&st, &pol, d, st.last_run);
        printf("%s\t%s\t%s\t%s\t%d\t%d\t%ld\t%ld\t%ld\t%s\t%d\t%ld\t",
               d->id, d->collector, source_def_kind_name(source_def_kind_of(d)), pod ? "pod" : !sched ? "pivot" : "scheduled",
               d->update_interval_sec, d->adaptive_interval, st.freshness_interval,
               ov, sched_next_delay(&st, &pol, d), basis,
               st.consecutive_failures, (long)st.last_run);
        /* `exempt` is cadence_exempt_reason: why the policy does not move this
         * row ("pod" | "realtime"), shown even when a per-source override, a
         * quarantine or a backoff is what decides `basis` ("-" = governed). */
        if (!sched) printf("\t%s\n", "-");
        else printf("%ld\t%s\n", due > now ? (long)(due - now) : 0L, exempt ? exempt : "-");
      }
      db_close(&db);
      return 0;
    }
    if (!strcmp(argv[i], "--source-meta")) {
      /* What tools/static_cadence_sweep.py classifies from: every scheduled
       * row's declared cadence and what it reads. For an hpengine row the
       * url, record_type and paging flags are the row's own declaration; a
       * hand-written collector prints its source_def url (often a portal). */
      const source_def **a = registry_all();
      printf("id\tcollector\tengine\tcategory\tdeclared\tadaptive\t"
             "record_type\tpage_resume\twindow_days\turl\tname\tdescription\n");
      for (int k = 0; k < registry_count(); k++) {
        const source_def *d = a[k];
        if (d->update_interval_sec <= 0) continue;
        const hp_source *h = hp_source_get(d->id);
        const char *f[3] = { h && h->url ? h->url : d->url, d->name, d->description };
        printf("%s\t%s\t%s\t%s\t%d\t%d\t%s\t%d\t%d",
               d->id, d->collector ? d->collector : "", d->engine ? d->engine : "",
               d->category ? d->category : "", d->update_interval_sec,
               d->adaptive_interval, h && h->record_type ? h->record_type : "",
               h ? h->page_resume : 0, h ? h->window_days : 0);
        for (int j = 0; j < 3; j++) {
          putchar('\t');
          for (const char *p = f[j] ? f[j] : ""; *p; p++)
            putchar(*p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
        }
        putchar('\n');
      }
      db_close(&db);
      return 0;
    }
    if (!strcmp(argv[i], "--layer-coverage")) {
      /* Which map layer each registered source resolves to, through the one
       * resolver /api/layers uses (core/layertab.c), with what the row
       * STATICALLY declares about coordinates. `layer` empty = no curated or
       * declared layer: its geocoded rows land in the generated rt-<record_type>
       * catch-all. `geo` lists declarations only (lat_key, latlon, outSR,
       * srsName, vgeo); an empty `geo` is "not declared", not "has no
       * coordinates": a hand-written run() and hp_auto_geo are only visible
       * in the database. Read by tools/layer_coverage.py. */
      const source_def **a = registry_all();
      printf("id\tcollector\tengine\tkind\tcategory\trecord_type\tgeo\tlayer\n");
      for (int k = 0; k < registry_count(); k++) {
        const source_def *d = a[k];
        const hp_source *h = hp_source_get(d->id);
        const char *url = h && h->url ? h->url : (d->url ? d->url : "");
        char geo[64]; geo[0] = 0;
        if (h && h->lat_key && h->lon_key) strcat(geo, "lat_key,");
        if (h && (h->latlon_key || h->lonlat_key)) strcat(geo, "latlon,");
        if (strstr(url, "outSR=")) strcat(geo, "outSR,");
        if (strstr(url, "srsName=") || strstr(url, "srsname=")) strcat(geo, "srsName,");
        if (d->engine && !strcmp(d->engine, "vgeo")) strcat(geo, "vgeo,");
        size_t gl = strlen(geo);
        if (gl) geo[gl - 1] = 0;
        const char *lay = layertab_layer_for_source(d->id);
        static const char *kn[] = { "feed", "pivot", "pod", "probe" };
        int kd = (int)source_def_kind_of(d);
        printf("%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n", d->id,
               d->collector ? d->collector : "", d->engine ? d->engine : "native",
               kd >= 0 && kd < 4 ? kn[kd] : "?", d->category ? d->category : "",
               h && h->record_type ? h->record_type : "", geo, lay ? lay : "");
      }
      db_close(&db);
      return 0;
    }
    if (!strcmp(argv[i], "--collector-census")) {
      /* The census tools/gen_collectors_def.py reads: one row per collector
       * key with its source count and its top categories. It used to need a
       * running server and GET /api/collectors; the registry alone knows it. */
      const source_def **a = registry_all();
      int n = registry_count();
      const source_def **v = malloc((size_t)(n > 0 ? n : 1) * sizeof *v);
      if (!v) { db_close(&db); return 1; }
      memcpy(v, a, (size_t)n * sizeof *v);
      qsort(v, (size_t)n, sizeof *v, census_cmp);
      printf("# collector census - ./bin/japanosint --collector-census (registry %d sources)\n", n);
      printf("key\tsources\tcategories\n");
      for (int k = 0; k < n;) {
        const char *col = v[k]->collector ? v[k]->collector : "";
        int j = k;
        while (j < n && !strcmp(v[j]->collector ? v[j]->collector : "", col)) j++;
        /* [k, j) is one collector, sorted by category: count runs, keep top 3 */
        struct { const char *cat; int n; } top[3] = {{0, 0}, {0, 0}, {0, 0}};
        for (int c = k; c < j;) {
          const char *cat = v[c]->category ? v[c]->category : "";
          int d = c;
          while (d < j && !strcmp(v[d]->category ? v[d]->category : "", cat)) d++;
          int cnt = d - c;
          for (int t = 0; t < 3; t++)
            if (cnt > top[t].n) {
              for (int u = 2; u > t; u--) top[u] = top[u - 1];
              top[t].cat = cat; top[t].n = cnt; break;
            }
          c = d;
        }
        printf("%s\t%d\t", col, j - k);
        for (int t = 0; t < 3 && top[t].n; t++)
          printf("%s%s:%d", t ? ";" : "", top[t].cat, top[t].n);
        printf("\n");
        k = j;
      }
      free(v);
      db_close(&db);
      return 0;
    }
    if (!strcmp(argv[i], "--sched")) { scheduler_loop(&db); db_close(&db); return 0; }
  }

  if (!selftest) {
    /* P3 serve path: no heavy preamble (integrity scan + 5s llm probe would
     * delay the listener). PORT env overrides; default 4000. */
    int port = jo_env_int("PORT", 4000, 0, 65535);
    /* Fold the write-ahead log back now, while this is the only connection
     * in the process (see db_boot_checkpoint). */
    fprintf(stderr, "[db] database open; folding the write-ahead log before "
                    "listening\n");
    db_boot_checkpoint(&db);
    /* Best-effort: load the breach catalog so breaches surface as intel sources.
     * Idempotent upsert; a missing file just logs and continues. The committed
     * seed TSV is the source of truth and needs no Node preprocessing step, so
     * try it first and fall back to the generated JSON manifest only if it is
     * unreadable (older checkouts that have the JSON but not the TSV). */
    if (breach_meta_load_seed_tsv(&db, NULL, NULL) < 0)
      breach_meta_load_manifest(&db, NULL);
    /* Pre-warm the alert rule cache so the first ingested row of the process
     * doesn't pay the load. Purely an optimisation — the cache is lazy and
     * its mutex is statically initialised, so everything works without it. */
    uploadapi_migrate(&db);
    alert_eval_init(&db);
    /* Entity-watchlist reconciling sweep (roadmap 21). Entity extraction runs
     * asynchronously, long after emit() — so an entity-term rule evaluated
     * only at ingest would match nothing and the feature would silently never
     * fire. WITHOUT THIS LINE, WATCHLISTS DO NOT WORK. */
    alert_eval_sweep_start(&db);
    scheduler_start_background(&db);   /* serve + refresh collectors (Node parity) */
    /* Only beside a scheduler: a server started with JO_NO_SCHED writes
     * little, and is often a second process next to the one that owns this. */
    { const char *ns = getenv("JO_NO_SCHED");
      if (!(ns && *ns)) wal_checkpoint_thread_start(); }
    /* Per-source item totals for the source pages and /api/status, computed
     * off the request path (core/source_aggs.h). Every serving process needs
     * them, scheduler or not. */
    source_aggs_start();
    /* Alert delivery worker (P0.2). Started after the scheduler so a matched
     * event can be delivered as soon as ingest produces it; stopped BEFORE
     * db_close() so the worker is never holding a statement on a closed
     * handle. Set JO_NO_ALERT_DELIVER=1 to run a collector-only node. */
    alert_deliver_start(&db);
    /* Evidence reaper (roadmap 17). Keeps the content-addressed blob store
     * under its byte budget; it unlinks blobs only, never evidence rows —
     * deleting a row would break the hash chain and be indistinguishable
     * from tampering. JO_NO_EVIDENCE_GC disables it. */
    evidence_gc_start(&db);
    /* The intel FTS re-index a content-only FTS_SCHEMA_VERSION bump calls
     * for (core/fts_schema.h): db_open() only noted it; it runs here, on its
     * own connection, in batches, while the old index keeps answering.
     * JO_FTS_REBUILD=0 defers it; /api/status ftsIndex shows its progress. */
    fts_reindex_start(&db);
    int rc = httpd_serve(&db, port);
    /* Order matters. Drain the collector pool FIRST: its workers are the ones
     * inside libcurl/OpenSSL, and the pods below are quick to stop. */
    scheduler_stop_background(3000);
    fts_reindex_stop();          /* after its current row; progress is kept */
    evidence_gc_stop();
    alert_eval_sweep_stop();
    alert_deliver_stop();
    db_close(&db);

    /* _exit, not return.
     *
     * The scheduler's workers are detached and unjoinable, so after the drain
     * above there may still be one parked in a multi-second network call.
     * Returning from main runs atexit, and OPENSSL_cleanup then frees the
     * CRYPTO lock objects out from under that worker. ThreadSanitizer caught
     * exactly this: four heap-use-after-frees in CRYPTO_THREAD_read_lock with
     * the freeing thread (main, via OPENSSL_cleanup) and the reading thread
     * (a scheduler worker inside curl_easy_perform) both named, terminating in
     * a SEGV in CRYPTO_THREAD_write_lock. A clean shutdown exited by signal.
     *
     * There is nothing to reclaim by hand here — the process is ending and the
     * kernel takes the rest — so skipping the teardown is strictly safer than
     * racing it. stdio is flushed explicitly since _exit does not. Any
     * interrupted SQLite transaction rolls back on next open; that guarantee
     * comes from the WAL, not from orderly shutdown. */
    fflush(NULL);
    _exit(rc);
  }

  char msg[256] = {0};
  int ok = db_integrity_ok(&db, msg, sizeof msg);
  int objs = db_object_count(&db);
  printf("[selftest] integrity_check: %s\n", ok ? "ok" : msg);
  printf("[selftest] schema objects : %d\n", objs);

  http_client *http = http_client_new();
  llm_client llm;
  llm_init(&llm, http);
  int llm_up = llm_healthy(&llm);
  printf("[selftest] llama-server   : %s (%s)\n",
         llm_up ? "up" : "down (search/enrich degrade gracefully)",
         llm.base_url);

  http_client_free(http);
  db_close(&db);
  int pass = ok && objs > 80;
  printf("[selftest] %s\n", pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}
