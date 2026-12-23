/* soc_bluesky.c — AT Protocol / Bluesky public read APIs.
 *
 * TRAP (from the probe notes): the public AppView is HALF-GATED.
 * app.bsky.feed.searchPosts on public.api.bsky.app now returns 403 (post
 * search is auth-gated), while app.bsky.actor.searchActors,
 * app.bsky.actor.getProfile and app.bsky.feed.getAuthorFeed on the SAME host
 * still answer unauthenticated. Only the working three are implemented here;
 * the 403 endpoint is deliberately NOT wired up.
 *
 *  BLUESKY_ACTOR_SEARCH  (entity pivot: username/handle fragment)
 *      GET https://public.api.bsky.app/xrpc/app.bsky.actor.searchActors?q=&limit=25
 *      then GET app.bsky.actor.getProfile for an exact handle/DID match
 *      emits: did, handle, displayName, description, avatar, createdAt,
 *             indexedAt, labels[] and (from getProfile) followersCount,
 *             followsCount, postsCount
 *  BLUESKY_AUTHOR_FEED   (entity pivot: username/handle or did:plc:)
 *      GET https://public.api.bsky.app/xrpc/app.bsky.feed.getAuthorFeed?actor=
 *      emits: post.uri, post.cid, record.text, record.createdAt, author.did,
 *             author.handle, author.displayName, reply/repost/like counts,
 *             repost reason when the row is a repost
 *  atproto-plc-directory (scheduled, hourly)
 *      GET https://plc.directory/export?count=1000  — JSONL, NOT a JSON array
 *      emits: did, cid, createdAt, operation.type, handle (alsoKnownAs),
 *             PDS service endpoint, nullified
 *
 * All keyless. No upstream coordinates anywhere → has_geo stays 0 (R2).
 * Licence: public.api.bsky.app is Bluesky's deliberately unauthenticated
 * read-only AppView (public profile/post data only, no private or blocked
 * content); plc.directory is public protocol infrastructure operated by
 * Bluesky PBC and is explicitly exportable.
 */
#include "lib/osintemit.h"
#include "lib/jocore.h"
#include "source.h"
#include "lib/feedlib.h"
#include "lib/seenset.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include "_partial_failure.inc"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BSKY_HOST "https://public.api.bsky.app/xrpc/"

static const char *const SOC_UA[] = {
  "Accept: application/json", NULL
};

/* A handle ("alice.bsky.social"), a bare name fragment, or a DID. Rejects
 * anything with a slash/space/@ (a URL or an e-mail is not this pivot). */
static int looks_like_handle(const char *s) {
  if (!s || !*s) return 0;
  size_t n = strlen(s);
  if (n < 2 || n > 253) return 0;
  if (strchr(s, '/') || strchr(s, ' ') || strchr(s, '@') || strchr(s, '?')) return 0;
  for (const char *p = s; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (!(isalnum(c) || c == '-' || c == '.' || c == '_' || c == ':')) return 0;
  }
  return 1;
}

/* ---- BLUESKY_ACTOR_SEARCH ---------------------------------------------- */

