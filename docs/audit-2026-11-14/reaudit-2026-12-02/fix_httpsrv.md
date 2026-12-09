# fix_httpsrv: Mongoose replaced by an own HTTP/1.1 layer

Date: 2026-12-06. Branch: claude/peaceful-ritchie-i7e0hj (worktree).

## Why

`native/third_party/mongoose.{c,h}` (Mongoose 7.21) is GPLv2-or-commercial and
conflicted with the project's proprietary licence. The owner decided to replace
it with permissively licensed or original code and to remove it from the tree.

## What replaced it

* `native/core/httpsrv.{c,h}` (prefix `hs_`): an ORIGINAL single-threaded,
  non-blocking, `poll()`-driven HTTP/1.1 server layer, written from RFC 9110/9112
  and POSIX. No Mongoose code was copied or paraphrased; no `mg_`/`MG_` names remain.
* `native/third_party/picohttpparser.{c,h}` (MIT, h2o/picohttpparser, fetched from
  `master` on 2026-12-06, licence header kept) parses the request head only.
  Chunked request bodies, framing, keep-alive, timers, the outbound buffer and the
  wakeup queue are in httpsrv.c.

Licence status: SQLite public domain; cJSON, picohttpparser, sqlite-vec MIT /
Apache-2.0; httpsrv original. `LICENSE`, `native/third_party/README.md`, `README.md`,
`docs/BUILD.md`, `docs/pipeline.md`, `docs/backend-structure-and-pipeline-report.md`,
the CI comment and `tools/audit-harness/build_asan.sh` were updated. Dated audit and
plan documents under `docs/` keep the word Mongoose because they record the past.

## What the layer does

* Request parsing: GET/POST/any method, query/URI split, up to 63 headers, head limit
  64 KiB (431), malformed request (400), Content-Length bodies, `Transfer-Encoding:
  chunked` request bodies (own decoder; extensions and trailers accepted and ignored),
  `Expect: 100-continue`, HTTP/1.0 and `Connection: close`/`keep-alive`, HEAD (headers
  only). Ambiguous framing (CL+TE, conflicting CL, bad CL, TE other than chunked) is
  refused (400/501) rather than guessed at.
* One request at a time per connection (`is_resp`); pipelined requests are parsed
  only after the previous response completes, so responses cannot interleave.
* Body ceiling `JO_MAX_BODY_BYTES` (2.5 MiB, unchanged number) enforced by the layer:
  declared or accumulated size over it raises `HS_EV_OVERSIZE`; `httpd.c` answers with
  the same JSON 413 body and CORS headers as before (`limit_bytes`, `received_bytes`),
  the rest of the upload is read and discarded, then the connection closes.
* Replies: `hs_reply` (status, headers, Content-Length, printf body), `hs_send`,
  `hs_printf`, `hs_write_chunk` (chunk framing; a 0-length chunk ends the response),
  per-connection outbound buffer (front-consuming, no per-bite memmove), POLLOUT
  back-pressure, draining close (flush, half-close, swallow pending input, close).
* Cross-thread wake: `hs_wakeup(mgr, conn_id, payload, len)` copies the payload into a
  mutex-protected queue and pokes a self-pipe; the loop delivers `HS_EV_WAKEUP` to the
  connection with that id. A wake for an id that no longer exists is dropped. `httpd.c`
  keeps its wake_enter/wake_leave shutdown door and its parked-ticket tables.
* Timers (new; Mongoose had none): silence mid-request `JO_HTTP_READ_TIMEOUT_SEC`
  (15 s), whole request head `JO_HTTP_HEADER_TIMEOUT_SEC` (30 s): both answer 408 and
  close; idle keep-alive connection or an outbound buffer a client never reads
  `JO_HTTP_IDLE_TIMEOUT_SEC` (120 s): closed; `JO_HTTP_MAX_CONNS` (1024). A response
  owed to a worker (`is_resp`) is never timed out.
* Utilities: `hs_get_var` (same return codes the call sites relied on: -3 value does
  not fit, -4 absent), `hs_get_header` (case-insensitive), `hs_url_decode/encode`,
  `hs_base64_encode`, `hs_millis` (via `lib/joclock.h`), `hs_peer_str` (IPv4-mapped
  IPv6 printed as IPv4; feeds `req_client_ip()` / `JO_TRUSTED_PROXIES` unchanged).
