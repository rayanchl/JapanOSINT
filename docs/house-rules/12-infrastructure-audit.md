<!-- Moved verbatim from CLAUDE.md on 2026-12-06; CLAUDE.md keeps the rule's opening statement and links here. -->

## Infrastructure audit (W1a–W2a, merged 2026-10-12)

The `claude/audit-fixes-and-embeddings` work, integrated into main with its two
failing tests repaired. What it guarantees, and the knobs it adds:

* **Auth off the loop.** The JWKS is refreshed on its own thread, never fetched
  inside a request; break-glass tokens verify and every use is audited.
* **The audit log is a hash chain** (`audit_events`); verification reports
  unchained rows. Collector runs started through the API are gated by role and
  a per-user budget.
* **Outbound politeness / SSRF** (`core/hostgate.c`): per-host capacity and
  `Retry-After`; the camera proxy refuses LAN, metadata and link-local
  targets, always — there is no LAN opt-in (`JO_CAMERA_ALLOW_LAN` was removed
  2026-10-20; tests use `hostgate_camera_test_allow_lan()`).
  **ffmpeg's own sockets are boxed too** (2026-10-22, `core/netjail.{c,h}`):
  every network run of ffmpeg/ffprobe goes through a per-child forward proxy
  (http/https/hls) or a pinned relay (rtsp/rtsps) that resolves each name once,
  judges every answer under the camera policy and connects to what it judged —
  so a live playlist's later segments and a re-resolved name are judged, not
  just the first URL. On Linux the child also runs in its own network
  namespace (a user namespace when not root) whose only listener is that
  proxy, so an RTSP redirect or a `tcp://` segment has no route at all. Where
  namespaces are unavailable it degrades to proxy-only, and
  `GET /api/admin/ffmpeg/capabilities` → `network_sandbox` says which.
  rtmp/tcp/udp network inputs have no boxed path and are refused.
  `test_netjail.c` decodes a real HLS frame through the box when ffmpeg is
  installed (CI installs it), as root and as an unprivileged user.
  **Every outbound fetch refuses private addresses BY DEFAULT** (2026-11-12,
  the owner's decision "block by default"): loopback, RFC1918, CGNAT,
  unique-local, link-local and metadata, on the URL, every redirect and the
  resolved address. `JO_HTTP_BLOCK_PRIVATE=0` restores the old floor (metadata
  and link-local only). The operator's own service endpoints — the LLM,
  embedding and vision servers, the IdP's JWKS — are exempt by an explicit
  per-call flag, `http_request_service()`, never by a host list (a list built
  from those URLs would also admit a collector URL naming the same
  `127.0.0.1:8080`). A unit test talking to a 127.0.0.1 stub sets
  `JO_HTTP_BLOCK_PRIVATE=0` before its first request; `test_llm_queue` does not,
  on purpose, so it proves the exemption end to end. **The operator's egress
  proxy is not a target either** (2026-11-14): behind a forward proxy the peer
  libcurl connects to is the PROXY, and this tree's own cloud container runs
  one on `127.0.0.1` — the first strict build refused every fetch the engine
  made, in under a second, while `JO_HTTP_BLOCK_PRIVATE=0` stored 429 records
  for the same run. A peer that is exactly an endpoint named in the proxy
  variables libcurl reads (`https_proxy`, `http_proxy`, `all_proxy`) is
  allowed, matched on address AND port, so another port on the same loopback
  address is still refused (`test_http_egress_proxy.c`). **A security default
  must be measured through the real egress before it ships**: every unit test
  passed, because no unit test runs behind a proxy.
* **Workspace keys are used for that workspace's pivots** (2026-11-12, the
  owner's decision): a pivot dispatched for a workspace
  (`osint_dispatch_tenant()`) resolves the hp row's `key_env` from that
  workspace's saved key (`keysapi_tenant_secret()`) before the environment, and
  a scrub sink redacts the key from every record the run emits or stores —
  `core/intel.c` only redacts environment values. Scheduled runs keep the
  environment. **The records such a run fetches are that workspace's**
  (2026-11-14, the owner's decision): stored under its tenant and a
  workspace-qualified uid (`<source>|ws:<tenant>|<key>`), because the upsert
  never rewrites `tenant_id` — under the plain uid a record the shared corpus
  already held would stay shared. A run with no workspace key stores in the
  shared corpus as before. `test_tenant_pivot_key.c` pins it end to end.
  **Hand-written collectors see workspace keys too** (2026-11-16): a
  collector names its credential only when it reads it, so the dispatcher
  installs a thread-local resolver for the run (`jo_env_resolver_set`,
  `lib/joenv.c`) and decides privacy and scrubbing LAZILY — from the first emit
  after a workspace key was handed out, the rows are the workspace's (tenant +
  `ws:` uid) and every value handed out is redacted. **So a collector reads a
  credential through `jo_getenv()` or `jo_env()`, never `getenv()`** — 177
  such reads across 123 collector files and `lib/threatintel.c` were moved
  when this landed, because a direct `getenv` is a workspace key that silently
  never arrives. Only a known-credential name resolves
  (`keysapi_tenant_secret` checks the list on READ, not only on save), so a
  stray `tenant_secrets` row named `JO_HTTP_BLOCK_PRIVATE` cannot reach a
  collector's configuration; both halves are pinned, and each fails the test
  when removed.
* **The platform audit chain is readable**: `GET /api/audit[/verify]?scope=platform`
  reads the rows written under the reserved `platform` tenant (break-glass,
  cadence/threshold edits, collector runs, raw evidence reads), for a platform
  operator only (`opgate_check`, the `/api/admin/thresholds` gate) and 403
  otherwise; an unknown scope is a 400, never the workspace's chain
  (`tenantapi_audit_chain()`, `test_audit_chain.c`).
* **LLM queue**: bounded lanes (`JO_LLM_QUEUE_MAX`, default 64 waiting; a job
  waits at most `JO_LLM_QUEUE_WAIT_FACTOR` × its timeout, default 4), no retry
  after a timeout, queue time reported apart from model time;
  `JO_EMBED_QUERY_URL` (default `JO_EMBED_URL`) serves query-time embeds on
  their own slot, and both servers' `/v1/models` must agree. Triage and
  translation inputs are FENCED as untrusted text; a run's synthesis row is
  neither translated nor mined for entities. An LLM outage is NOT charged to
  the items it was asked about (only an answer the model gave is).
* **Scheduler**: `JO_SCHED_WORKERS` defaults to **40** (ceiling 128; was 8 and
  32, the owner's decision of 2026-11-16) — the fleet needs ~38 busy workers to
  hold the 6 h policy (~529,000 runs a day at a 6.2 s mean run), and the old
  ceiling SILENTLY clamped a request for 40 to 32 (`busy=32/32`); every
  scheduler knob now says on stderr when its value is clamped. Measured
  against one database, 240 s each, boot ramp off: 8 workers 250 runs (median
  run 1.8 s), 32 483 (3.8 s), 40 479 (5.2 s); no `EMIT-FAILED` and no
  "database is locked" at any of them, so SQLite is not the limit. **In this
  container throughput plateaus at ~2 runs/s between 32 and 40** — extra
  workers only lengthened each run, which is this container's egress, not the
  database — so whether 40 delivers the ~6 runs/s the 6 h lap needs is a
  property of the deployment's network and is unmeasured from here. Read the
  heartbeat's `deferred=N` on the real host before raising it further. **Re-measured
  2026-12-01 above the default** (fresh database, 240 s each, ramp off,
  110,959 sources): 40 workers 423 runs (1.76/s, median run 2.7 s), 64 536
  (2.23/s, 3.1 s), 96 619 (2.58/s, 4.4 s). Throughput rises well under
  linearly, **and write batches are now refused with "database is locked": 7
  at 40 workers, 30 at 64, 67 at 96** — each a batch of up to 64 records not
  stored, disclosed as `EMIT-FAILED` on the run line. The November reading saw
  none at 40, so this is a second reading that disagrees, not a settled fact.
  The default stays 40: more workers buy little here and cost stored records.
  The 6 h policy's ~5 runs/s was not reached at any setting from this
  container. A boot ramp (`JO_SCHED_RAMP_SEC`, 900 s) instead of a stampede,
  a maintenance lane (`JO_SCHED_MAINT_WORKERS`, 2) that collectors and pods
  never share, real cancellation; `log-retention` prunes fetch_log, anomalies,
  repairs and alert deliveries/events in `JO_RETAIN_BATCH` (5,000) batches.
* **Alerts**: shared-corpus rows meet every tenant's rules, and alert_events is
  UNIQUE(rule_id, item_uid) — one event per (rule, item), even under racing
  double-fires.
* **Breach**: an audited reveal that carries a reason (iOS sends it), paged
  search off the loop, a keyed lookup hash, and a corpus root of
  `$JO_BREACH_DIR`, else `$JO_REPO_ROOT/data/breach`, else the repo the binary
  was built from — never a path written into the source.
* **Detail hops** (hpengine): one admission point, `hp_detail_admit()`, spends a
  per-run budget of a count (default 1,000, was 25) and a clock
  (`JO_HP_DETAIL_SEC`); every record it did not reach carries
  `_detail_pending`, and the run files a `detail-truncation` notice with the
  counts. Every mode deepens, not only JSON.

**The client address behind a reverse proxy is `JO_TRUSTED_PROXIES`**
(2026-11-24, `core/clientip.{c,h}`): every per-IP limit and audit row used the
socket's peer, which behind nginx is the proxy for every request — one shared
break-glass and isochrone bucket. `X-Forwarded-For` is believed ONLY from a
peer in that list (addresses or CIDR blocks), read from the RIGHT so an
address the client wrote itself is never taken; unset, the peer is the client
as before. `httpd.c`'s `req_client_ip()` is the one reader — **a new per-IP
limit calls it, never `mg_print_ip` on `c->rem`**. `test_clientip.c`.

**`test_source_category` has a TSan job of its own** (2026-11-24): it grew
from 765 s to 2,076 s under the sanitiser as the registry went from 58,055 to
105,208, half of a 73-minute job, and runs near the 90-minute ceiling had been
cancelled. `tests/unit/run.sh` takes `JO_UNIT_SKIP=<regex>` beside
`JO_UNIT_ONLY` for the split.

The concurrency gate (`tools/ci_concurrency_gate.sh`) keeps three `/api/status`
LOOPS running for `LOAD_SEC` (12 s) rather than three single requests: a build
now takes ~0.25 s, which left the old gate passing or failing on timing. CI
runs it with a 0.5 s health limit.
