# Deploying behind a reverse proxy (required)

Owner's decision 2026-12-12: the native server is never exposed directly. A
reverse proxy in front of it is REQUIRED for any deployment that is reached
from anything other than the machine it runs on. The application keeps only
basic protections of its own; everything below is the proxy's job.

## Why the proxy is not optional

The server (`native/bin/japanosint --serve`, `core/httpd.c` on `core/httpsrv.c`):

- has **no TLS** at all. Every authenticated request carries a bearer token and
  `X-Tenant-Id`, and `GET /api/tenant-keys/:name` returns a plaintext upstream
  API key. Without TLS all of that is on the wire.
- binds **loopback by default** (`JO_BIND=127.0.0.1`, `PORT=4000`). Keep it
  that way and let the proxy connect over loopback (or a private interface).
- does **not serve the web client**. `client/dist` (from `npm run build` in
  `client/`) is static files the proxy serves.
- sets `X-Content-Type-Options: nosniff` on its replies, and CORS from an
  explicit allow-list (`JO_CORS_ORIGINS`), but **no CSP, HSTS or framing
  headers**: the proxy adds them.
- has these limits of its own (all environment variables, `docs/ENVIRONMENT.md`):

  | Limit | Variable | Default |
  |---|---|---|
  | request body ceiling | (compiled) `JO_MAX_BODY_BYTES` | 2.5 MiB |
  | gap between two reads mid-request | `JO_HTTP_READ_TIMEOUT_SEC` | 15 s |
  | whole request head | `JO_HTTP_HEADER_TIMEOUT_SEC` | 30 s |
  | whole request body, from the end of the head | `JO_HTTP_BODY_TIMEOUT_SEC` | 120 s |
  | idle keep-alive | `JO_HTTP_IDLE_TIMEOUT_SEC` | 120 s |
  | open connections, all clients together | `JO_HTTP_MAX_CONNS` | 1024 |

  There is **no per-client connection cap** and up to 2.5 MiB is buffered
  before authentication is checked: 1,024 slow clients can hold about 2.5 GB.
  The proxy must cap connections and request rate per client address and
  buffer request bodies itself, so the server only ever sees complete requests.

## What the proxy must do

1. **Terminate TLS** (HTTP to HTTPS redirect; HSTS once the certificate works).
2. **Pass the client address** in `X-Forwarded-For`, and name the proxy in
   `JO_TRUSTED_PROXIES` (for example `JO_TRUSTED_PROXIES=127.0.0.1`). Only then
   does the server believe the header (`core/clientip.c`); without it every
   client is the proxy, and per-client rate limits become one global limit.
   Set `X-Forwarded-Proto` too.
3. **Limit request size and time**: body at most 3 MiB (the server refuses over
   2.5 MiB anyway), header buffers small, client header and body timeouts well
   under the server's own (10 to 30 s).
4. **Limit connections and request rate per client address.** The server
   itself caps open connections per non-loopback address (64) and closes a
   connection that never sends a byte after the header timeout, but it exempts
   loopback, which is the proxy: the per-client limit is the proxy's job.
5. **Buffer request bodies** (nginx does by default; Caddy does not, see below).
6. **Do not buffer Server-Sent Events.** Several routes stream
   `text/event-stream` (search progress and others). Proxy read timeout for
   `/api/` must outlast a long search: 1 hour is safe.
7. **Serve `client/dist`** with an SPA fallback to `index.html`, long cache on
   `/assets/` (hashed names), no cache on `index.html`.
8. **Add security headers**: CSP, `X-Frame-Options: DENY` (or CSP
   `frame-ancestors 'none'`), `Referrer-Policy`, `Permissions-Policy`,
   `X-Content-Type-Options: nosniff`, HSTS.