static int emit_actor(intel_sink *sink, const cJSON *a, const char *entity,
                      const char *from, seen_set *seen) {
  const char *handle = jo_sv(a, "handle");
  const char *did    = jo_sv(a, "did");
  if (!handle || !did) return 0;
  /* searchActors and getProfile return the same actor for an exact handle:
   * emit its DID once (the profile view, fetched first, is the richer row). */
  if (seen && !seen_add(seen, did)) return 0;
  cJSON *p = cJSON_CreateObject();
  if (!p) return 0;
  cJSON_AddStringToObject(p, "service", "BLUESKY_ACTOR_SEARCH");
  cJSON_AddStringToObject(p, "source", "public.api.bsky.app");
  cJSON_AddStringToObject(p, "endpoint", from);
  cJSON_AddStringToObject(p, "entity", entity);
  jcopy(p, "did", a, "did");
  jcopy(p, "handle", a, "handle");
  jcopy(p, "display_name", a, "displayName");
  jcopy(p, "description", a, "description");
  jcopy(p, "avatar", a, "avatar");
  jcopy(p, "created_at", a, "createdAt");
  jcopy(p, "indexed_at", a, "indexedAt");
  jcopy(p, "labels", a, "labels");
  jcopy(p, "followers_count", a, "followersCount");
  jcopy(p, "follows_count", a, "followsCount");
  jcopy(p, "posts_count", a, "postsCount");
  cJSON_AddBoolToObject(p, "success", 1);
  char title[300], summary[400], link[300];
  /* cut at a UTF-8 boundary, not a byte (finding E) */
  jo_snprintf_utf8(title, sizeof title, "%s (@%s)",
           jo_sv(a, "displayName") ? jo_sv(a, "displayName") : handle, handle);
  jo_snprintf_utf8(summary, sizeof summary, "%s · %s",
           did, jo_sv(a, "description") ? jo_sv(a, "description") : "(no bio)");
  snprintf(link, sizeof link, "https://bsky.app/profile/%s", handle);
  return soc_emit(sink, p, "osint_service_result",
                  "[\"osint-search\",\"BLUESKY_ACTOR_SEARCH\",\"bluesky\"]",
                  did, title, summary, link, jo_sv(a, "createdAt"), NULL);
}

/* searchActors pages by cursor, at most 100 actors a page. Measured
 * 2026-12-23: "torvalds" is one page of 19; "john" was still handing out
 * cursors after 12 pages (1,183 actors). A run reads up to BSKY_ACTOR_PAGES
 * pages and, when a cursor is still pending, says so in-band. */
#define BSKY_ACTOR_PAGE_SIZE 100
#define BSKY_ACTOR_PAGES     10  /* exhaustive-ok: a common name pages on for thousands of accounts; the cut is disclosed by a collector-truncation-notice */

/* getProfile's own "no such actor": HTTP 400 whose body says so. Measured
 * 2026-12-23: an unknown handle, an unknown DID and a domain with no account
 * all answer {"error":"InvalidRequest","message":"Profile not found"}; a
 * string that is not an AT identifier answers "Invalid AT identifier". Both
 * are the upstream's answer about the entity, not a refusal. Any other
 * status or body is a failed fetch. */
static int bsky_profile_absent(long status, const char *body) {
  return status == 400 && body &&
         (strstr(body, "Profile not found") ||
          strstr(body, "Invalid AT identifier"));
}

