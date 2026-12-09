/* collectors/osint/sources/hash_lookup.c
 * OSINT service — HASH_LOOKUP (a port of OSINTsaas's dispatcher row).
 * On-demand (interval 0); ctx->entity = a file hash (MD5/SHA1/SHA256/SHA512).
 * Sources: VirusTotal v3 (VIRUSTOTAL_LOOKUP's implementation, malware_world.c,
 * VIRUSTOTAL_API_KEY) and MalwareBazaar get_info (mb-api.abuse.ch, POST form,
 * ABUSECH_AUTH_KEY or MALWAREBAZAAR_AUTH_KEY). Each missing key files a
 * needs-credential notice; neither upstream is called without its key.
 *
 * PER-RECORD EMIT: VirusTotal's object is its own record (vt:files:<hash>);
 * a MalwareBazaar hit is one record keyed "hash:<hash>" with the real
 * MalwareBazaar fields. Not in either → nothing, 0; neither reached → -1.
 * Audit 2026-12-07: see run(). */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include "lib/jocore.h"
#include "_credential_notice.inc"

int jo_virustotal_lookup(const source_ctx *ctx, intel_sink *sink, const char *svc);  /* malware_world.c */

typedef enum { HASH_UNKNOWN=0, HASH_MD5, HASH_SHA1, HASH_SHA256, HASH_SHA512 } hash_type_t;

static hash_type_t detect_hash_type(const char *hash) {
  if (!hash) return HASH_UNKNOWN;
  size_t len = strlen(hash);
  for (size_t i = 0; i < len; i++)
    if (!isxdigit((unsigned char)hash[i])) return HASH_UNKNOWN;
  switch (len) {
    case 32: return HASH_MD5;
    case 40: return HASH_SHA1;
    case 64: return HASH_SHA256;
    case 128: return HASH_SHA512;
    default: return HASH_UNKNOWN;
  }
}
static const char *hash_type_name(hash_type_t t) {
  switch (t) {
    case HASH_MD5: return "MD5";
    case HASH_SHA1: return "SHA-1";
    case HASH_SHA256: return "SHA-256";
    case HASH_SHA512: return "SHA-512";
    default: return "Unknown";
  }
}

/* query_malwarebazaar: POST query=get_info&hash=<h> with the abuse.ch
 * Auth-Key (the port sent none; abuse.ch has refused keyless calls since
 * 2026-07). */
