/* tests/unit/test_result_judge.c — core/result_judge.c, the three outcomes.
 *
 * WHAT IS BEING PROTECTED. Each case below is a record shape read off a real
 * recorded pivot answer (tools/audit-harness/pivot_sweep.py recordings of
 * 2026-12-04 and 2026-12-06), and each asserts the class the dispatcher now
 * gives it. Before 2026-12-07 every one of the not-data shapes was a success
 * at confidence 70, because the only test was "a record was emitted":
 *
 *   - BREACH_INDEX_* answered {"found":false,"count":0,"breaches":[]}  → empty
 *   - CALLOOK_FCC_CALLSIGN answered {"status":"INVALID"}                → not_obtained
 *   - a record that is the entity and a link to a search page           → not_obtained
 *   - an hpengine record whose fields are all engine bookkeeping        → not_obtained
 *
 * and the ones that must STAY data, because demoting a real answer is the
 * worse error: a title that names something, a URL-looking title with a name
 * after it (CONSOB's printed links), a nested `status` that is a field of the
 * thing found, a payload that is not JSON, a row the judge cannot see into.
 *
 * Pure: no database, no network. */
#include "../../core/result_judge.c"
#include "../../lib/hpengine.h"

#include <assert.h>

static rj_outcome J(const char *title, const char *props, const char *entity,
                    const char **why) {
  intel_item it = {0};
  it.title = title;
  it.properties_json = props;
  it.record_type = "record";
  return rj_judge_record(&it, entity, why);
}

static void expect(const char *label, const char *title, const char *props,
                   const char *entity, rj_outcome want, const char *want_why) {
  const char *why = NULL;
  rj_outcome got = J(title, props, entity, &why);
  if (got != want || (want_why && (!why || strcmp(why, want_why)))) {
    fprintf(stderr, "FAIL %s: got %s/%s, want %s/%s\n", label,
            rj_outcome_name(got), why ? why : "-", rj_outcome_name(want),
            want_why ? want_why : "-");
    assert(0);
  }
  printf("  %-44s %s%s%s: ok\n", label, rj_outcome_name(got), why ? "/" : "",
         why ? why : "");
}