static int run_actor_search(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!looks_like_handle(q)) return 0;          /* wrong shape → no-op (R3) */
  char *enc = soc_urlenc(q);
  if (!enc) return 0;
  const char *sid = ctx->source_id ? ctx->source_id : "BLUESKY_ACTOR_SEARCH";
  char url[1024];
  int n = 0;
  seen_set seen = {0};
  jo_failset fs;
  jo_failset_init(&fs);

  /* If the pivot was a full handle or a DID, the profile view carries the
   * follower/post counts that search results omit; fetch it first so its
   * richer row is the one kept for that DID. */
  if (strchr(q, '.') || strncmp(q, "did:", 4) == 0) {
    snprintf(url, sizeof url,
             BSKY_HOST "app.bsky.actor.getProfile?actor=%s", enc);
    http_response r = {0};
    int hc = http_request(ctx->http, "GET", url, SOC_UA, NULL, 0, 20000, 1, &r);
    cJSON *prof = (hc == 0 && r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
    if (prof && jo_sv(prof, "did")) {
      jo_failset_note(&fs, url, 1, 200, NULL);
      n += emit_actor(sink, prof, q, "app.bsky.actor.getProfile", &seen);
    } else if (hc == 0 && bsky_profile_absent(r.status, r.body)) {
      jo_failset_note(&fs, url, 1, r.status, NULL);   /* honest: no such actor */
    } else {
      jo_failset_note(&fs, url, 0,
                      hc != 0 ? FEED_ST_TRANSPORT
                              : r.status == 200 ? FEED_ST_UNPARSED : r.status,
                      NULL);
    }
    cJSON_Delete(prof);
    http_response_free(&r);
  }

  /* Every page of the search, by cursor. A page that fails ends the walk and
   * is recorded; the actors already read are kept. */
  char *cursor = NULL;
  int pages = 0;
  for (; pages < BSKY_ACTOR_PAGES; pages++) {
    char *cenc = cursor ? soc_urlenc(cursor) : NULL;
    snprintf(url, sizeof url,
             BSKY_HOST "app.bsky.actor.searchActors?q=%s&limit=%d%s%s", enc,
             BSKY_ACTOR_PAGE_SIZE, cenc ? "&cursor=" : "", cenc ? cenc : "");
    free(cenc);
    feed_last_json_status_reset();
    cJSON *doc = feed_get_json_h(ctx->http, url, SOC_UA, 20000);
    const cJSON *arr = doc ? cJSON_GetObjectItem(doc, "actors") : NULL;
    if (!cJSON_IsArray(arr)) {
      long st = feed_last_json_status();
      jo_failset_note(&fs, url, 0, doc ? FEED_ST_UNPARSED : st,
                      doc ? "HTTP 200 whose body has no actors array" : NULL);
      cJSON_Delete(doc);
      free(cursor); cursor = NULL;
      break;
    }
    jo_failset_note(&fs, url, 1, 200, NULL);
    const cJSON *a;
    cJSON_ArrayForEach(a, arr)
      n += emit_actor(sink, a, q, "app.bsky.actor.searchActors", &seen);
    const char *next = jo_sv(doc, "cursor");
    int more = next && *next && cJSON_GetArraySize(arr) > 0;
    free(cursor);
    cursor = more ? strdup(next) : NULL;
    cJSON_Delete(doc);
    if (!cursor) { pages++; break; }
  }
  if (cursor) {                 /* the page bound stopped a walk with more */
    char why[200];
    snprintf(why, sizeof why, "read %d pages of %d actors and searchActors "
             "still returned a cursor", pages, BSKY_ACTOR_PAGE_SIZE);
    jo_truncation_notice_ex(sink, sid, q, n, -1, why,
      "narrow the query (a full handle or a DID) or raise BSKY_ACTOR_PAGES",
      NULL);
    free(cursor);
  }
  seen_free(&seen);
  free(enc);
  fprintf(stderr, "[BLUESKY_ACTOR_SEARCH] emitted %d for %s (%d page(s), "
                  "%d of %d fetches failed)\n", n, q, pages, fs.failed,
          fs.attempted);
  /* a refused leg is never "no accounts": -1 when something failed and
   * nothing was emitted, else 0 with the failed fetches stated in-band */
  int rc = jo_failset_rc(&fs, n);
  /* Filed also when nothing was emitted (records_stored null): run inside
   * SOCIAL_USERNAME, whose other legs store rows, no dispatcher-level
   * disclosure would name this leg's refused requests. */
  jo_failset_flush(&fs, sink, sid, q, n ? n : -1);
  return rc;
}