static cJSON *query_malwarebazaar(http_client *http, const char *hash,
                                  const char *authkey) {
  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "source", "MalwareBazaar");

  char post[256];
  snprintf(post, sizeof post, "query=get_info&hash=%s", hash);
  char ah[200]; snprintf(ah, sizeof ah, "Auth-Key: %s", authkey);
  const char *hdrs[] = { "Content-Type: application/x-www-form-urlencoded", ah, NULL };
  http_response hr = {0};
  int hc = http_request(http, "POST", "https://mb-api.abuse.ch/api/v1/",
                        hdrs, post, strlen(post), 30000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body) {
    /* 2026-07: mb-api.abuse.ch answers 401 {"error":"Unauthorized"} for
     * keyless calls — abuse.ch made Auth-Key mandatory, so the MalwareBazaar
     * half of this lookup is effectively key-gated now. */
    fprintf(stderr, "[hash-lookup] MalwareBazaar http status=%d%s\n",
            (int)hr.status,
            hr.status == 401 ? " (abuse.ch now requires an Auth-Key header)" : "");
    http_response_free(&hr);
    cJSON_AddStringToObject(result, "error", "API request failed");
    return result;
  }
  cJSON *json = cJSON_Parse(hr.body);
  http_response_free(&hr);
  if (!json) { cJSON_AddStringToObject(result, "error", "Invalid JSON response"); return result; }

  cJSON *qs = cJSON_GetObjectItem(json, "query_status");
  if (!qs || !cJSON_IsString(qs)) {
    cJSON_Delete(json);
    cJSON_AddStringToObject(result, "error", "Unexpected response");
    return result;
  }
  if (strcmp(qs->valuestring, "hash_not_found") == 0 ||
      strcmp(qs->valuestring, "no_results") == 0) {
    cJSON_Delete(json);
    cJSON_AddStringToObject(result, "status", "not_found");
    cJSON_AddStringToObject(result, "message", "Hash not found in MalwareBazaar");
    return result;
  }
  if (strcmp(qs->valuestring, "ok") != 0) {
    cJSON_AddStringToObject(result, "error", qs->valuestring);
    cJSON_Delete(json);
    return result;
  }
  cJSON *data = cJSON_GetObjectItem(json, "data");
  if (data && cJSON_IsArray(data) && cJSON_GetArraySize(data) > 0) {
    cJSON *first = cJSON_GetArrayItem(data, 0);  /* exhaustive-ok: hash lookup returns one sample object */
    if (first) {
      cJSON_AddStringToObject(result, "status", "found");
      cJSON *v;
      if ((v = cJSON_GetObjectItem(first, "sha256_hash")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "sha256", v->valuestring);
      if ((v = cJSON_GetObjectItem(first, "sha1_hash")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "sha1", v->valuestring);
      if ((v = cJSON_GetObjectItem(first, "md5_hash")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "md5", v->valuestring);
      if ((v = cJSON_GetObjectItem(first, "file_type")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "file_type", v->valuestring);
      if ((v = cJSON_GetObjectItem(first, "file_size")) && cJSON_IsNumber(v))
        cJSON_AddNumberToObject(result, "file_size", v->valuedouble);
      if ((v = cJSON_GetObjectItem(first, "signature")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "malware_family", v->valuestring);
      cJSON *tags = cJSON_GetObjectItem(first, "tags");
      if (tags && cJSON_IsArray(tags))
        cJSON_AddItemToObject(result, "tags", cJSON_Duplicate(tags, 1));
      if ((v = cJSON_GetObjectItem(first, "first_seen")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "first_seen", v->valuestring);
      if ((v = cJSON_GetObjectItem(first, "reporter")) && cJSON_IsString(v))
        cJSON_AddStringToObject(result, "reporter", v->valuestring);
      cJSON *intel = cJSON_GetObjectItem(first, "intelligence");
      if (intel) {
        cJSON *dl = cJSON_GetObjectItem(intel, "downloads");
        cJSON *ul = cJSON_GetObjectItem(intel, "uploads");
        if (dl && cJSON_IsString(dl)) cJSON_AddStringToObject(result, "download_count", dl->valuestring);
        if (ul && cJSON_IsString(ul)) cJSON_AddStringToObject(result, "upload_count", ul->valuestring);
      }
      cJSON *yara = cJSON_GetObjectItem(first, "yara_rules");
      if (yara && cJSON_IsArray(yara)) {
        cJSON *yr = cJSON_CreateArray();
        int c = cJSON_GetArraySize(yara);
        for (int i = 0; i < c; i++) {
          cJSON *rule = cJSON_GetArrayItem(yara, i);
          cJSON *rn = cJSON_GetObjectItem(rule, "rule_name");
          if (rn && cJSON_IsString(rn)) cJSON_AddItemToArray(yr, cJSON_CreateString(rn->valuestring));
        }
        cJSON_AddItemToObject(result, "yara_matches", yr);
      }
    }
  }
  cJSON_Delete(json);
  return result;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *hash = ctx->entity;
  if (!hash || !*hash) return 0;

  hash_type_t type = detect_hash_type(hash);
  if (type == HASH_UNKNOWN) return 0;   /* invalid hash → emit nothing */

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "hash", hash);
  cJSON_AddStringToObject(root, "hash_type", hash_type_name(type));

  /* AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). Both halves
   * of the port reached nothing: its VirusTotal call read the key and sent no
   * x-apikey header (401), and MalwareBazaar was called without the Auth-Key
   * abuse.ch now requires (401) — and "not found in any source" was returned
   * as 0, so the EICAR test file read as an unknown hash (measured that day:
   * hosts_ok=0, error=no_data). Now the VirusTotal half is
   * VIRUSTOTAL_LOOKUP's implementation (its own record), MalwareBazaar is
   * asked with ABUSECH_AUTH_KEY / MALWAREBAZAAR_AUTH_KEY as MALWAREBAZAAR
   * (threatfeeds_world.c) asks it, a missing key is a needs-credential
   * notice, and a lookup that reached neither is -1. */
  const char *svc = ctx->source_id && *ctx->source_id ? ctx->source_id : "HASH_LOOKUP";
  int n = 0, failed = 0, answered = 0;
  int vr = jo_virustotal_lookup(ctx, sink, svc);
  jo_acc(vr, &n, &failed);
  if (vr >= 0 && jo_env("VIRUSTOTAL_API_KEY")) answered = 1;
  /* abuse.ch's one credential, under the three names this tree reads it by
   * (lib/threatintel.c: ABUSE_CH_AUTH_KEY; threatfeeds_world.c: the other two). */
  const char *mbkey = jo_env("ABUSE_CH_AUTH_KEY");
  if (!mbkey) mbkey = jo_env("ABUSECH_AUTH_KEY");
  if (!mbkey) mbkey = jo_env("MALWAREBAZAAR_AUTH_KEY");
  cJSON *vt = NULL;
  cJSON *mb = NULL;
  if (!mbkey)
    jo_needs_credential(sink, svc, "MalwareBazaar",
                        (const char *const[]){"ABUSE_CH_AUTH_KEY", "ABUSECH_AUTH_KEY", "MALWAREBAZAAR_AUTH_KEY", NULL},
                        "https://mb-api.abuse.ch/api/v1/", "free abuse.ch account");
  else {
    mb = query_malwarebazaar(ctx->http, hash, mbkey);
    if (cJSON_GetObjectItem(mb, "error")) failed++;
    else answered = 1;
  }

  int is_malicious = 0, is_found = 0;
  const char *threat_label = NULL;
  if (mb) {
    cJSON *st = cJSON_GetObjectItem(mb, "status");
    if (st && cJSON_IsString(st) && strcmp(st->valuestring, "found") == 0) {
      is_found = 1; is_malicious = 1;
      if (!threat_label) {
        cJSON *fam = cJSON_GetObjectItem(mb, "malware_family");
        if (fam && cJSON_IsString(fam)) threat_label = fam->valuestring;
      }
    }
  }

  /* Not in MalwareBazaar: nothing more to emit. -1 only when neither source
   * was reached and nothing was obtained. */
  if (!is_found) {
    if (mb) cJSON_Delete(mb);
    cJSON_Delete(root);
    return (n == 0 && failed && !answered) ? -1 : 0;
  }

  (void)vt;
  if (mb) cJSON_AddItemToObject(root, "malwarebazaar", mb);

  cJSON *assess = cJSON_CreateObject();
  cJSON_AddBoolToObject(assess, "found", is_found);
  cJSON_AddBoolToObject(assess, "malicious", is_malicious);
  if (threat_label) cJSON_AddStringToObject(assess, "classification", threat_label);
  const char *verdict = "MALICIOUS";   /* MalwareBazaar holds malware samples */
  cJSON_AddStringToObject(assess, "verdict", verdict);
  cJSON_AddItemToObject(root, "assessment", assess);

  char *bj = cJSON_PrintUnformatted(root);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", svc);
  cJSON_AddStringToObject(props, "entity", hash);
  cJSON_AddStringToObject(props, "verdict", verdict);
  if (threat_label) cJSON_AddStringToObject(props, "classification", threat_label);
  char *pj = cJSON_PrintUnformatted(props);

  char rk[300];
  snprintf(rk, sizeof rk, "hash:%s", hash);
  char title[400];
  if (threat_label)
    snprintf(title, sizeof title, "%s — %s (%s)", hash, verdict, threat_label);
  else
    snprintf(title, sizeof title, "%s — %s", hash, verdict);

  intel_item it = {0};
  it.remote_key = rk;
  it.title = title;
  it.body = bj;
  it.summary = is_malicious ? "malicious file hash" : "known file hash";
  it.record_type = "osint_service_result";
  it.properties_json = pj;
  it.tags_json = "[\"osint-search\",\"HASH_LOOKUP\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(root); cJSON_Delete(props);
  /* Both arms used to be 0, so a sink/DB write failure — the one case where we
   * fetched a real verdict and then LOST it — was reported as a clean run. */
  return rc >= 0 ? 0 : -1;
}

static const source_def hash_lookup_def = {
  .id = "HASH_LOOKUP", .collector = "osint_" "cyber",
  .name = "Hash Lookup", .name_ja = "ハッシュ照会",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/hash-lookup",
  .description = "Look up a file hash via MalwareBazaar and VirusTotal.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(hash_lookup_def)
