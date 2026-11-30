/* collectors/osint/sources/port_scanner.c
 * OSINT service — faithful port of OSINTsaas osint_tools/network_utils.c
 * (PORT_SCANNER handle_port_scanner; ctx->entity = host).
 * On-demand (interval 0). No API keys. Reproduces scan_ports over the exact
 * common ports[]/service-names with a non-blocking connect()+select() probe.
 * The upstream handler loops over entities[]; the pipeline pivots one entity at
 * a time so it runs over ctx->entity (count==1) — the result envelope keeps the
 * upstream {service,total_*,...,results:[...]} shape with a single result.
 *
 * PER-RECORD EMIT: emits ONE intel_item per OPEN port
 * (remote_key="port:<host>:<port>"), body {host,port,service,state:"open"}.
 * Only open ports surface; if none are open, emits nothing, returns 0. */
#include "source.h"
#include "core/hostgate.h"
#include "third_party/cJSON.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "lib/jocore.h"   /* jo_props_absorb */

/* SSRF gate. This collector never touches core/httpclient.c — it opens raw
 * sockets — so hostgate, the protocol pins and the per-hop peer recheck that
 * live inside http_request() do not apply to it by construction. `host` comes
 * from ctx->entity, which on the /api/search pivot path is caller-supplied
 * text and reaches this file because .collector="osint" puts PORT_SCANNER in
 * the LLM's schema enum. Strict strength: no loopback, no RFC1918, no
 * link-local, no metadata range. Checked once per run, before any connect(). */
static int host_allowed(const char *host, const char *sid) {
  int rc = hostgate_host_check(host, 1);
  if (rc == HG_URL_OK) return 1;
  fprintf(stderr, "[%s] refusing %s: %s\n", sid, host, hostgate_url_reason(rc));
  return 0;
}

/* Resolve ONCE and judge the address we will actually connect to (LIB-11).
 * hostgate_host_check() resolves with getaddrinfo, and check_port() then
 * resolved AGAIN with gethostbyname for every port — a name answering a public
 * address to the check and 127.0.0.1 to the connect (DNS rebinding) walked
 * straight past the "strict" gate. Now one getaddrinfo answer is judged
 * address by address with the same strict ruleset, and connect() goes to that
 * judged sockaddr, so there is no second lookup to rebind. gethostbyname was
 * also IPv4-only and not thread-safe. Any blocked address refuses the whole
 * name, as hostgate_host_check does. */
static int resolve_judged(const char *host, struct sockaddr_storage *ss,
                          socklen_t *sl) {
  struct addrinfo hints, *res = NULL, *ai;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return 0;
  int have = 0;
  for (ai = res; ai; ai = ai->ai_next) {
    char ip[INET6_ADDRSTRLEN] = "";
    if (ai->ai_family == AF_INET)
      inet_ntop(AF_INET, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, ip, sizeof ip);
    else if (ai->ai_family == AF_INET6)
      inet_ntop(AF_INET6, &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr, ip, sizeof ip);
    else continue;
    if (hostgate_addr_check(ip, 1) != HG_URL_OK) { freeaddrinfo(res); return 0; }
    if (!have && ai->ai_addrlen <= sizeof *ss) {
      memcpy(ss, ai->ai_addr, ai->ai_addrlen);
      *sl = (socklen_t)ai->ai_addrlen;
      have = 1;
    }
  }
  freeaddrinfo(res);
  return have;
}

/* check_port: non-blocking connect + select to the pre-judged address. */
static int check_port(const struct sockaddr_storage *base, socklen_t salen,
                      int port, int timeout_ms) {
  struct sockaddr_storage addr = *base;
  if (addr.ss_family == AF_INET) ((struct sockaddr_in *)&addr)->sin_port = htons((uint16_t)port);
  else ((struct sockaddr_in6 *)&addr)->sin6_port = htons((uint16_t)port);

  int sock = socket(addr.ss_family, SOCK_STREAM, 0);
  if (sock < 0) return 0;
  int flags = fcntl(sock, F_GETFL, 0);
  fcntl(sock, F_SETFL, flags | O_NONBLOCK);
  int res = connect(sock, (struct sockaddr *)&addr, salen);
  if (res < 0) {
    if (errno == EINPROGRESS) {
      fd_set fds;
      struct timeval tv;
      tv.tv_sec = timeout_ms / 1000;
      tv.tv_usec = (timeout_ms % 1000) * 1000;
      FD_ZERO(&fds);
      FD_SET(sock, &fds);
      res = select(sock + 1, NULL, &fds, NULL, &tv);
      if (res > 0) {
        int so_err;
        socklen_t l = sizeof so_err;
        getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &l);
        if (so_err == 0) { close(sock); return 1; }
      }
    }
  } else {
    close(sock);
    return 1;
  }
  close(sock);
  return 0;
}