* Test/fuzz seam: `hs_conn_new_detached`, `hs_conn_feed` drive a socketless connection.

## Behaviour changes (all deliberate or incidental, none in a route's contract)

1. NEW: read/header/idle timeouts and a connection cap (above). The server
   never configured a read or idle timeout under Mongoose. Defaults are generous; all four are `JO_HTTP_*` env vars,
   listed in `docs/ENVIRONMENT.md`.
2. Request-head limit is 64 KiB and 63 headers (Mongoose: 30 headers, whole-request 3 MiB).
   Header overflow now answers 431 (it used to reset the connection).
3. The body ceiling is enforced by the layer for chunked bodies too (Mongoose's READ-event
   belt); the number (2.5 MiB) and the 413 JSON body are unchanged.
4. Reason phrases come from one table (`hs_status_str`); unlisted codes get a class
   phrase ("Client Error"...) instead of "OK".
5. `Connection: close` is added to replies on a connection that will close.
6. TLS: there is none, before or after. The one `mg_tls` mention was a comment in
   `httpd_serve()` saying the server has no TLS (`JO_BIND` + a TLS-terminating proxy is the
   deployment). `c->is_tls` is gone; `ac_secure()` is passed 0 and still honours
   `X-Forwarded-Proto` from a trusted proxy. Nothing to port, nothing dropped.
7. Wakeup payloads are no longer limited to one datagram; httpd.c's parked-ticket path
   for big bodies is kept (its comments were reworded) because it also carries
   eviction/ticket discipline.
8. `core/jo_codec_mg.c` / `jo_qs_get_mg` renamed `jo_codec_hs.c` / `jo_qs_get_hs`.

## Files

Added: `native/core/httpsrv.{c,h}`, `native/third_party/picohttpparser.{c,h}`,
`native/tests/unit/test_httpsrv.c`, `native/tests/fuzz/fuzz_httpsrv.c`,
`native/tests/fuzz/corpus/httpsrv/*`, this file.
Removed: `native/third_party/mongoose.{c,h}`.
Renamed: `core/jo_codec_mg.c` -> `core/jo_codec_hs.c`.
Ported (mg_* -> hs_*): `core/httpd.c` and 26 other core files/headers, 5 unit tests.
Build: `native/Makefile` (picohttpparser rule, mongoose rule removed, fuzz target +
fuzz-smoke list), `tests/fuzz/make_seeds.py`.

## Gates (run from native/, JO_DB=/tmp/hs-scratch.db)

```
=== hptest rc=0 :: all passed
=== pagewalktest rc=0 :: paging core: one declared-total list, one pager table, one next-link list
=== htmlparsetest rc=0 :: all passed
=== rsstest rc=0 :: all passed
=== authtest rc=0 :: all passed
=== selftest rc=0 :: [selftest] PASS
=== lint-sources rc=0 :: lint_clock: 0 findings (one clock header: lib/joclock.h)
=== source-floor rc=0 :: source floor ok: 111603 >= 111603
=== registry-floor rc=0 :: registry ok: 111603 >= 111603, 0 duplicates, 0 dropped, 0 never-runs, 0 kind-mismatches
=== audit-sources rc=0 :: strict set (collectors/pivot/table/hp*_*.c, collectors/feed/generated/hp1[0-9]_*.c): 429 files, 0 finding(s)
=== collectors-def-check rc=0 :: collectors-def-check: every registered collector has a def line
=== env-doc-check rc=0 :: docs/ENVIRONMENT.md is current (477 variables)
=== tools-selftest rc=0 :: audit_url_limits fixtures: all pass
=== test-coverage-list rc=0 :: modules: 155  tested: 155  untested: 0  allow-listed: 0
DONE
```

`make -j` ends with 0 warnings (`warning:` grep over a rebuild of httpd.c and httpsrv.c is empty).
`tools/ci_concurrency_gate.sh ./bin/japanosint 1.0`:
`gate: worst health latency 0.004727s (limit 1.0s)` / `gate: ok`.