static const source_def soc_bsky_actor_def = {
  .id = "BLUESKY_ACTOR_SEARCH", .collector = "osint_" "social",
  .name = "Bluesky Public Actor Search (AT Protocol)",
  .update_interval_sec = 0, .run = run_actor_search,
  .category = "social", .type = "api",
  .url = BSKY_HOST "app.bsky.actor.searchActors",
  .description = "Resolve a handle or name fragment to Bluesky accounts on the unauthenticated public AppView: DID, handle, display name, bio, account-creation date and profile counts.",
  .license = "Bluesky public read-only AppView (public.api.bsky.app); public profile data only, keyless.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(soc_bsky_actor_def)

/* ---- BLUESKY_AUTHOR_FEED ------------------------------------------------ */

static int run_author_feed(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!looks_like_handle(q)) return 0;
  char *enc = soc_urlenc(q);
  if (!enc) return 0;
  char url[512];
  snprintf(url, sizeof url,
           BSKY_HOST "app.bsky.feed.getAuthorFeed?actor=%s&limit=25", enc);
  cJSON *doc = feed_get_json_h(ctx->http, url, SOC_UA, 20000);

  /* A bare username is not a valid actor; the canonical form is
   * <name>.bsky.social. Retry once in that shape before giving up. */
  if (!doc && !strchr(q, '.') && strncmp(q, "did:", 4) != 0) {
    char alt[320];
    snprintf(alt, sizeof alt, "%s.bsky.social", q);
    char *enc2 = soc_urlenc(alt);
    if (enc2) {
      snprintf(url, sizeof url,
               BSKY_HOST "app.bsky.feed.getAuthorFeed?actor=%s&limit=25", enc2);
      doc = feed_get_json_h(ctx->http, url, SOC_UA, 20000);
      free(enc2);
    }
  }
  free(enc);
  if (!doc) {                       /* unknown handle / 400 → honest empty */
    fprintf(stderr, "[BLUESKY_AUTHOR_FEED] no feed for %s\n", q);
    return 0;
  }

  const cJSON *feed = cJSON_GetObjectItem(doc, "feed"), *row;
  int n = 0;
  if (cJSON_IsArray(feed)) cJSON_ArrayForEach(row, feed) {
    const cJSON *post = cJSON_GetObjectItem(row, "post");
    if (!cJSON_IsObject(post)) continue;
    const char *uri = jo_sv(post, "uri");
    if (!uri) continue;
    const cJSON *rec = cJSON_GetObjectItem(post, "record");
    const cJSON *au  = cJSON_GetObjectItem(post, "author");
    const cJSON *rsn = cJSON_GetObjectItem(row, "reason");
    const char *text = cJSON_IsObject(rec) ? jo_sv(rec, "text") : NULL;
    const char *when = cJSON_IsObject(rec) ? jo_sv(rec, "createdAt") : NULL;
    const char *hdl  = cJSON_IsObject(au) ? jo_sv(au, "handle") : NULL;
    cJSON *p = cJSON_CreateObject();
    if (!p) continue;
    cJSON_AddStringToObject(p, "service", "BLUESKY_AUTHOR_FEED");
    cJSON_AddStringToObject(p, "source", "public.api.bsky.app");
    cJSON_AddStringToObject(p, "entity", q);
    jcopy(p, "uri", post, "uri");
    jcopy(p, "cid", post, "cid");
    jcopy(p, "indexed_at", post, "indexedAt");
    jcopy(p, "reply_count", post, "replyCount");
    jcopy(p, "repost_count", post, "repostCount");
    jcopy(p, "like_count", post, "likeCount");
    jcopy(p, "quote_count", post, "quoteCount");
    if (cJSON_IsObject(rec)) {
      jcopy(p, "text", rec, "text");
      jcopy(p, "created_at", rec, "createdAt");
      jcopy(p, "langs", rec, "langs");
    }
    if (cJSON_IsObject(au)) {
      jcopy(p, "author_did", au, "did");
      jcopy(p, "author_handle", au, "handle");
      jcopy(p, "author_display_name", au, "displayName");
    }
    /* reposts arrive with a feed[].reason object */
    if (cJSON_IsObject(rsn)) {
      jcopy(p, "reason_type", rsn, "$type");
      jcopy(p, "reason_indexed_at", rsn, "indexedAt");
      cJSON_AddBoolToObject(p, "is_repost", 1);
    }
    cJSON_AddBoolToObject(p, "success", 1);
    char title[400], link[400];
    /* the post text, cut at a UTF-8 boundary: "%.200s" cut at byte 200 */
    char text200[256];
    jo_snprintf_utf8(text200, 201, "%s", text ? text : "(no text)");
    jo_snprintf_utf8(title, sizeof title, "@%s: %s", hdl ? hdl : "?", text200);
    /* at://did/app.bsky.feed.post/<rkey> → the public permalink uses the rkey */
    const char *rk = strrchr(uri, '/');
    if (hdl && rk && rk[1])
      snprintf(link, sizeof link, "https://bsky.app/profile/%s/post/%s", hdl, rk + 1);
    else
      snprintf(link, sizeof link, "%s", uri);
    const char *lang = NULL;
    if (cJSON_IsObject(rec)) {
      const cJSON *ls = cJSON_GetObjectItem(rec, "langs");
      if (cJSON_IsArray(ls)) {
        /* intel_item.lang is one scalar, so the primary language is the pick;
         * the whole langs array is already copied into properties above. */
        const cJSON *l0 = cJSON_GetArrayItem(ls, 0);  /* exhaustive-ok: scalar lang pick; properties.langs carries every declared language */
        if (cJSON_IsString(l0) && l0->valuestring && l0->valuestring[0])
          lang = l0->valuestring;
      }
    }
    n += soc_emit(sink, p, "osint_service_result",
                  "[\"osint-search\",\"BLUESKY_AUTHOR_FEED\",\"bluesky\"]",
                  uri, title, text, link, when, lang);
  }
  cJSON_Delete(doc);
  fprintf(stderr, "[BLUESKY_AUTHOR_FEED] emitted %d for %s\n", n, q);
  return 0;
}

