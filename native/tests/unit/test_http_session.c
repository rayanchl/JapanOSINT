/* tests/unit/test_http_session.c — session clients and the host-cookie table
 * (core/httpclient.c, 2026-12-21).
 *
 * WHAT IS BEING PROTECTED, against a local stub (python3 http.server):
 *   1. a SESSION client (http_client_new_session) sends back the cookie an
 *      earlier response set — on a later request, and after a redirect hop
 *      that set it;
 *   2. an ordinary client keeps no cookie between requests, and two session
 *      clients never see each other's cookies;
 *   3. a session client never answers from a response memo (its answers
 *      depend on cookies the memo key does not see), while an ordinary
 *      client with the same memo still does;
 *   4. core/host_cookies.def: a listed host's cookie goes on every request to
 *      it, session or not, and does NOT follow a redirect to another host.
 *      The shipped table may be empty, so this test adds its own row through
 *      JO_TEST_HOST_COOKIES before including httpclient.c.
 *
 * Includes httpclient.c directly (for the test table), so run.sh links every
 * object EXCEPT obj/core/httpclient.o and obj/main.o. */
#define JO_TEST_HOST_COOKIES HOST_COOKIE("127.0.0.1", "consent", "refuse")
#include "../../core/httpclient.c"
#include "free_port.h"

#include <assert.h>
#include <signal.h>
#include <sys/wait.h>

static const char *STUB_PY =
  "import os\n"
  "from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer\n"
  "P=int(os.environ['P']);N=[0]\n"
  "class H(BaseHTTPRequestHandler):\n"
  " def do_GET(self):\n"
  "  p=self.path;c=self.headers.get('Cookie') or '-'\n"
  "  if p=='/up': b=b'up'\n"
  "  elif p=='/n': N[0]+=1;b=str(N[0]).encode()\n"
  "  elif p=='/set':\n"
  "   b=b'set';self.send_response(200);self.send_header('Set-Cookie','SID=abc; Path=/')\n"
  "   self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b);return\n"
  "  elif p=='/redir':\n"
  "   self.send_response(302);self.send_header('Set-Cookie','R=1; Path=/')\n"
  "   self.send_header('Location','/echo');self.send_header('Content-Length','0');self.end_headers();return\n"
  "  elif p=='/tolocal':\n"
  "   self.send_response(302);self.send_header('Location','http://localhost:%d/echo'%P)\n"
  "   self.send_header('Content-Length','0');self.end_headers();return\n"
  "  else: b=c.encode()\n"
  "  self.send_response(200);self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)\n"
  " def log_message(self,*a):pass\n"
  "ThreadingHTTPServer(('127.0.0.1',P),H).serve_forever()\n";

static pid_t g_stub;
static char g_path[64];
static int g_port;

static long get(http_client *hc, const char *host, const char *path, char *body, size_t cap) {
  char url[200];
  snprintf(url, sizeof url, "http://%s:%d%s", host, g_port, path);
  http_response hr = {0};
  int rc = http_request(hc, "GET", url, NULL, NULL, 0, 3000, 0, &hr);
  long st = rc == 0 ? hr.status : -1;
  if (body && cap) snprintf(body, cap, "%s", hr.body ? hr.body : "");
  http_response_free(&hr);
  return st;
}

static void stub_stop(void) {
  if (g_stub > 0) { kill(g_stub, SIGKILL); waitpid(g_stub, NULL, 0); g_stub = 0; }
  unlink(g_path);
}
static void on_abort(int sig) { (void)sig; stub_stop(); signal(SIGABRT, SIG_DFL); abort(); }

static int stub_start(void) {
  snprintf(g_path, sizeof g_path, "/tmp/jo_session_stub_%d.py", (int)getpid());
  FILE *f = fopen(g_path, "w");
  if (!f) return -1;
  fputs(STUB_PY, f);
  fclose(f);
  fflush(stdout);
  g_stub = fork();
  if (g_stub < 0) return -1;
  if (g_stub == 0) {
    char ps[16];
    snprintf(ps, sizeof ps, "%d", g_port);
    setenv("P", ps, 1);
    if (!freopen("/dev/null", "w", stderr)) { /* harmless */ }
    execlp("python3", "python3", g_path, (char *)NULL);
    _exit(127);
  }
  http_client *hc = http_client_new();
  for (int i = 0; i < 100; i++) {
    if (get(hc, "127.0.0.1", "/up", NULL, 0) == 200) { http_client_free(hc); return 0; }
    usleep(100 * 1000);
  }
  http_client_free(hc);
  return -1;
}