9. **Keep capability URLs out of the access log.** `EventSource` cannot send
   an `Authorization` header, so the search stream carries its credentials in
   the URL: the request id in the path is the capability
   (`/api/search/stream/<uuid>`) and an optional `?key=` scopes it. A default
   access log (`$request`, `$request_uri`, Caddy's `request.uri`) writes both
   to disk, where anyone who can read the log can replay the stream. Turn the
   access log off for that location (nginx `access_log off;`, below), or log a
   format without the URI and arguments; in Caddy, skip it with `log_skip`.
   The server's own HTTP log lines never print query strings.

## Content-Security-Policy

The map client loads tiles and styles from several third-party hosts and runs
MapLibre workers from `blob:`. Start from this policy and tighten it to the
layers you actually enable; check the browser console for violations after
each change.

```
default-src 'self';
script-src 'self';
worker-src 'self' blob:;
style-src 'self' 'unsafe-inline' https://fonts.googleapis.com;
img-src 'self' data: blob: https:;
font-src 'self' data: https://fonts.gstatic.com;
connect-src 'self' https://<your-project>.supabase.co wss://<your-project>.supabase.co https:;
media-src 'self' blob: https:;
frame-src https://www.youtube-nocookie.com https://www.youtube.com https://windy.com https://*.windy.com https://river.go.jp https://*.river.go.jp https://livecam.asia https://www.livecam.asia https://ipcamlive.com https://www.ipcamlive.com https://rtsp.me;
frame-ancestors 'none';
base-uri 'self';
form-action 'self';
object-src 'none'
```

`img-src https:` and `connect-src https:` are broad because base maps and
overlays come from many public tile servers (GSI, OSM, CARTO and others).
Replace them with the exact hosts once the layer set is fixed. The two Google
Fonts hosts serve the stylesheet `client/index.html` links. `frame-src` lists
the players the client embeds itself (YouTube, Windy, river.go.jp,
livecam.asia) and the player hosts of the curated camera list (ipcamlive.com,
rtsp.me). A camera whose record names another host as its player is
blocked until that host is added here.

## nginx

The security headers, in a file of their own because three places include them:

```nginx
# /etc/nginx/snippets/japanosint-headers.conf
add_header Strict-Transport-Security "max-age=31536000; includeSubDomains" always;
add_header X-Frame-Options "DENY" always;
add_header X-Content-Type-Options "nosniff" always;
add_header Referrer-Policy "strict-origin-when-cross-origin" always;
add_header Permissions-Policy "camera=(), microphone=(), geolocation=(self)" always;
add_header Content-Security-Policy "default-src 'self'; script-src 'self'; worker-src 'self' blob:; style-src 'self' 'unsafe-inline' https://fonts.googleapis.com; img-src 'self' data: blob: https:; font-src 'self' data: https://fonts.gstatic.com; connect-src 'self' https:; media-src 'self' blob: https:; frame-src https://www.youtube-nocookie.com https://www.youtube.com https://windy.com https://*.windy.com https://river.go.jp https://*.river.go.jp https://livecam.asia https://www.livecam.asia https://ipcamlive.com https://www.ipcamlive.com https://rtsp.me; frame-ancestors 'none'; base-uri 'self'; form-action 'self'; object-src 'none'" always;
```

```nginx
# /etc/nginx/conf.d/japanosint.conf
limit_conn_zone $binary_remote_addr zone=jo_conn:10m;
limit_req_zone  $binary_remote_addr zone=jo_req:10m rate=20r/s;

upstream japanosint { server 127.0.0.1:4000; keepalive 32; }

server {
  listen 80;
  server_name osint.example.org;
  return 301 https://$host$request_uri;
}

server {
  listen 443 ssl;
  http2 on;
  server_name osint.example.org;

  ssl_certificate     /etc/letsencrypt/live/osint.example.org/fullchain.pem;
  ssl_certificate_key /etc/letsencrypt/live/osint.example.org/privkey.pem;
  ssl_protocols TLSv1.2 TLSv1.3;

  # size and time limits (the server's own are looser on purpose)
  client_max_body_size        3m;
  client_body_timeout         20s;
  client_header_timeout       10s;
  large_client_header_buffers 4 16k;
  keepalive_timeout           65s;
  send_timeout                60s;
  limit_conn jo_conn 32;
  limit_req  zone=jo_req burst=100 nodelay;

  include /etc/nginx/snippets/japanosint-headers.conf;

  # the built web client
  root /opt/japanosint/client/dist;
  # A location with any add_header of its own inherits none from the server
  # block, so both include the security headers again.
  location /assets/ {
    include /etc/nginx/snippets/japanosint-headers.conf;
    expires 1y;
    add_header Cache-Control "public, immutable";
  }
  location / {
    include /etc/nginx/snippets/japanosint-headers.conf;
    try_files $uri /index.html;
    add_header Cache-Control "no-cache";
  }

  # the API (SSE included)
  location /api/ {
    proxy_pass http://japanosint;
    proxy_http_version 1.1;
    proxy_set_header Connection "";
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $remote_addr;   # replace, never append a client's own
    proxy_set_header X-Forwarded-Proto $scheme;
    proxy_request_buffering on;        # whole body before the server sees it
    proxy_buffering off;               # SSE streams flow as written
    proxy_read_timeout 3600s;
    proxy_send_timeout 60s;
  }

  # the search stream: its URL is a capability (id in the path, ?key= in the
  # query), so it is not written to the access log (item 9)
  location /api/search/stream/ {
    access_log off;
    proxy_pass http://japanosint;
    proxy_http_version 1.1;
    proxy_set_header Connection "";
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $remote_addr;
    proxy_set_header X-Forwarded-Proto $scheme;
    proxy_buffering off;
    proxy_read_timeout 3600s;
  }
}
```

If you keep a global access log for `/api/`, define a format that leaves the
query out, for example
`log_format jo '$remote_addr [$time_local] "$request_method $uri" $status $body_bytes_sent';`
(`$uri` has no arguments; `$request` and `$request_uri` do).

and in `/etc/japanosint.env`: `JO_BIND=127.0.0.1`, `JO_TRUSTED_PROXIES=127.0.0.1`,
`JO_CORS_ORIGINS=https://osint.example.org`.

## Caddy

```caddyfile
osint.example.org {
  encode zstd gzip

  header {
    Strict-Transport-Security "max-age=31536000; includeSubDomains"
    X-Frame-Options "DENY"
    X-Content-Type-Options "nosniff"
    Referrer-Policy "strict-origin-when-cross-origin"
    Permissions-Policy "camera=(), microphone=(), geolocation=(self)"
    Content-Security-Policy "default-src 'self'; script-src 'self'; worker-src 'self' blob:; style-src 'self' 'unsafe-inline' https://fonts.googleapis.com; img-src 'self' data: blob: https:; font-src 'self' data: https://fonts.gstatic.com; connect-src 'self' https:; media-src 'self' blob: https:; frame-src https://www.youtube-nocookie.com https://www.youtube.com https://windy.com https://*.windy.com https://river.go.jp https://*.river.go.jp https://livecam.asia https://www.livecam.asia https://ipcamlive.com https://www.ipcamlive.com https://rtsp.me; frame-ancestors 'none'; base-uri 'self'; form-action 'self'; object-src 'none'"
  }

  request_body {
    max_size 3MB
  }

  # the search stream's URL is a capability: not in the access log (item 9)
  log_skip /api/search/stream/*

  handle /api/* {
    reverse_proxy 127.0.0.1:4000 {
      header_up X-Forwarded-For {remote_host}
      flush_interval -1                # SSE streams flow as written
      transport http {
        read_timeout  1h
        write_timeout 60s
      }
    }
  }

  handle {
    root * /opt/japanosint/client/dist
    try_files {path} /index.html
    file_server
  }

  servers {
    timeouts {
      read_header 10s
      read_body   20s
      idle        65s
    }
  }
}
```

Caddy has no built-in per-address connection or rate limit; add the
`caddy-ratelimit` module, or put the limit in a firewall
(`nftables` `ct count over 32` per source address) in front of it. Caddy also
streams request bodies to the upstream instead of buffering them: the
server's own read and body deadlines then do the work, so keep them.

## Things the proxy cannot fix

- **Audit-chain tail.** The audit log's hash chain (`core/audit.c`), keyed with
  `JO_AUDIT_HMAC_KEY`, detects an edited or deleted row in the middle, but not
  the newest rows deleted: that needs the verifier's last "tip"
  (`GET /api/audit/verify`) kept somewhere the database's writer cannot reach,
  for example shipped to a log host on a schedule.
- **Secrets at rest** live in `/etc/japanosint.env` (mode 0600, owned by root,
  read by systemd) and nowhere in the tree.
- **Outbound traffic.** The proxy controls who reaches the server, not what the
  server fetches; outbound policy is `core/hostgate.c` and, for ffmpeg,
  `core/netjail.c`.
