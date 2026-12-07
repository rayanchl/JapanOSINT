/* collectors/sources/breach_index_svc.c
 * Four on-demand OSINT services that answer "is this exposed, and in which
 * breach?" against the LOCAL self-hosted index (core/breach_index.c) — no
 * network. The OSINT dispatcher runs them with ctx->entity set to the pivot:
 *   BREACH_INDEX_EMAIL / _USERNAME / _PHONE / _PASSWORD.
 *
 * Privacy: these anonymous services call breach_index_lookup(..., reveal=0),
 * so they NEVER return leaked plaintext — only hit/count/breach names (and a
 * prevalence count for passwords). Returning the actual leaked credential to a
 * user is a separate, authenticated, ownership-verified path (reveal=1), which
 * belongs in an /api/breach/mine endpoint gated by auth — NOT here. See
 * docs/breach-check-pipeline.md §5/§6. */
#include "source.h"
#include "core/breach_index.h"
#include "third_party/cJSON.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* WHAT "NOT FOUND" IS (2026-12-06, docs/pivot-repair-2026-12-06.md).
 *
 * These four used to emit an `osint_service_result` RECORD for every lookup,
 * found or not — {"found":false,"count":0,"breaches":[]} — so the dispatcher
 * (success = records > 0) reported each as a success at confidence 70, and a
 * search showed four breach services that had "succeeded" for the entity.
 * On a deployment with NO index ingested that is the OSINTsaas sanctions
 * screen answering CLEAR without a list. And BREACH_INDEX_PHONE answered that
 * same success for 8.8.8.8, a CVE id, coordinates and an MD5 (pivot sweep
 * 2026-12-04): it never checked it had been handed a phone number.
 *
 * Now: a value that is not of the service's type is not looked up (no record,
 * no notice — the same as every other hand-written pivot that refuses a
 * shape); a hit is a record; a miss is a `collector-status-notice` with
 * status "no_data" that says which of two things it is — not in an index
 * that holds this type, or NO index of this type on this deployment at all.
 * Neither is a finding. tests/unit/test_breach_index_svc.c pins all three. */

/* Has anything of type t ever been ingested here? A shard file (.idx) in the
 * type's directory or its keyed subdirectory. */
static int dir_has_idx(const char *path) {
  DIR *d = opendir(path);
  if (!d) return 0;
  struct dirent *e;
  int hit = 0;
  while (!hit && (e = readdir(d)) != NULL) {
    size_t n = strlen(e->d_name);
    hit = n > 4 && !strcmp(e->d_name + n - 4, ".idx");
  }
  closedir(d);
  return hit;
}
static int index_loaded(breach_type t) {
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", breach_root_dir(), breach_type_name(t));
  if (dir_has_idx(p)) return 1;
  snprintf(p, sizeof p, "%s/%s/k", breach_root_dir(), breach_type_name(t));
  return dir_has_idx(p);
}

/* Is `v` a value of this service's type at all? Deliberately narrow for the
 * shaped types and permissive for the rest: a username or a password can be
 * almost any string. */
static int value_fits(breach_type t, const char *v) {
  if (t == BT_EMAIL) {
    const char *at = strchr(v, '@');
    if (!at || at == v || strchr(at + 1, '@')) return 0;
    const char *dot = strrchr(at, '.');
    if (!dot || dot == at + 1 || !dot[1]) return 0;
    for (const char *p = v; *p; p++) if (isspace((unsigned char)*p)) return 0;
    return 1;
  }
  if (t == BT_PHONE) {
    /* digits and phone punctuation only, 7-15 digits: "8.8.8.8" (4 digits),
     * "CVE-2021-44228" (letters), "35.68,139.76" (a comma) and an MD5 are
     * not phone numbers */
    int digits = 0;
    for (const char *p = v; *p; p++) {
      if (isdigit((unsigned char)*p)) digits++;
      else if (*p == '+' && p == v) continue;
      else if (!strchr(" -().", *p)) return 0;
    }
    return digits >= 7 && digits <= 15;
  }
  if (t == BT_USERNAME) {
    for (const char *p = v; *p; p++) if (isspace((unsigned char)*p)) return 0;
    return 1;
  }
  return 1;                                     /* BT_PASSWORD: any bytes */
}