Unit test, standalone builds of `tests/unit/test_httpsrv.c`:
gcc -O1 `all passed`; clang `-fsanitize=address,undefined` `all passed`; clang `-fsanitize=thread`
`all passed` (no TSan report). Fuzz: `bin/fuzz/fuzz_httpsrv` 60 s, 1,496,441 runs, no finding.
Full `make unit` (all 162 test files, `/tmp/unit.log`): the first run failed ONE test,
`test_image_vec` (`bbox=139%2c...` expected lower-case percent-hex; `hs_url_encode` emitted upper
case). Fixed to lower-case (the callers' existing contract) and the whole suite re-run:
0 `FAILED` lines, no `make` error, last line `self-test passed (0 failing)`. (The sandbox reported one
out-of-memory kill of some process during that run; no test failed.)

## Real-server exercise

Server started with a scratch DB on port 4091, `SUPABASE_JWT_SECRET` set and an HS256 token
minted the way `tools/ci_concurrency_gate.sh` does, `JO_CORS_ORIGINS=https://app.example.com`,
and short timeouts (`JO_HTTP_READ_TIMEOUT_SEC=2`, `JO_HTTP_HEADER_TIMEOUT_SEC=4`,
`JO_HTTP_IDLE_TIMEOUT_SEC=5`) so the slow-loris case finishes quickly.

Script (`/tmp/hs_e2e.sh`):

```bash
#!/bin/bash
# Real-server exercise for the httpsrv port. Output goes to stdout.
cd /home/user/JapanOSINT/.claude/worktrees/agent-af04ae5d5ac139fad/native
BIN=./bin/japanosint
PORT=${PORT:-4091}
W=$(mktemp -d)
SECRET=e2e-httpsrv-secret
python3 - "$W" "$SECRET" <<'PY'
import base64, hashlib, hmac, json, sys, time
w, sec = sys.argv[1], sys.argv[2].encode()
b64 = lambda b: base64.urlsafe_b64encode(b).rstrip(b"=")
h = b64(json.dumps({"alg": "HS256", "typ": "JWT"}, separators=(',', ':')).encode())
now = int(time.time())
p = b64(json.dumps({"sub": "e2e-user", "aud": "authenticated", "role": "authenticated",
                    "iss": "https://e2e.local/auth/v1", "iat": now, "exp": now + 3600},
                   separators=(',', ':')).encode())
open(w + "/token", "wb").write(h + b"." + p + b"." + b64(hmac.new(sec, h + b"." + p, hashlib.sha256).digest()))
PY
T=$(cat "$W/token")
JO_DB="$W/e2e.db" SUPABASE_JWT_SECRET="$SECRET" JO_JWT_ISS=https://e2e.local/auth/v1 \
JO_BIND=127.0.0.1 PORT=$PORT JO_SCHED_WORKERS=1 JO_SCHED_STAGGER_SEC=100000 \
JO_CORS_ORIGINS="https://app.example.com" JO_HTTP_READ_TIMEOUT_SEC=2 JO_HTTP_HEADER_TIMEOUT_SEC=4 \
JO_HTTP_IDLE_TIMEOUT_SEC=5 \
$BIN --serve > "$W/server.log" 2>&1 &
SP=$!
for _ in $(seq 1 90); do curl -sf --max-time 2 "http://127.0.0.1:$PORT/api/health" >/dev/null 2>&1 && break; sleep 1; done
B=http://127.0.0.1:$PORT
echo "### 1. JSON GET (public): GET /api/health"
curl -sS -i --max-time 5 $B/api/health | head -12
echo; echo "### 2. JSON GET (authenticated): GET /api/me"
curl -sS -i --max-time 10 -H "Authorization: Bearer $T" $B/api/me | head -14
echo; echo "### 3. POST with a body: POST /api/cases"
curl -sS -i --max-time 10 -H "Authorization: Bearer $T" -H 'Content-Type: application/json' -d '{"name":"e2e case"}' $B/api/cases | head -14
echo; echo "### 4. 404"
curl -sS -i --max-time 5 -H "Authorization: Bearer $T" $B/api/definitely/not/a/route | head -8
echo; echo "### 5. auth refused (no token, then a bad token)"
curl -sS -i --max-time 5 $B/api/intel/items | head -8
curl -sS -i --max-time 5 -H "Authorization: Bearer abc.def.ghi" $B/api/intel/items | head -5
echo; echo "### 6. CORS preflight with JO_CORS_ORIGINS set (listed origin, then an unlisted one)"
curl -sS -i --max-time 5 -X OPTIONS -H 'Origin: https://app.example.com' -H 'Access-Control-Request-Method: POST' -H 'Access-Control-Request-Headers: authorization,content-type' $B/api/cases | head -14
curl -sS -i --max-time 5 -X OPTIONS -H 'Origin: https://evil.example.net' -H 'Access-Control-Request-Method: POST' $B/api/cases | head -6
echo "-- a normal reply names the allowed origin:"
curl -sS -i --max-time 5 -H 'Origin: https://app.example.com' $B/api/health | grep -i -E '^(HTTP|access-control)'
echo; echo "### 7. 50 parallel requests (xargs -P 50)"
seq 1 50 | xargs -P 50 -I{} curl -s -o /dev/null -w '%{http_code}\n' --max-time 20 -H "Authorization: Bearer $T" "$B/api/health?i={}" | sort | uniq -c
echo "-- 50 parallel authenticated /api/me:"
seq 1 50 | xargs -P 50 -I{} curl -s -o /dev/null -w '%{http_code}\n' --max-time 30 -H "Authorization: Bearer $T" "$B/api/me?i={}" | sort | uniq -c
echo; echo "### 8. keep-alive: one curl, two URLs, one connection"
curl -sS -v --max-time 10 $B/api/health $B/api/health 2>&1 | grep -E '^\* (Connected|Re-using|Connection #)|^< HTTP'
echo; echo "### 9. slow-loris: a half-sent request must time out (read timeout 2 s here), loop stays answerable"
( exec 3<>/dev/tcp/127.0.0.1/$PORT; printf 'GET /api/health HTTP/1.1\r\nHost: x\r\nX-Slow: ' >&3; S=$(date +%s.%N); timeout 8 cat <&3 | head -8; E=$(date +%s.%N); echo "-- connection ended after $(echo "$E - $S" | bc) s" ) &
LP=$!
sleep 0.5
echo "-- meanwhile, health answers in: $(curl -s -o /dev/null -w '%{time_total}s' --max-time 5 $B/api/health)"
wait $LP
echo; echo "### 10. body over the limit: 4 MB POST -> 413 (not a reset)"
head -c 4000000 /dev/zero | tr '\0' 'a' > "$W/big.bin"
curl -sS -i --max-time 15 -H "Authorization: Bearer $T" -H 'Content-Type: application/json' --data-binary @"$W/big.bin" $B/api/cases | head -9
echo; echo "### 11. chunked request body (curl -H 'Transfer-Encoding: chunked')"
curl -sS -i --max-time 10 -H "Authorization: Bearer $T" -H 'Content-Type: application/json' -H 'Transfer-Encoding: chunked' -d '{"name":"chunked case"}' $B/api/cases | head -6
echo; echo "### 12. SSE: start a search run, stream its progress, disconnect mid-stream"
RUN=$(curl -sS --max-time 15 -H "Authorization: Bearer $T" -H 'Content-Type: application/json' -d '{"query":"tokyo"}' $B/api/search/analyze)
echo "analyze -> $(echo "$RUN" | head -c 300)"
RID=$(echo "$RUN" | python3 -c 'import sys,json; d=json.load(sys.stdin); print(d.get("request_id") or d.get("id") or "")')
SK=$(echo "$RUN" | python3 -c 'import sys,json; d=json.load(sys.stdin); print(d.get("stream_key") or "")')
echo "request_id=$RID"
echo "-- streaming for 3 s then killing the client:"
timeout 3 curl -sS -N -i --max-time 10 "$B/api/search/stream/$RID?key=$SK" 2>&1 | head -14
echo "-- (curl was killed by timeout mid-stream; server still healthy:)"
curl -s --max-time 5 $B/api/health | head -c 120; echo
kill -TERM $SP 2>/dev/null
wait $SP 2>/dev/null
echo "-- server exit status after SIGTERM: $?"
echo "-- server log tail:"; tail -15 "$W/server.log"
rm -rf "$W"
```

Output:

```
### 1. JSON GET (public): GET /api/health
HTTP/1.1 200 OK
Content-Type: application/json
Vary: Origin
Content-Length: 54

{"status":"ok","timestamp":"2026-12-06T14:31:55.528Z"}
### 2. JSON GET (authenticated): GET /api/me
HTTP/1.1 200 OK
Content-Type: application/json
Vary: Origin
Content-Length: 406

{"user":{"id":"c53609e3-317c-4284-b461-9a3609998a7a","email":"e2e-user@unknown.local","display_name":null},"tenant":{"id":"71fc6209-204a-47b2-a742-221306b3c05c","slug":"e2e-user","name":"e2e-user@unknown.local's workspace","plan":"free","ro ...[166 more bytes]
### 3. POST with a body: POST /api/cases
HTTP/1.1 201 Created
Content-Type: application/json
Vary: Origin
Content-Length: 533

{"data":{"id":"bca55f41-63f5-4f26-934a-5ce0bdc03922","name":"e2e case","summary":null,"status":"open","priority":0,"created_by":"c53609e3-317c-4284-b461-9a3609998a7a","created_at":"2026-12-06 14:31:55","updated_at":"2026-12-06 14:31:55","cl ...[293 more bytes]
### 4. 404
HTTP/1.1 404 Not Found
Content-Type: application/json
Vary: Origin
Content-Length: 21

{"error":"not_found"}
### 5. auth refused (no token, then a bad token)
HTTP/1.1 401 Unauthorized
Content-Type: application/json
Vary: Origin
Content-Length: 32

{"error":"Missing bearer token"}HTTP/1.1 401 Unauthorized
Content-Type: application/json
Vary: Origin
Content-Length: 25


### 6. CORS preflight with JO_CORS_ORIGINS set (listed origin, then an unlisted one)
HTTP/1.1 204 No Content
Access-Control-Allow-Origin: https://app.example.com
Vary: Origin
Access-Control-Allow-Methods: GET, POST, PUT, PATCH, DELETE, OPTIONS
Access-Control-Allow-Headers: Authorization, Content-Type, X-Tenant-Id, X-JO-Refresh
Access-Control-Max-Age: 600
Content-Length: 0

HTTP/1.1 403 Forbidden
Content-Type: application/json
Vary: Origin
Content-Length: 35

{"error":"cors_origin_not_allowed"}-- a normal reply names the allowed origin:
HTTP/1.1 200 OK
Access-Control-Allow-Origin: https://app.example.com
Access-Control-Expose-Headers: Content-Disposition, X-JO-Evidence-SHA256, X-JO-Still-SHA256, Retry-After

### 7. 50 parallel requests (xargs -P 50)
     50 200
-- 50 parallel authenticated /api/me:
     50 200

### 8. keep-alive: one curl, two URLs, one connection
* Connected to 127.0.0.1 (127.0.0.1) port 4091
< HTTP/1.1 200 OK
* Connection #0 to host 127.0.0.1 left intact
* Re-using existing connection with host 127.0.0.1
< HTTP/1.1 200 OK
* Connection #0 to host 127.0.0.1 left intact

### 9. slow-loris: a half-sent request must time out (read timeout 2 s here), loop stays answerable
-- meanwhile, health answers in: 0.000502s
HTTP/1.1 408 Request Timeout
Content-Type: application/json
Content-Length: 27
Connection: close

{"error":"request_timeout"}-- connection ended after 2.013713284 s

### 10. body over the limit: 4 MB POST -> 413 (not a reset)
HTTP/1.1 413 Content Too Large
Content-Type: application/json
Vary: Origin
Content-Length: 76

{"error":"payload_too_large","limit_bytes":2621440,"received_bytes":4000000}
### 11. chunked request body (curl -H 'Transfer-Encoding: chunked')
HTTP/1.1 201 Created
Content-Type: application/json
Vary: Origin
Content-Length: 537

{"data":{"id":"c8fa3d79-74fc-42d4-a939-75cb1ebd0cc7","name":"chunked case","summary":null,"status":"open","priority":0,"created_by":"c53609e3-317c-4284-b461-9a3609998a7a","created_at":"2026-12-06 14:31:58","updated_at":"2026-12-06 14:31:58" ...[297 more bytes]
### 12. SSE: start a search run, stream its progress, disconnect mid-stream
analyze -> {"request_id":"1ff7dfadaadc1328fd05bc2798d7d248","stream_key":"ae8ec364882183093b0f24bc5c83e971","status":"processing","query":"tokyo"}
request_id=1ff7dfadaadc1328fd05bc2798d7d248
-- streaming for 3 s then killing the client:
HTTP/1.1 200 OK
Content-Type: text/event-stream
Cache-Control: no-cache, no-transform
Connection: keep-alive
X-Accel-Buffering: no
Vary: Origin

event: progress
data: {"request_id":"1ff7dfadaadc1328fd05bc2798d7d248","query":"tokyo","phase":"gpt_analyzing","progress_percent":15,"gpt_thinking":"","total_results":0,"preliminary_findings":"","created_at":1796567518,"updated_at":1796567518,"entities":[] ...[756 more bytes]

event: progress
data: {"request_id":"1ff7dfadaadc1328fd05bc2798d7d248","query":"tokyo","phase":"completed","progress_percent":100,"gpt_thinking":"","total_results":1,"preliminary_findings":"","created_at":1796567518,"updated_at":1796567518,"entities":[],"s ...[3796 more bytes]

event: close
-- (curl was killed by timeout mid-stream; server still healthy:)
{"status":"ok","timestamp":"2026-12-06T14:31:58.633Z"}
-- server exit status after SIGTERM: 0
-- server log tail:
[llm] http://localhost:8080/v1/chat/completions: unreachable — 0 ms queued + 1 ms HTTP over 2 attempt(s)
[pipeline] 1ff7dfadaadc1328fd05bc2798d7d248 DEGRADED at analysis: llm_unreachable (no LLM reachable at http://localhost:8080 (LLM_BASE_URL) — llama-server is not running or is not listening there (0 ms queued, 1 ms HTTP))
[pipeline] 1ff7dfadaadc1328fd05bc2798d7d248 DEGRADED at services_assigned: no_entities_extracted (no entities came out of the analysis stage, so no pivot could be dispatched; falling back to JP_CORPUS_LOOKUP over the stored corpus, routed t ...[112 more bytes]
[osint] JP_CORPUS_LOOKUP(tokyo) success=0 emit=0 notices=0 sources=0 hosts=0
[http] http://localhost:8080/v1/chat/completions: Failed to connect to localhost port 8080 after 1 ms: Couldn't connect to server (Couldn't connect to server)
[http] http://localhost:8080/v1/chat/completions: Failed to connect to localhost port 8080 after 0 ms: Couldn't connect to server (Couldn't connect to server)
[llm] http://localhost:8080/v1/chat/completions: unreachable — 0 ms queued + 2 ms HTTP over 2 attempt(s)
[pipeline] 1ff7dfadaadc1328fd05bc2798d7d248 DEGRADED at synthesis: llm_unreachable (no LLM reachable at http://localhost:8080 (LLM_BASE_URL) — llama-server is not running or is not listening there (0 ms queued, 2 ms HTTP))
[pipeline] 1ff7dfadaadc1328fd05bc2798d7d248 done: 1 svc, 0 ok, 1 round(s) DEGRADED (see stage_errors)
[httpd] signal 15 received; shutting down
[hp:JO42_WP_CORP_5269_DOCUMENT] emitted 1 of 100 available across 1 page(s) (TRUNCATED)
[sched] JO42_WP_CORP_5269_DOCUMENT run rc=0 records=1 3603ms stored=2 notices=1 bytes=108652 requests=1
[evidence] reaper stopped
[alert-sweep] entity-mention sweep stopped
[alert-deliver] worker stopped
finished
```

Notes on the run: the SSE section started a real search run; with no LLM or network the run
finished within a few milliseconds, so the stream delivered `progress`, `progress`, `close` and
ended server-side before the 3 s client kill. Client disconnect DURING a stream is therefore
verified by `tests/unit/test_httpsrv.c` (an endless SSE stream, the client closes mid-stream,
the loop sees `HS_EV_CLOSE` and stops writing), not by this curl run.

Not verified: a macOS build (the code avoids Linux-only calls: `MSG_NOSIGNAL`/`SO_NOSIGPIPE` are
guarded, no epoll, no memmem; clang `-Wall -Wextra -Wpedantic` is clean); TLS (none exists).