/* Emit ONE intel_item for a single open port. Returns 1 if emitted. */
static int emit_open_port(intel_sink *sink, const char *host, int port,
                          const char *service) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "host", host);
  cJSON_AddNumberToObject(data, "port", port);
  cJSON_AddStringToObject(data, "service", service);
  cJSON_AddStringToObject(data, "state", "open");
  char *bj = cJSON_PrintUnformatted(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "PORT_SCANNER");
  cJSON_AddStringToObject(props, "host", host);
  cJSON_AddNumberToObject(props, "port", port);
  cJSON_AddBoolToObject(props, "success", 1);
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);

  char rk[320];
  snprintf(rk, sizeof rk, "port:%s:%d", host, port);
  char title[360];
  snprintf(title, sizeof title, "%s:%d (%s) open", host, port, service);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body = bj;
  it.summary         = service;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"PORT_SCANNER\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

static int run_ports(const source_ctx *ctx, intel_sink *sink) {
  const char *host = ctx->entity;
  if (!host || !*host) return -1;
  if (!host_allowed(host, ctx->source_id ? ctx->source_id : "PORT_SCANNER"))
    return -1;

  static const int common_ports[] = {
    21,22,23,25,53,80,110,143,443,445,
    993,995,1433,1521,3306,3389,5432,5900,
    6379,8080,8443,27017
  };
  static const char *port_names[] = {
    "FTP","SSH","Telnet","SMTP","DNS","HTTP","POP3","IMAP","HTTPS","SMB",
    "IMAPS","POP3S","MSSQL","Oracle","MySQL","RDP","PostgreSQL","VNC",
    "Redis","HTTP-Alt","HTTPS-Alt","MongoDB"
  };
  int np = (int)(sizeof common_ports / sizeof common_ports[0]);

  struct sockaddr_storage target; socklen_t tlen = 0;
  if (!resolve_judged(host, &target, &tlen)) {
    fprintf(stderr, "[%s] refusing %s: no address that clears the strict gate\n",
            ctx->source_id ? ctx->source_id : "PORT_SCANNER", host);
    return -1;
  }
  int emitted = 0;
  for (int i = 0; i < np; i++)
    if (check_port(&target, tlen, common_ports[i], 1000))
      emitted += emit_open_port(sink, host, common_ports[i], port_names[i]);

  (void)emitted;
  return 0;                  /* no open ports → honest empty, not an error */
}

/* collector="_probe", NOT "osint" — deliberately, and this is the whole point.
 *
 * core/osint_dispatch.c builds the LLM's schema enum from collector=="osint"
 * (osint_service_id_array / osint_services_list). Anything in that enum can be
 * SELECTED BY THE MODEL from arbitrary user text arriving at POST /api/search,
 * which needs nothing but a valid JWT. A 22-port connect scan against a host a
 * stranger names is not something a language model should be able to trigger on
 * their behalf, however well the target is gated.
 *
 * osint_dispatch() now refuses it outright (not_a_pivot: only collector
 * "osint" with interval 0 runs on an entity from a request path), so neither
 * the model nor a hand-written POST /api/search can name it. `--dispatch
 * PORT_SCANNER <host>` still works for a local operator, through
 * osint_dispatch_operator().
 *
 * The leading underscore also keeps it out of scheduler fetch_log/anomaly, which
 * is correct: it is on-demand (interval 0) and operator-invoked.
 *
 * This is defence in depth, not a replacement for the gate — host_allowed()
 * above still refuses loopback/RFC1918/link-local/metadata before any connect().
 * SSL_ANALYZER deliberately KEEPS collector="osint": inspecting a public host's
 * certificate is genuine, high-value OSINT, and with hostgate in front of it the
 * residual risk does not justify losing the capability. */
static const source_def port_scanner_def = {
  .id = "PORT_SCANNER", .collector = "_probe", .kind = SOURCE_KIND_PROBE,
  .name = "Port Scanner", .name_ja = "ポートスキャナ",
  .update_interval_sec = 0, .run = run_ports,
  .category = "cyber", .type = "api",
  .url = "internal://osint/port-scanner",
  .description = "Probe common TCP ports on a host via connect scan.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(port_scanner_def)
