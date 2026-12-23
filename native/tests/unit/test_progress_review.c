/* tests/unit/test_progress_review.c — what the search snapshot says a service
 * is doing, and the opt-in entity review between rounds (core/progress.h).
 *
 *   1. a services[] row carries the engine's clock: null before it ran,
 *      started_at_ms + a growing elapsed_ms while running, finished_at_ms and a
 *      fixed elapsed_ms after; `querying` lists exactly the sources between a
 *      begin and an end, and only on the bound (run, service) row;
 *   2. with nothing bound, begin/end do nothing (a scheduled run has no row);
 *   3. review: off by default; when waiting the snapshot carries the proposed
 *      entities; another workspace gets 404, a bad action 400, a decision
 *      narrows the kept list (skip / entities), a second answer 409; a run
 *      nobody answers times out to TIMEOUT (= proceed as without review).
 * No network, no database. */
#include "../../core/progress.c"

#include <assert.h>
#include <unistd.h>

static cJSON *snap(const char *id) {
  int done = 0;
  char *s = progress_snapshot_by_id(id, &done);
  assert(s);
  cJSON *j = cJSON_Parse(s);
  free(s);
  assert(j);
  return j;
}

static cJSON *svc_row(cJSON *j, const char *name) {
  cJSON *e;
  cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "services"))
    if (!strcmp(cJSON_GetObjectItem(e, "name")->valuestring, name)) return e;
  return NULL;
}

typedef struct { osint_request *r; int action; char *keep; int timeout; } waiter;
static void *wait_thread(void *vp) {
  waiter *w = vp;
  w->action = progress_review_wait(w->r, 2,
    "[{\"value\":\"a@example.org\",\"type\":\"email\",\"discovered_by\":\"X\",\"services\":[\"S1\"]},"
    "{\"value\":\"example.org\",\"type\":\"domain\",\"discovered_by\":\"X\",\"services\":[\"S2\",\"S3\"]}]",
    w->timeout, &w->keep);
  return NULL;
}

static void wait_until_paused(const char *id) {
  for (int i = 0; i < 500; i++) {
    cJSON *j = snap(id);
    int on = cJSON_IsTrue(cJSON_GetObjectItem(j, "awaiting_user_action"));
    cJSON_Delete(j);
    if (on) return;
    usleep(10000);
  }
  assert(!"the run never paused");
}