static void emit_miss(intel_sink *sink, breach_type t, const char *svc,
                      const char *rk, int loaded) {
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "status", "no_data");
  cJSON_AddStringToObject(p, "service", svc);
  cJSON_AddStringToObject(p, "index_type", breach_type_name(t));
  cJSON_AddBoolToObject(p, "index_loaded", loaded);
  cJSON_AddBoolToObject(p, "request_spent", 0);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char title[160], summary[400];
  snprintf(title, sizeof title, "%s — %s", svc,
           loaded ? "not in the local breach index"
                  : "no local breach index of this type is loaded");
  if (loaded)
    snprintf(summary, sizeof summary, "The value is not in any breach ingested "
             "into this deployment's local %s index. That says nothing about "
             "breaches this deployment has not ingested.", breach_type_name(t));
  else
    snprintf(summary, sizeof summary, "No %s breach data has been ingested "
             "into this deployment (%s), so nothing was looked up against and "
             "no answer — exposed or not — can be given.", breach_type_name(t),
             breach_root_dir());
  intel_item note = {0};
  note.remote_key      = rk;
  note.title           = title;
  note.summary         = summary;
  note.lang            = "en";
  note.record_type     = "collector-status-notice";
  note.sub_source_id   = svc;
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"collector-status\",\"no-data\"]";
  sink->emit(sink, &note);
  free(pj);
}

static int emit_lookup(const source_ctx *ctx, intel_sink *sink,
                       breach_type t, const char *svc) {
  const char *v = ctx->entity;
  if (!v || !*v || !value_fits(t, v)) return 0;

  char rk[32];
  breach_index_keyid(t, v, rk, sizeof rk);   /* "<type>:<sha1prefix>" — never echoes v */
  int loaded = index_loaded(t);
  cJSON *out = NULL;
  if (loaded)
    breach_index_lookup(t, v, 0 /* reveal=0: anonymous, never plaintext */, &out);
  cJSON *found = out ? cJSON_GetObjectItem(out, "found") : NULL;
  int is_found = found && cJSON_IsTrue(found);
  if (!is_found) {
    emit_miss(sink, t, svc, rk, loaded);
    cJSON_Delete(out);
    return 0;
  }
  char *bj = cJSON_PrintUnformatted(out);
  cJSON *count = cJSON_GetObjectItem(out, "count");
  int n = count ? (int)count->valuedouble : 0;

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", svc);
  cJSON_AddBoolToObject(props, "found", is_found);
  char *pj = cJSON_PrintUnformatted(props);

  char title[96], tags[96];
  snprintf(title, sizeof title, "breach exposure: %s%s",
           breach_type_name(t), is_found ? " — EXPOSED" : " — not found");
  snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\"]", svc);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = is_found ? "found in local breach index" : "not in local breach index";
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = tags;
  sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(props);
  cJSON_Delete(out);
  (void)n;
  return 0;
}

static int run_email(const source_ctx *c, intel_sink *s)    { return emit_lookup(c, s, BT_EMAIL, "BREACH_INDEX_EMAIL"); }
static int run_username(const source_ctx *c, intel_sink *s) { return emit_lookup(c, s, BT_USERNAME, "BREACH_INDEX_USERNAME"); }
static int run_phone(const source_ctx *c, intel_sink *s)    { return emit_lookup(c, s, BT_PHONE, "BREACH_INDEX_PHONE"); }
static int run_password(const source_ctx *c, intel_sink *s) { return emit_lookup(c, s, BT_PASSWORD, "BREACH_INDEX_PASSWORD"); }

static const source_def breach_index_email = {
  .id = "BREACH_INDEX_EMAIL", .collector = "osint_" "cyber",
  .name = "Breach Index (email)", .name_ja = "漏洩インデックス（メール）",
  .update_interval_sec = 0, .run = run_email,
  .category = "cyber", .type = "dataset", .url = "internal://osint/breach-index/email",
  .description = "Local self-hosted breach index — is this email in an ingested breach?",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(breach_index_email)

static const source_def breach_index_username = {
  .id = "BREACH_INDEX_USERNAME", .collector = "osint_" "cyber",
  .name = "Breach Index (username)", .name_ja = "漏洩インデックス（ユーザー名）",
  .update_interval_sec = 0, .run = run_username,
  .category = "cyber", .type = "dataset", .url = "internal://osint/breach-index/username",
  .description = "Local self-hosted breach index — is this username in an ingested breach?",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(breach_index_username)

static const source_def breach_index_phone = {
  .id = "BREACH_INDEX_PHONE", .collector = "osint_" "cyber",
  .name = "Breach Index (phone)", .name_ja = "漏洩インデックス（電話）",
  .update_interval_sec = 0, .run = run_phone,
  .category = "cyber", .type = "dataset", .url = "internal://osint/breach-index/phone",
  .description = "Local self-hosted breach index — is this phone number in an ingested breach?",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(breach_index_phone)

static const source_def breach_index_password = {
  .id = "BREACH_INDEX_PASSWORD", .collector = "osint_" "cyber",
  .name = "Breach Index (password)", .name_ja = "漏洩インデックス（パスワード）",
  .update_interval_sec = 0, .run = run_password,
  .category = "cyber", .type = "dataset", .url = "internal://osint/breach-index/password",
  .description = "Local self-hosted password prevalence index (Pwned Passwords bulk).",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(breach_index_password)