int main(void) {
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);    /* the stub is on loopback */
  http_client_global_init();
  g_port = jo_free_port();
  assert(g_port > 0);
  if (stub_start() != 0) {
    stub_stop();
    printf("test_http_session: FAIL: the python3 stub did not start\n");
    return 1;
  }
  signal(SIGABRT, on_abort);
  char b[256];

  /* 1. a session client carries the cookie from request 1 to request 2 */
  http_client *s1 = http_client_new_session();
  assert(s1 && http_client_is_session(s1));
  assert(get(s1, "127.0.0.1", "/set", b, sizeof b) == 200);
  assert(get(s1, "127.0.0.1", "/echo", b, sizeof b) == 200);
  assert(strstr(b, "SID=abc"));
  printf("  session: the cookie request 1 set rides request 2: ok\n");

  /* ... and a cookie set on a redirect hop, there and afterwards */
  http_client *s2 = http_client_new_session();
  assert(get(s2, "127.0.0.1", "/redir", b, sizeof b) == 200);
  assert(strstr(b, "R=1") && !strstr(b, "SID=abc"));
  assert(get(s2, "127.0.0.1", "/echo", b, sizeof b) == 200 && strstr(b, "R=1"));
  printf("  session: a cookie set on a redirect hop is kept; another session's is not seen: ok\n");

  /* 2. an ordinary client keeps nothing */
  http_client *pc = http_client_new();
  assert(!http_client_is_session(pc));
  assert(get(pc, "127.0.0.1", "/set", b, sizeof b) == 200);
  assert(get(pc, "127.0.0.1", "/echo", b, sizeof b) == 200);
  assert(!strstr(b, "SID="));
  printf("  no session: no cookie kept between requests: ok\n");

  /* 4. the host-cookie table, on every client, host-only */
  assert(strstr(b, "consent=refuse"));
  assert(get(s1, "127.0.0.1", "/echo", b, sizeof b) == 200 &&
         strstr(b, "consent=refuse") && strstr(b, "SID=abc"));
  assert(get(pc, "127.0.0.1", "/tolocal", b, sizeof b) == 200);
  assert(!strstr(b, "consent="));
  assert(host_cookie_next("http://127.0.0.1.evil.example/", 0) < 0);
  assert(host_cookie_next("http://127.0.0.1:8080/x", 0) >= 0);
  printf("  host_cookies: sent to the listed host, beside a session's own, "
         "not across a redirect to another host: ok\n");

  /* 3. the memo is not consulted for a session client */
  http_memo *m = http_memo_new();
  http_client_set_memo(s1, m);
  http_client_set_memo(pc, m);
  char b1[32], b2[32];
  get(s1, "127.0.0.1", "/n", b1, sizeof b1);
  get(s1, "127.0.0.1", "/n", b2, sizeof b2);
  assert(strcmp(b1, b2) != 0 && http_memo_hits(m) == 0);
  get(pc, "127.0.0.1", "/n", b1, sizeof b1);
  get(pc, "127.0.0.1", "/n", b2, sizeof b2);
  assert(!strcmp(b1, b2) && http_memo_hits(m) == 1);
  printf("  memo: never for a session client, still for an ordinary one: ok\n");

  /* absorb: a session run's requests are folded into the caller's client */
  http_client *caller = http_client_new();
  int before = http_client_request_count(caller);
  http_client_absorb(caller, s2);
  assert(http_client_request_count(caller) == before + http_client_request_count(s2));
  assert(http_client_host_count(caller) == 1);

  http_client_set_memo(s1, NULL);
  http_client_set_memo(pc, NULL);
  http_memo_free(m);
  http_client_free(caller);
  http_client_free(pc);
  http_client_free(s2);
  http_client_free(s1);
  /* a jar dies with its client: a new session starts empty */
  http_client *s3 = http_client_new_session();
  assert(get(s3, "127.0.0.1", "/echo", b, sizeof b) == 200 && !strstr(b, "SID="));
  http_client_free(s3);
  printf("  a new session starts with an empty jar: ok\n");

  stub_stop();
  printf("test_http_session: OK\n");
  return 0;
}