int main(void) {
  osint_request *r = progress_create_owned("req-1", "q", 3, "tenant-a", "key");
  assert(r);
  const char *names[] = { "SVC_A" };
  progress_assign_services(r, names, 1);

  /* 1. the clock */
  cJSON *j = snap("req-1");
  cJSON *row = svc_row(j, "SVC_A");
  assert(cJSON_IsNull(cJSON_GetObjectItem(row, "started_at_ms")));
  assert(cJSON_IsNull(cJSON_GetObjectItem(row, "elapsed_ms")));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(row, "querying")) == 0);
  assert(cJSON_IsNumber(cJSON_GetObjectItem(j, "snapshot_at_ms")));
  assert(cJSON_IsFalse(cJSON_GetObjectItem(j, "review_enabled")));
  assert(!cJSON_GetObjectItem(j, "review"));
  cJSON_Delete(j);

  /* 2. unbound begin/end are no-ops */
  progress_source_begin("SRC_X");
  progress_source_end("SRC_X");

  progress_service_status(r, "SVC_A", "running", "querying x", -1, "x");
  progress_scope_bind(r, "SVC_A");
  progress_source_begin("MEMBER_1");
  /* a family's worker adopts the binding on its own thread */
  void *cap = progress_scope_capture();
  assert(cap);
  progress_scope_bind(NULL, NULL);
  progress_source_begin("NOT_REPORTED");     /* unbound now: ignored */
  progress_scope_adopt(cap);
  progress_source_begin("MEMBER_2");
  progress_scope_release(cap);
  usleep(20000);
  j = snap("req-1");
  row = svc_row(j, "SVC_A");
  assert(cJSON_IsNumber(cJSON_GetObjectItem(row, "started_at_ms")));
  assert(cJSON_IsNull(cJSON_GetObjectItem(row, "finished_at_ms")));
  assert(cJSON_GetObjectItem(row, "elapsed_ms")->valuedouble >= 15);
  cJSON *q = cJSON_GetObjectItem(row, "querying");
  assert(cJSON_GetArraySize(q) == 2);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(q, 0), "source_id")->valuestring, "MEMBER_1"));
  cJSON_Delete(j);
  progress_source_end("MEMBER_1");
  j = snap("req-1");
  row = svc_row(j, "SVC_A");
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(row, "querying")) == 1);
  assert(cJSON_GetObjectItem(row, "sources_finished")->valueint == 1);
  cJSON_Delete(j);
  progress_service_status(r, "SVC_A", "completed", "done", 3, "x");
  progress_scope_bind(NULL, NULL);
  j = snap("req-1");
  row = svc_row(j, "SVC_A");
  assert(cJSON_IsNumber(cJSON_GetObjectItem(row, "finished_at_ms")));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(row, "querying")) == 0);
  double el = cJSON_GetObjectItem(row, "elapsed_ms")->valuedouble;
  cJSON_Delete(j);
  usleep(20000);
  j = snap("req-1");                         /* a finished row's figure is fixed */
  assert(cJSON_GetObjectItem(svc_row(j, "SVC_A"), "elapsed_ms")->valuedouble == el);
  cJSON_Delete(j);

  /* 2b. sources, live: planned members wait, run, then carry the outcome
   * they gave; host rows say only what the transport saw; nothing bound,
   * nothing reported; past the cap, counted. */
  {
    const char *more[] = { "SVC_B" };
    progress_assign_services(r, more, 1);
    progress_http_begin("https://unbound.example/");   /* unbound: ignored */
    progress_service_status(r, "SVC_B", "running", "querying y", -1, "y");
    progress_scope_bind(r, "SVC_B");
    const char *plan[] = { "M_A", "M_B", "M_C", "M_D" };
    progress_sources_plan(plan, 4);
    cJSON *jj = snap("req-1");
    cJSON *live = cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live");
    assert(cJSON_GetArraySize(live) == 4);
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 0), "state")->valuestring, "waiting"));
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 0), "kind")->valuestring, "source"));
    assert(cJSON_IsNull(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 0), "records")));
    cJSON_Delete(jj);

    progress_source_begin("M_A");
    progress_http_begin("https://repo-a.example/api?q=secret");
    jj = snap("req-1");
    live = cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live");
    assert(cJSON_GetArraySize(live) == 4);          /* no separate host row */
    cJSON *a = cJSON_GetArrayItem(live, 0);
    assert(!strcmp(cJSON_GetObjectItem(a, "state")->valuestring, "running"));
    assert(!strcmp(cJSON_GetObjectItem(a, "host")->valuestring, "repo-a.example"));
    cJSON_Delete(jj);
    progress_http_end("https://repo-a.example/api?q=secret", 200, 0);
    progress_source_end("M_A");
    progress_source_outcome("M_A", "data", 7, NULL);
    progress_source_begin("M_B");
    progress_source_end("M_B");
    progress_source_outcome("M_B", "gated", 0, NULL);
    progress_source_outcome("M_C", "made_up", 0, NULL);   /* not a state: ignored */
    /* a direct host call (no member running on this thread) */
    progress_http_begin("https://www.reddit.com/user/x");
    jj = snap("req-1");
    live = cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live");
    assert(cJSON_GetArraySize(live) == 5);
    cJSON *h = cJSON_GetArrayItem(live, 4);
    assert(!strcmp(cJSON_GetObjectItem(h, "kind")->valuestring, "host"));
    assert(!strcmp(cJSON_GetObjectItem(h, "name")->valuestring, "www.reddit.com"));
    assert(!strcmp(cJSON_GetObjectItem(h, "state")->valuestring, "running"));
    a = cJSON_GetArrayItem(live, 0);
    assert(!strcmp(cJSON_GetObjectItem(a, "state")->valuestring, "data"));
    assert(cJSON_GetObjectItem(a, "records")->valueint == 7);
    assert(cJSON_GetObjectItem(a, "requests")->valueint == 1);
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 1), "state")->valuestring, "gated"));
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 2), "state")->valuestring, "waiting"));
    cJSON_Delete(jj);
    progress_http_end("https://www.reddit.com/user/x", 404, 0);
    progress_http_begin("https://www.reddit.com/user/x");
    progress_http_end("https://www.reddit.com/user/x", 404, 0);
    progress_http_begin("https://down.example/");
    progress_http_end("https://down.example/", 0, 1);
    jj = snap("req-1");
    live = cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live");
    h = cJSON_GetArrayItem(live, 4);
    assert(!strcmp(cJSON_GetObjectItem(h, "state")->valuestring, "http_error"));
    assert(cJSON_GetObjectItem(h, "http_status")->valueint == 404);
    assert(cJSON_GetObjectItem(h, "requests")->valueint == 2);
    assert(cJSON_GetObjectItem(h, "failed_requests")->valueint == 2);
    assert(cJSON_IsNull(cJSON_GetObjectItem(h, "records")));   /* never per host */
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 5), "state")->valuestring, "unreachable"));
    assert(cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live_untracked")->valueint == 0);
    cJSON_Delete(jj);

    /* the service ends: a member never asked is not_run, not an outcome */
    progress_service_status(r, "SVC_B", "completed", "done", 7, "y");
    jj = snap("req-1");
    live = cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live");
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 2), "state")->valuestring, "not_run"));
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(live, 0), "state")->valuestring, "data"));
    cJSON_Delete(jj);

    /* past the cap: counted, said in the snapshot */
    progress_service_status(r, "SVC_B", "running", "again", -1, "z");
    jj = snap("req-1");                    /* a new dispatch starts empty */
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(svc_row(jj, "SVC_B"), "sources_live")) == 0);
    cJSON_Delete(jj);
    char hn[64];
    for (int k = 0; k < PROGRESS_SOURCE_ROWS_MAX + 3; k++) {
      snprintf(hn, sizeof hn, "https://h%d.example/", k);
      progress_http_begin(hn);
      progress_http_end(hn, 200, 0);
    }
    jj = snap("req-1");
    cJSON *row2 = svc_row(jj, "SVC_B");
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(row2, "sources_live")) == PROGRESS_SOURCE_ROWS_MAX);
    assert(cJSON_GetObjectItem(row2, "sources_live_untracked")->valueint == 3);
    cJSON_Delete(jj);
    progress_service_status(r, "SVC_B", "completed", "done", 0, "z");
    progress_scope_bind(NULL, NULL);
  }

  /* 3. review */
  progress_set_review(r, 1);
  assert(progress_review_enabled(r));
  char *out = NULL;
  assert(progress_review_submit("req-1", "tenant-a", "{\"action\":\"continue\"}", &out) == 409);
  free(out); out = NULL;

  waiter w = { .r = r, .timeout = 30 };
  pthread_t th;
  assert(pthread_create(&th, NULL, wait_thread, &w) == 0);
  wait_until_paused("req-1");
  j = snap("req-1");
  assert(!strcmp(cJSON_GetObjectItem(j, "phase")->valuestring, "awaiting_review"));
  cJSON *rv = cJSON_GetObjectItem(j, "review");
  assert(rv && cJSON_GetObjectItem(rv, "round")->valueint == 2);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(rv, "entities")) == 2);
  cJSON_Delete(j);

  assert(progress_review_submit("req-1", "tenant-b", "{\"action\":\"continue\"}", &out) == 404);
  assert(progress_review_submit("nope", "tenant-a", "{\"action\":\"continue\"}", &out) == 404);
  assert(progress_review_submit("req-1", "tenant-a", "{\"action\":\"maybe\"}", &out) == 400);
  assert(progress_review_submit("req-1", "tenant-a", "{\"action\":\"continue\",\"skip\":\"x\"}", &out) == 400);
  assert(!out);
  assert(progress_review_submit("req-1", "tenant-a",
    "{\"action\":\"continue\",\"skip\":[{\"value\":\"A@EXAMPLE.ORG\",\"type\":\"email\"}]}",
    &out) == 200);
  assert(out && strstr(out, "\"entities_kept\":1"));
  free(out); out = NULL;
  pthread_join(th, NULL);
  assert(w.action == PROGRESS_REVIEW_CONTINUE);
  assert(w.keep && strstr(w.keep, "example.org") && !strstr(w.keep, "a@example.org"));
  free(w.keep);
  j = snap("req-1");
  assert(cJSON_IsFalse(cJSON_GetObjectItem(j, "awaiting_user_action")));
  assert(!cJSON_GetObjectItem(j, "review"));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(j, "confirmed_entities")) == 1);
  cJSON_Delete(j);
  /* the decision is spent: a second answer is a conflict */
  assert(progress_review_submit("req-1", "tenant-a", "{\"action\":\"cancel\"}", &out) == 409);
  free(out); out = NULL;

  /* finish and cancel keep nothing; `entities` narrows to a subset */
  w = (waiter){ .r = r, .timeout = 30 };
  assert(pthread_create(&th, NULL, wait_thread, &w) == 0);
  wait_until_paused("req-1");
  assert(progress_review_submit("req-1", "tenant-a", "{\"action\":\"cancel\"}", &out) == 200);
  free(out); out = NULL;
  pthread_join(th, NULL);
  assert(w.action == PROGRESS_REVIEW_CANCEL && !w.keep);

  w = (waiter){ .r = r, .timeout = 30 };
  assert(pthread_create(&th, NULL, wait_thread, &w) == 0);
  wait_until_paused("req-1");
  assert(progress_review_submit("req-1", "tenant-a",
    "{\"action\":\"continue\",\"entities\":[{\"value\":\"a@example.org\"}]}", &out) == 200);
  assert(strstr(out, "\"entities_kept\":1"));
  free(out); out = NULL;
  pthread_join(th, NULL);
  assert(w.action == PROGRESS_REVIEW_CONTINUE && strstr(w.keep, "a@example.org"));
  free(w.keep);

  /* nobody answers: TIMEOUT, keep NULL (= every proposed entity) */
  w = (waiter){ .r = r, .timeout = 1 };
  assert(pthread_create(&th, NULL, wait_thread, &w) == 0);
  pthread_join(th, NULL);
  assert(w.action == PROGRESS_REVIEW_TIMEOUT && !w.keep);

  /* "cancelled" is a phase the snapshot can carry */
  progress_finish(r, "cancelled");
  j = snap("req-1");
  assert(!strcmp(cJSON_GetObjectItem(j, "phase")->valuestring, "cancelled"));
  cJSON_Delete(j);

  printf("test_progress_review: OK\n");
  return 0;
}