int main(void) {
  /* not data */
  expect("found:false (BREACH_INDEX_*)", "breach exposure: phone — not found",
         "{\"breaches\":[],\"count\":0,\"found\":false,\"type\":\"phone\"}",
         "8.8.8.8", RJ_EMPTY, "says_not_found");
  expect("status INVALID (callook)", "W1AW",
         "{\"status\":\"INVALID\",\"query\":\"W1AW\"}", "W1AW",
         RJ_NOT_OBTAINED, "says_failed");
  expect("message: no results", "Toyota",
         "{\"message\":\"No results found\",\"query\":\"Toyota\"}", "Toyota",
         RJ_EMPTY, "says_not_found");
  expect("entity + search link only", "Toyota",
         "{\"query\":\"Toyota\",\"url\":\"https://example.org/search?q=Toyota\"}",
         "Toyota", RJ_NOT_OBTAINED, "link_only");
  expect("URL title, link payload", "https://example.org/s?q=Toyota",
         "{\"link\":\"https://example.org/s?q=Toyota\"}", "Toyota",
         RJ_NOT_OBTAINED, "link_only");
  expect("engine bookkeeping + echo only", "Some Service",
         "{\"service\":\"Some Service\",\"source_id\":\"x-y\",\"query\":\"acme\","
         "\"endpoint\":\"https://api.example.org/acme\",\"real_fetch\":true}",
         "acme", RJ_NOT_OBTAINED, "echo_only");
  expect("record_type + entity title, echo only", "record acme",
         "{\"query\":\"acme\",\"q\":\"acme\"}", "acme", RJ_NOT_OBTAINED, "echo_only");
  expect("declared empty (jo_outcome)", "Anything",
         "{\"jo_outcome\":\"empty\",\"name\":\"x\"}", "acme", RJ_EMPTY, "declared");
  expect("declared not_obtained (jo_outcome)", "Anything",
         "{\"jo_outcome\":\"not_obtained\",\"name\":\"x\"}", "acme",
         RJ_NOT_OBTAINED, "declared");

  /* Read off the live run of 2026-12-07 (docs/pivot-judge-live-2026-12-07.md):
   * a collector's failure envelope, and an HTML row's search-page chrome. */
  expect("success:false + error (GSI_HISTORICAL)", "GSI Historical Maps/Aerial",
         "{\"service\":\"GSI Historical Maps/Aerial\",\"query\":\"Toyota\","
         "\"endpoint\":\"https://mapps.gsi.go.jp/maplibSearch.do\",\"error\":\"fetch_failed\","
         "\"detail\":\"no HTTP 200 body (transport error, non-200, or empty response)\","
         "\"success\":false}", "Toyota", RJ_NOT_OBTAINED, "says_failed");
  expect("success:false, no error string: not this shape", "x",
         "{\"success\":false,\"name\":\"Acme\"}", "Toyota", RJ_DATA, NULL);
  expect("search tab (IN_IBBI_INSOLVENCY)", "Everything",
         "{\"title\":\"Everything\",\"url\":\"https://ibbi.gov.in/search/index/everything?keyword=Toyota\","
         "\"id\":\"https://ibbi.gov.in/search/index/everything?keyword=Toyota\","
         "\"service\":\"India IBBI\",\"source_id\":\"IN_IBBI_INSOLVENCY\",\"query\":\"Toyota\"}",
         "Toyota", RJ_NOT_OBTAINED, "search_link");
  expect("login link with a nested query (NZ_GETS_TENDERS)", "Supplier log in",
         "{\"title\":\"Supplier log in\",\"url\":\"https://www.gets.govt.nz/TendererLogin.auth?"
         "referURL=ExternalIndex.htm?keyword=Toyota\"}", "Toyota", RJ_NOT_OBTAINED, "search_link");
  expect("encoded entity in the query", "English",
         "{\"title\":\"English\",\"url\":\"https://x.example/en/search?q=Toyota%20Motor\"}",
         "Toyota Motor", RJ_NOT_OBTAINED, "search_link");
  expect("a hit that names the entity is not chrome", "Toyota Central Europe - Slovakia s. r. o.",
         "{\"title\":\"Toyota Central Europe - Slovakia s. r. o.\","
         "\"url\":\"https://www.orsr.sk/vypis.asp?ID=34125&q=Toyota\"}", "Toyota", RJ_DATA, NULL);
  expect("a link whose query does not carry the entity", "AS4637",
         "{\"title\":\"AS4637\",\"url\":\"https://bgp.potaroo.net/cgi-bin/as-report?as=AS4637&v=4\"}",
         "AS2497", RJ_DATA, NULL);
  expect("a search link with another field is not only a link", "Orders",
         "{\"title\":\"Orders\",\"url\":\"https://x.example/s?keyword=Toyota\",\"count\":12}",
         "Toyota", RJ_DATA, NULL);

  /* hpengine's outcome_when (2026-12-07). The two answers the recorded sweeps
   * show the structural judge reading as data — it is right to be timid about
   * `count` and `error` as field names, so the ROW declares instead. The
   * undeclared form is pinned as data on purpose: if the judge ever learns
   * these shapes itself, this says the declarations can go. */
  expect("IHR count:0, undeclared", "routing-record 0",
         "{\"count\":0}", "320193", RJ_DATA, NULL);
  expect("IHR count:0, outcome_when count=0:empty", "routing-record 0",
         "{\"count\":0,\"jo_outcome\":\"empty\"}", "320193", RJ_EMPTY, "declared");
  expect("GST error:true, outcome_when error=true:not_obtained", "in-gst-registration 1001",
         "{\"error\":true,\"code\":1001,\"message\":\"paramter missing\","
         "\"jo_outcome\":\"not_obtained\"}", "Toyota", RJ_NOT_OBTAINED, "declared");
  {
    /* every registered hpengine row's outcome_when parses: a malformed one
     * would stamp nothing, silently */
    const source_def **all = registry_all();
    int n = registry_count(), declared = 0, bad = 0;
    for (int i = 0; i < n; i++) {
      const hp_source *h = all[i] ? hp_spec_get(all[i]->id) : NULL;
      if (!h || !h->outcome_when) continue;
      declared++;
      char why[200];
      if (!hp_outcome_when_check(h->outcome_when, why, sizeof why)) {
        fprintf(stderr, "FAIL %s: outcome_when \"%s\": %s\n", h->id, h->outcome_when, why);
        bad++;
      }
    }
    assert(!bad);
    assert(declared >= 2 && "IHR_HEGEMONY_PREFIXES and IN_GST_TAXPAYER declare one");
    char why[200];
    assert(hp_outcome_when_check("a=b:empty,c.d=0:not_obtained", why, sizeof why));
    assert(hp_outcome_when_check("x=a:b:data", why, sizeof why));     /* value "a:b" */
    assert(!hp_outcome_when_check("count=0:nothing", why, sizeof why) && strstr(why, "nothing"));
    assert(!hp_outcome_when_check("count:empty", why, sizeof why));
    assert(!hp_outcome_when_check("=0:empty", why, sizeof why));
    printf("  outcome_when: %d registered row(s) declare one, all well-formed: ok\n", declared);
  }

  /* data — and must stay data */
  expect("a title that names something", "Forsberg Committee",
         "{\"query\":\"13117\",\"cpfId\":13117}", "13117", RJ_DATA, NULL);
  expect("CONSOB: URL title with a name after it",
         "https://www.consob.it/web/consob/ricerca?p=...COM_TOYOTA TSUSHO METALS LTD",
         "{\"url\":\"https://www.consob.it/x\"}", "Toyota", RJ_DATA, NULL);
  expect("nested status is a field of the hit", "",
         "{\"query\":\"acme\",\"company\":{\"status\":\"unknown\",\"name\":\"ACME KK\"}}",
         "acme", RJ_DATA, NULL);
  expect("upstream's own type/status/description kept", "",
         "{\"query\":\"acme\",\"type\":\"permit\",\"description\":\"Kiln, class B\"}",
         "acme", RJ_DATA, NULL);
  expect("a non-zero number is a finding", "acme",
         "{\"query\":\"acme\",\"employees\":120}", "acme", RJ_DATA, NULL);
  expect("payload that is not JSON (text)", "", "Annual report of ACME KK",
         "acme", RJ_DATA, NULL);
  expect("payload cut mid-JSON (a recording)", "acme",
         "{\"query\":\"acme\",\"filings\":[{\"form\":\"10-K\",\"da", "acme",
         RJ_DATA, NULL);
  expect("a row with no content (counted, not read)", NULL, NULL, "acme",
         RJ_DATA, NULL);
  expect("'None of the…' is an answer, not a miss", "",
         "{\"status\":\"None of the directors resigned\"}", "acme", RJ_DATA, NULL);

  /* the run's verdict */
  rj_tally t = {0};
  const char *why = NULL;
  assert(rj_verdict(&t, 0, 0, NULL, &why) == RJ_EMPTY && !strcmp(why, "no_records"));
  assert(rj_verdict(&t, -1, 0, NULL, &why) == RJ_NOT_OBTAINED && !strcmp(why, "service_error"));
  assert(rj_verdict(&t, 0, 0, "needs_credential", &why) == RJ_NOT_OBTAINED &&
         !strcmp(why, "not_configured"));
  assert(rj_verdict(&t, 0, 0, "fetch_failed", &why) == RJ_NOT_OBTAINED &&
         !strcmp(why, "refused"));
  assert(rj_verdict(&t, 0, 0, "no_data", &why) == RJ_EMPTY &&
         !strcmp(why, "declared_empty"));
  /* one real record among link-only ones: data — any finding is a finding */
  intel_item a = { .title = "acme", .record_type = "record",
                   .properties_json = "{\"url\":\"https://x.example/a\"}" };
  intel_item b = { .title = "ACME KK annual filing", .record_type = "record" };
  rj_tally_add(&t, &a, "acme");
  assert(rj_verdict(&t, 0, 1, NULL, &why) == RJ_NOT_OBTAINED && !strcmp(why, "link_only"));
  rj_tally_add(&t, &b, "acme");
  assert(rj_verdict(&t, 0, 2, NULL, &why) == RJ_DATA && why == NULL);
  /* "not found" beside a link: the upstream answered, and said nothing */
  rj_tally u = {0};
  intel_item nf = { .title = "acme", .record_type = "record",
                    .properties_json = "{\"found\":false}" };
  rj_tally_add(&u, &a, "acme");
  rj_tally_add(&u, &nf, "acme");
  assert(rj_verdict(&u, 0, 2, NULL, &why) == RJ_EMPTY && !strcmp(why, "says_not_found"));
  printf("  run verdicts (no records / rc<0 / notices / mixed tallies): ok\n");

  printf("test_result_judge: ok\n");
  return 0;
}