static const source_def soc_bsky_feed_def = {
  .id = "BLUESKY_AUTHOR_FEED", .collector = "osint_" "social",
  .name = "Bluesky Public Author Feed (AT Protocol)",
  .update_interval_sec = 0, .run = run_author_feed,
  .category = "social", .type = "api",
  .url = BSKY_HOST "app.bsky.feed.getAuthorFeed",
  .description = "Public post history for a Bluesky handle or DID — text, timestamps, engagement counts and repost markers.",
  .license = "Bluesky public read-only AppView; public posts only, keyless.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(soc_bsky_feed_def)

/* ---- atproto-plc-directory (JSONL) -------------------------------------- */

static int plc_line(intel_sink *sink, const char *line) {
  cJSON *o = cJSON_Parse(line);
  if (!o) return 0;
  const char *did = jo_sv(o, "did");
  const char *created = jo_sv(o, "createdAt");
  if (!did) { cJSON_Delete(o); return 0; }
  const cJSON *op = cJSON_GetObjectItem(o, "operation");
  const char *type = cJSON_IsObject(op) ? jo_sv(op, "type") : NULL;

  /* handle: legacy `create` ops carry operation.handle, plc_operation ops
   * carry alsoKnownAs[] = ["at://alice.bsky.social", ...] */
  const char *handle = cJSON_IsObject(op) ? jo_sv(op, "handle") : NULL;
  const cJSON *aka = cJSON_IsObject(op)
                       ? cJSON_GetObjectItem(op, "alsoKnownAs") : NULL;
  if (!handle && cJSON_IsArray(aka)) {
    /* alsoKnownAs is a LIST of identities and a DID may hold several — a
     * renamed account keeps its old handle in the array. Element 0 is the
     * primary and becomes the display handle; every entry is carried on the
     * record as `also_known_as` below, because the alias a DID used to answer
     * to is exactly the sort of thing an identity pivot exists to find. */
    const cJSON *a0 = cJSON_GetArrayItem(aka, 0);  /* exhaustive-ok: primary-identity display pick; the whole alsoKnownAs array is emitted as also_known_as */
    if (cJSON_IsString(a0) && a0->valuestring && a0->valuestring[0]) {
      handle = a0->valuestring;
      if (strncmp(handle, "at://", 5) == 0) handle += 5;
    }
  }
  /* PDS: legacy operation.service, or services.atproto_pds.endpoint */
  const char *pds = cJSON_IsObject(op) ? jo_sv(op, "service") : NULL;
  if (!pds && cJSON_IsObject(op)) {
    const cJSON *svcs = cJSON_GetObjectItem(op, "services");
    if (cJSON_IsObject(svcs)) {
      const cJSON *pdsobj = cJSON_GetObjectItem(svcs, "atproto_pds");
      if (cJSON_IsObject(pdsobj)) pds = jo_sv(pdsobj, "endpoint");
    }
  }

  cJSON *p = cJSON_CreateObject();
  if (!p) { cJSON_Delete(o); return 0; }
  cJSON_AddStringToObject(p, "source", "plc.directory");
  cJSON_AddStringToObject(p, "did", did);
  jcopy(p, "cid", o, "cid");
  jcopy(p, "created_at", o, "createdAt");
  jcopy(p, "nullified", o, "nullified");
  if (type)   cJSON_AddStringToObject(p, "operation_type", type);
  if (handle) cJSON_AddStringToObject(p, "handle", handle);
  if (cJSON_IsArray(aka))
    cJSON_AddItemToObject(p, "also_known_as", cJSON_Duplicate(aka, 1));
  if (pds)    cJSON_AddStringToObject(p, "pds", pds);
  /* every service the operation declares, not just atproto_pds */
  if (cJSON_IsObject(op)) {
    const cJSON *svcs = cJSON_GetObjectItem(op, "services");
    if (cJSON_IsObject(svcs))
      cJSON_AddItemToObject(p, "services", cJSON_Duplicate(svcs, 1));
    const cJSON *keys = cJSON_GetObjectItem(op, "rotationKeys");
    if (cJSON_IsArray(keys))
      cJSON_AddItemToObject(p, "rotation_keys", cJSON_Duplicate(keys, 1));
    const cJSON *vm = cJSON_GetObjectItem(op, "verificationMethods");
    if (vm) cJSON_AddItemToObject(p, "verification_methods", cJSON_Duplicate(vm, 1));
  }

  char title[400], summary[400], rk[200];
  snprintf(title, sizeof title, "%s → %s", did, handle ? handle : "(no handle)");
  snprintf(summary, sizeof summary, "%s%s%s", type ? type : "plc-op",
           pds ? " · " : "", pds ? pds : "");
  snprintf(rk, sizeof rk, "%s|%s", did, jo_sv(o, "cid") ? jo_sv(o, "cid") : "");
  char link[300];
  snprintf(link, sizeof link, "https://plc.directory/%s", did);
  int r = soc_emit(sink, p, "atproto-plc-op",
                   "[\"atproto\",\"bluesky\",\"identity\",\"plc\"]",
                   rk, title, summary, link, created, NULL);
  cJSON_Delete(o);
  return r;
}

static int run_plc_export(const source_ctx *ctx, intel_sink *sink) {
  char *txt = feed_get_text(ctx->http,
      "https://plc.directory/export?count=1000", 40000);
  if (!txt) { fprintf(stderr, "[atproto-plc-directory] fetch failed\n"); return -1; }
  /* Newline-delimited JSON — NOT a JSON array. Parse line by line. */
  int n = 0;
  char *p = txt;
  while (*p) {
    char *nl = strchr(p, '\n');
    if (nl) *nl = 0;
    if (*p == '{') n += plc_line(sink, p);
    if (!nl) break;
    p = nl + 1;
  }
  free(txt);
  fprintf(stderr, "[atproto-plc-directory] emitted %d\n", n);
  return 0;
}

static const source_def soc_plc_def = {
  .id = "atproto-plc-directory", .collector = "social",
  .name = "AT Protocol PLC Directory Export",
  .update_interval_sec = 3600, .run = run_plc_export,
  .category = "social", .type = "api",
  .url = "https://plc.directory/export",
  .description = "Append-only AT Protocol identity ledger: every DID creation, handle change and PDS migration in timestamp order — the audit trail for account renames and hosting moves.",
  .license = "Public directory operated by Bluesky PBC as protocol infrastructure; explicitly exportable, keyless.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(soc_plc_def)
