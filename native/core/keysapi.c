#include "keysapi.h"
#include "httpclient.h"
#include "jo_codec.h"
#include "credtab.h"
#include "../source.h"          /* registry_all — the rows' own key_env names */
#include "../lib/hpengine.h"   /* hp_source_get */
#include "audit.h"
#include "auth.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>
#include <pthread.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#ifndef JO_REPO_ROOT
#define JO_REPO_ROOT "/Users/rayan/OSINTsaas"
#endif

/* ── helpers ──────────────────────────────────────────────────────────── */
static char *jerr(int *st, int code, const char *msg) {
  *st = code;
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o,"error",msg);
  char *j = cJSON_PrintUnformatted(o); cJSON_Delete(o); return j;
}
static char *jstr(cJSON *o, int *st, int code) {
  *st = code; char *j = cJSON_PrintUnformatted(o); cJSON_Delete(o); return j;
}
/* The known credential names, in arrays sized from the credential table
 * itself. Every caller used a fixed `const char *N[64]` while the table names
 * 89 variables, and cred_known_vars() quietly kept the first 64: 25 keys —
 * NVD_API_KEY among them — were missing from both listings and answered
 * "Unknown key" to GET/PUT. The bound now comes from the table, and a list
 * that still does not fit is an error (cred_known_vars returns -1, loudly),
 * never a shorter list. */
typedef struct { const char **N, **R; int n; } known_list;

/* The `key_env` names the REGISTERED hpengine rows declare, beyond the
 * hand-maintained credential table. Measured 2026-11-07: 74 distinct key_env
 * names on 167 rows, of which 60 (on 149 rows — CQC_API_KEY, FEC_API_KEY,
 * CONGRESS_GOV_API_KEY …) were not in core/credtab.c, so PUT /api/keys
 * answered "Unknown key" for the very variable the engine's own gated notice
 * told the operator to set. Built once from the registry: the names are
 * string literals in the tables and live for the process. */
static const char **g_row_keys;
/* Per key: 1 when at least one SCHEDULED row (interval > 0) declares it — a
 * run on the scheduler needs it, so it is "required". A key named only by
 * entity pivots is needed only when someone asks that pivot, and is labelled
 * "row" (review 2026-11-07: every row-declared name used to read "required",
 * which overstated it on /api/keys). is_known() accepts both alike. */
static unsigned char *g_row_sched;
static int g_row_nkeys;
static pthread_once_t g_row_keys_once = PTHREAD_ONCE_INIT;
static void row_keys_build(void) {
  int n = registry_count();
  const source_def **all = registry_all();
  if (n <= 0 || !all) return;
  /* two per row at most: key_env and key_env2 */
  g_row_keys = calloc((size_t)n * 2, sizeof *g_row_keys);
  g_row_sched = calloc((size_t)n * 2, 1);
  if (!g_row_keys || !g_row_sched) {
    free(g_row_keys); free(g_row_sched); g_row_keys = NULL; g_row_sched = NULL;
    return;
  }
  for (int i = 0; i < n; i++) {
    const hp_source *h = all[i] ? hp_source_get(all[i]->id) : NULL;
    for (int w = 0; w < 2; w++) {
      const char *k = h ? (w ? h->key_env2 : h->key_env) : NULL;
      if (!k || !*k) continue;
      int sched = all[i]->update_interval_sec > 0;
      int at = -1;
      for (int j = 0; j < g_row_nkeys && at < 0; j++) if (!strcmp(g_row_keys[j], k)) at = j;
      if (at < 0) { at = g_row_nkeys++; g_row_keys[at] = k; }
      if (sched) g_row_sched[at] = 1;
    }
  }
}

static int known_load(known_list *k) {
  pthread_once(&g_row_keys_once, row_keys_build);
  int cap = cred_known_capacity() + g_row_nkeys;
  if (cap < 1) cap = 1;
  k->N = calloc((size_t) cap, sizeof *k->N);
  k->R = calloc((size_t) cap, sizeof *k->R);
  k->n = (k->N && k->R) ? cred_known_vars(k->N, k->R, cap) : -1;
  if (k->n < 0) { free(k->N); free(k->R); k->N = k->R = NULL; return -1; }
  /* append the rows' names the table does not already carry */
  for (int i = 0; i < g_row_nkeys && k->n < cap; i++) {
    int dup = 0;
    for (int j = 0; j < k->n && !dup; j++) dup = !strcmp(k->N[j], g_row_keys[i]);
    if (!dup) {
      k->N[k->n] = g_row_keys[i];
      k->R[k->n] = g_row_sched[i] ? "required" : "row";
      k->n++;
    }
  }
  return 0;
}
static void known_free(known_list *k) { free(k->N); free(k->R); k->N = k->R = NULL; }

/* 1 known, 0 unknown, -1 the list could not be built (caller: 500). */
static int is_known(const char *name, const char **role) {
  known_list k;
  if (known_load(&k) != 0) return -1;
  int hit = 0;
  for (int i = 0; i < k.n; i++)
    if (strcmp(k.N[i], name) == 0) { if (role) *role = k.R[i]; hit = 1; break; }
  known_free(&k);
  return hit;
}
/* ── api-keys.json overlay (apiKeysStore.js) ──────────────────────────── */
static void overlay_path(char *p, size_t n) {
  /* $JO_API_KEYS_FILE relocates the overlay (tests, containers with a
   * read-only tree); unset, it is data/api-keys.json under the repo root. */
  const char *f = getenv("JO_API_KEYS_FILE");
  if (f && *f) snprintf(p, n, "%s", f);
  else snprintf(p, n, "%s/data/api-keys.json", JO_REPO_ROOT);
}
static cJSON *overlay_read(void) {
  char p[1024]; overlay_path(p, sizeof p);
  FILE *f = fopen(p, "rb"); if (!f) return cJSON_CreateObject();
  fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
  cJSON *j = NULL;
  if (n > 0 && n < (1<<20)) {
    char *b = malloc(n+1);
    /* Unchecked malloc used to feed fread(NULL, ...) straight through on OOM.
     * The overlay is re-read on every /api/keys and /api/tenant-keys request,
     * so a transient allocation failure must fall through to the empty
     * object below, not crash the request thread. */
    if (b && fread(b,1,n,f)==(size_t)n) { b[n]=0; j=cJSON_Parse(b); }
    free(b);
  }
  fclose(f);
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); j=cJSON_CreateObject(); }
  return j;
}
/* The overlay holds PLAINTEXT third-party API keys: created 0600 (fopen would
 * give 0666 & ~umask), and every step is checked — a failed write (no data/
 * directory, a full disk, a failed rename) used to answer `"set":true` from the
 * in-memory copy while the next GET read null: a key the operator was told was
 * saved, and was not (probed 2026-11-07). Returns 0 on success, -1 on any
 * failure (the temp file is removed). */
static int overlay_write(cJSON *o) {
  char p[1024], tmp[1056]; overlay_path(p, sizeof p);
  snprintf(tmp, sizeof tmp, "%s.tmp", p);
  char *txt = cJSON_Print(o);            /* pretty, like JSON.stringify(,,2) */
  if (!txt) return -1;
  int rc = -1;
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd >= 0) {
    (void)fchmod(fd, 0600);              /* a pre-existing temp keeps its mode */
    size_t n = strlen(txt), off = 0;
    int ok = 1;
    while (off < n) {
      ssize_t w = write(fd, txt + off, n - off);
      if (w < 0) { if (errno == EINTR) continue; ok = 0; break; }
      off += (size_t)w;
    }
    if (ok && fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, p) == 0) rc = 0;
    if (rc != 0) unlink(tmp);
  }
  free(txt);
  return rc;
}
/* resolved value: overlay non-empty string wins, else process env. */
static const char *resolved_env(cJSON *ov, const char *name) {
  cJSON *v = cJSON_GetObjectItem(ov, name);
  if (v && cJSON_IsString(v) && v->valuestring[0]) return v->valuestring;
  const char *e = getenv(name);
  return (e && *e) ? e : NULL;
}
static int env_set_trim(cJSON *ov, const char *name) {
  const char *v = resolved_env(ov, name);
  if (!v) return 0;
  while (*v && isspace((unsigned char)*v)) v++;
  return *v != 0;
}

/* ── per-tenant secret crypto (credentials.js) ────────────────────────── */
static int master_key(unsigned char out[32]) {
  const char *raw = getenv("SECRETS_MASTER_KEY");
  if (!raw || !*raw) return 0;
  size_t L = strlen(raw);
  int hex = (L == 64);
  for (size_t i = 0; hex && i < L; i++) if (!isxdigit((unsigned char)raw[i])) hex = 0;
  if (hex) {
    for (int i = 0; i < 32; i++) { unsigned x; sscanf(raw+2*i,"%2x",&x); out[i]=(unsigned char)x; }
    return 1;
  }
  /* Standard base64 through jo_codec.h (2026-11-12): this file kept its own
   * decoder, one of three copies in core/, with a pthread_once-filled table and
   * a signed accumulator. jo_b64_decode() keeps its behaviour — stop at '=',
   * skip bytes outside the alphabet — and the decoded bytes are cleansed. */
  size_t n = 0;
  unsigned char *buf = jo_b64_decode(raw, L, &n);
  if (!buf) return 0;
  int ok = n >= 32;
  if (ok) memcpy(out, buf, 32);
  OPENSSL_cleanse(buf, n);
  free(buf);
  return ok;
}
static int derive_key(const char *tenant_id, unsigned char out[32]) {
  unsigned char mk[32];
  if (!master_key(mk)) return 0;
  EVP_PKEY_CTX *c = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, NULL);
  if (!c) return 0;
  size_t outlen = 32; int ok = 0;
  if (EVP_PKEY_derive_init(c) == 1 &&
      EVP_PKEY_CTX_set_hkdf_md(c, EVP_sha256()) == 1 &&
      EVP_PKEY_CTX_set1_hkdf_key(c, mk, 32) == 1 &&
      EVP_PKEY_CTX_set1_hkdf_salt(c, (const unsigned char *)tenant_id,
                                  (int)strlen(tenant_id)) == 1 &&
      EVP_PKEY_CTX_add1_hkdf_info(c,
        (const unsigned char *)"JapanOSINT.tenant_secrets.v1", 28) == 1 &&
      EVP_PKEY_derive(c, out, &outlen) == 1 && outlen == 32)
    ok = 1;
  EVP_PKEY_CTX_free(c);
  return ok;
}
/* blob = [12 nonce][16 tag][ct]. Returns malloc'd blob, sets *blen. */
static unsigned char *secret_encrypt(const char *tid, const char *pt, int *blen) {
  unsigned char key[32]; if (!derive_key(tid, key)) return NULL;
  /* RAND_bytes CAN fail (no entropy source, a FIPS provider in an error state)
   * and returns 0 without necessarily filling the buffer. Ignoring that left
   * the AES-GCM nonce as whatever was on the stack — and a repeated GCM nonce
   * under one key is not a degraded mode, it is a break: it leaks the XOR of
   * the two plaintexts and lets an attacker forge the authentication tag. The
   * data being protected here is tenant API keys, so the only safe response to
   * a failed draw is to refuse to encrypt. */
  unsigned char nonce[12];
  if (RAND_bytes(nonce, 12) != 1) {
    OPENSSL_cleanse(key, sizeof key);
    return NULL;
  }
  int ptl = (int)strlen(pt);
  unsigned char *blob = malloc(12 + 16 + ptl + 16);
  if (!blob) { OPENSSL_cleanse(key, sizeof key); return NULL; }
  memcpy(blob, nonce, 12);
  EVP_CIPHER_CTX *x = EVP_CIPHER_CTX_new();
  int len, ok = 0;
  if (EVP_EncryptInit_ex(x, EVP_aes_256_gcm(), NULL, key, nonce) == 1) {
    int ctl = 0;
    if (EVP_EncryptUpdate(x, blob+28, &len, (const unsigned char *)pt, ptl)==1) {
      ctl = len;
      if (EVP_EncryptFinal_ex(x, blob+28+ctl, &len) == 1) {
        ctl += len;
        if (EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_GCM_GET_TAG, 16, blob+12) == 1) {
          *blen = 28 + ctl; ok = 1;
        }
      }
    }
  }
  EVP_CIPHER_CTX_free(x);
  OPENSSL_cleanse(key, sizeof key);   /* don't leave the derived key on the stack */
  if (!ok) { free(blob); return NULL; }
  return blob;
}
static char *secret_decrypt(const char *tid, const unsigned char *blob, int bl) {
  if (bl < 28) return NULL;
  unsigned char key[32]; if (!derive_key(tid, key)) return NULL;
  int ctl = bl - 28;
  char *pt = malloc(ctl + 1);
  /* Unchecked malloc used to hand EVP_DecryptUpdate a NULL output buffer on
   * OOM. This path decrypts a tenant's stored API key on every reveal/use, so
   * a failed allocation must fail the decrypt, not crash the request thread. */
  if (!pt) { OPENSSL_cleanse(key, sizeof key); return NULL; }
  EVP_CIPHER_CTX *x = EVP_CIPHER_CTX_new();
  int len, ok = 0;
  if (EVP_DecryptInit_ex(x, EVP_aes_256_gcm(), NULL, key, blob) == 1) {
    int pl = 0;
    if (EVP_DecryptUpdate(x, (unsigned char *)pt, &len, blob+28, ctl) == 1) {
      pl = len;
      EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_GCM_SET_TAG, 16, (void *)(blob+12));
      if (EVP_DecryptFinal_ex(x, (unsigned char *)pt+pl, &len) == 1) {
        pl += len; pt[pl] = 0; ok = 1;
      }
    }
  }
  EVP_CIPHER_CTX_free(x);
  /* secret_encrypt() cleanses its derived key before every return; this
   * function returned without doing so on any path, leaving the tenant's
   * derived AES key sitting in this frame's stack slot after return. */
  OPENSSL_cleanse(key, sizeof key);
  if (!ok) { free(pt); return NULL; }
  return pt;
}

/* tenants.key_write_policy / key_write_member_id */
static void key_policy(db_handle *db, const char *tid, char pol[32], char mid[64]) {
  snprintf(pol, 32, "owner_only"); mid[0] = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT key_write_policy,key_write_member_id FROM tenants WHERE id=?1",
        -1,&s,NULL)==SQLITE_OK) {
    sqlite3_bind_text(s,1,tid,-1,SQLITE_TRANSIENT);
    if (sqlite3_step(s)==SQLITE_ROW) {
      if (sqlite3_column_type(s,0)!=SQLITE_NULL)
        snprintf(pol,32,"%s",(const char*)sqlite3_column_text(s,0));
      if (sqlite3_column_type(s,1)!=SQLITE_NULL)
        snprintf(mid,64,"%s",(const char*)sqlite3_column_text(s,1));
    }
  }
  sqlite3_finalize(s);
}
static int is_admin_role(const char *r) {
  return r && (strcmp(r,"owner")==0 || strcmp(r,"admin")==0);
}
static int can_manage(db_handle *db, const tenant_ctx *t) {
  if (is_admin_role(t->role)) return 1;
  char pol[32], mid[64]; key_policy(db, t->tenant_id, pol, mid);
  if (strcmp(pol,"all_members")==0) return 1;
  if (strcmp(pol,"selected_member")==0) return strcmp(t->user_id, mid)==0;
  return 0;
}

/* ── /api/keys (requirePlatformAdmin) ─────────────────────────────────── */
char *keysapi_platform(db_handle *db, const tenant_ctx *t, const char *method,
                       const char *name, const char *body, int *st) {
  (void)db;
  if (!is_admin_role(t->role)) return jerr(st,403,"Admin role required");
  cJSON *ov = overlay_read();

  if (!name[0]) {
    if (strcmp(method,"GET")!=0) { cJSON_Delete(ov); return jerr(st,404,"not_found"); }
    known_list k;
    if (known_load(&k)!=0) { cJSON_Delete(ov); return jerr(st,500,"credential_table_error"); }
    const char **N=k.N,**R=k.R; int n=k.n;
    cJSON *arr=cJSON_CreateArray();
    for (int i=0;i<n;i++){
      cJSON *m=cJSON_CreateObject();
      cJSON_AddStringToObject(m,"name",N[i]);
      cJSON_AddStringToObject(m,"role",R[i]);
      cJSON_AddBoolToObject(m,"set",env_set_trim(ov,N[i])?1:0);
      cJSON_AddBoolToObject(m,"hasOverlay",cJSON_HasObjectItem(ov,N[i])?1:0);
      cJSON_AddItemToArray(arr,m);
    }
    known_free(&k);
    cJSON_Delete(ov); return jstr(arr,st,200);
  }

  const char *role=NULL; int known=is_known(name,&role);
  if (known < 0) { cJSON_Delete(ov); return jerr(st,500,"credential_table_error"); }
  if (strcmp(method,"GET")==0) {
    if (!known) { cJSON_Delete(ov); return jerr(st,404,"Unknown key"); }
    const char *v=resolved_env(ov,name);
    cJSON *o=cJSON_CreateObject();
    cJSON_AddStringToObject(o,"name",name);
    cJSON_AddItemToObject(o,"value", (v&&*v)?cJSON_CreateString(v):cJSON_CreateNull());
    cJSON_Delete(ov); return jstr(o,st,200);
  }
  if (strcmp(method,"PUT")==0) {
    if (!known) { cJSON_Delete(ov); return jerr(st,400,"Unknown key"); }
    cJSON *jb = (body&&*body)?cJSON_Parse(body):NULL;
    cJSON *jv = jb?cJSON_GetObjectItem(jb,"value"):NULL;
    const char *val = (jv&&cJSON_IsString(jv))?jv->valuestring:"";
    /* SEC_CONTACT is sent in a User-Agent header: refuse a value SEC would
     * 403 (no address) or that could inject a header (CR/LF), here, at set
     * time, rather than discovering it as a failed run. */
    if (val[0] && strcmp(name,"SEC_CONTACT")==0) {
      const char *why=NULL;
      if (http_contact_check(val,&why)!=0) {
        char m[200]; snprintf(m,sizeof m,"Invalid SEC_CONTACT: %s",why?why:"rejected");
        if (jb) cJSON_Delete(jb);
        cJSON_Delete(ov); return jerr(st,400,m);
      }
    }
    int had_overlay = cJSON_HasObjectItem(ov,name);
    cJSON_DeleteItemFromObject(ov,name);          /* clear */
    if (val[0]) cJSON_AddStringToObject(ov,name,val);  /* set when non-empty */
    if (overlay_write(ov) != 0) {
      if (jb) cJSON_Delete(jb);
      cJSON_Delete(ov);
      return jerr(st,500,"key_store_write_failed");
    }
    /* Collectors see the overlay only through the process environment
     * (keysapi_apply_overlay_env, at boot). Mirror a PUT there too so a key
     * set from the Keys screen takes effect without a restart; clearing an
     * overlay value unsets only a value that came from the overlay. */
    if (val[0]) setenv(name,val,1);
    else if (had_overlay) unsetenv(name);
    if (jb) cJSON_Delete(jb);
    cJSON *o=cJSON_CreateObject();
    cJSON_AddStringToObject(o,"name",name);
    cJSON_AddStringToObject(o,"role",role);
    cJSON_AddBoolToObject(o,"set",env_set_trim(ov,name)?1:0);
    cJSON_AddBoolToObject(o,"hasOverlay",cJSON_HasObjectItem(ov,name)?1:0);
    cJSON_Delete(ov); return jstr(o,st,200);
  }
  cJSON_Delete(ov); return jerr(st,404,"not_found");
}

/* ── /api/tenant-keys ─────────────────────────────────────────────────── */
static int tenant_has_secret(db_handle *db,const char*tid,const char*name){
  sqlite3_stmt *s; int has=0;
  if (sqlite3_prepare_v2(db->h,
    "SELECT 1 FROM tenant_secrets WHERE tenant_id=?1 AND key_name=?2",
    -1,&s,NULL)==SQLITE_OK){
    sqlite3_bind_text(s,1,tid,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(s,2,name,-1,SQLITE_TRANSIENT);
    has=sqlite3_step(s)==SQLITE_ROW;
  }
  sqlite3_finalize(s); return has;
}

char *keysapi_tenant(db_handle *db, const tenant_ctx *t, const char *method,
                     const char *seg, const char *body, int *st) {
  cJSON *ov = overlay_read();

  if (!seg[0]) {                                   /* GET / */
    if (strcmp(method,"GET")!=0){cJSON_Delete(ov);return jerr(st,404,"not_found");}
    known_list k;
    if (known_load(&k)!=0) { cJSON_Delete(ov); return jerr(st,500,"credential_table_error"); }
    const char **N=k.N,**R=k.R; int n=k.n;
    cJSON *items=cJSON_CreateArray();
    for (int i=0;i<n;i++){
      int byok=tenant_has_secret(db,t->tenant_id,N[i]);
      const char *src=NULL;
      if (byok) src="tenant";
      else if (env_set_trim(ov,N[i])) src="platform";
      cJSON *m=cJSON_CreateObject();
      cJSON_AddStringToObject(m,"name",N[i]);
      cJSON_AddStringToObject(m,"role",R[i]);
      cJSON_AddBoolToObject(m,"byok",byok);
      cJSON_AddBoolToObject(m,"set",src!=NULL);
      cJSON_AddItemToObject(m,"source",src?cJSON_CreateString(src):cJSON_CreateNull());
      cJSON_AddItemToArray(items,m);
    }
    known_free(&k);
    char pol[32],mid[64]; key_policy(db,t->tenant_id,pol,mid);
    cJSON *o=cJSON_CreateObject();
    cJSON_AddItemToObject(o,"items",items);
    cJSON_AddBoolToObject(o,"canManage",can_manage(db,t)?1:0);
    cJSON_AddStringToObject(o,"policy",pol);
    cJSON_AddItemToObject(o,"policyMemberId",mid[0]?cJSON_CreateString(mid):cJSON_CreateNull());
    cJSON_Delete(ov); return jstr(o,st,200);
  }

  if (strcmp(seg,"policy")==0) {
    cJSON_Delete(ov);
    if (strcmp(method,"GET")==0) {
      char pol[32],mid[64]; key_policy(db,t->tenant_id,pol,mid);
      cJSON *mem=cJSON_CreateArray();
      sqlite3_stmt *s;
      if (sqlite3_prepare_v2(db->h,
        "SELECT u.id,u.email,m.role FROM memberships m JOIN users u "
        "ON u.id=m.user_id WHERE m.tenant_id=?1 ORDER BY m.created_at ASC",
        -1,&s,NULL)==SQLITE_OK){
        sqlite3_bind_text(s,1,t->tenant_id,-1,SQLITE_TRANSIENT);
        while(sqlite3_step(s)==SQLITE_ROW){
          cJSON *r=cJSON_CreateObject();
          cJSON_AddStringToObject(r,"id",(const char*)sqlite3_column_text(s,0));
          cJSON_AddStringToObject(r,"email",(const char*)sqlite3_column_text(s,1));
          cJSON_AddStringToObject(r,"role",(const char*)sqlite3_column_text(s,2));
          cJSON_AddItemToArray(mem,r);
        }
      }
      sqlite3_finalize(s);
      cJSON *o=cJSON_CreateObject();
      cJSON_AddStringToObject(o,"policy",pol);
      cJSON_AddItemToObject(o,"memberId",mid[0]?cJSON_CreateString(mid):cJSON_CreateNull());
      cJSON_AddItemToObject(o,"members",mem);
      return jstr(o,st,200);
    }
    if (strcmp(method,"PUT")==0) {
      if (strcmp(t->role,"owner")!=0)
        return jerr(st,403,"Only the workspace owner can change this policy");
      cJSON *jb=(body&&*body)?cJSON_Parse(body):NULL;
      cJSON *jp=jb?cJSON_GetObjectItem(jb,"policy"):NULL;
      const char *pol=(jp&&cJSON_IsString(jp))?jp->valuestring:"";
      if (strcmp(pol,"owner_only")&&strcmp(pol,"selected_member")&&strcmp(pol,"all_members")){
        if(jb)cJSON_Delete(jb);
        return jerr(st,400,"Invalid policy");
      }
      char mid[64]={0};
      if (strcmp(pol,"selected_member")==0){
        cJSON *jm=jb?cJSON_GetObjectItem(jb,"memberId"):NULL;
        const char *m=(jm&&cJSON_IsString(jm))?jm->valuestring:NULL;
        int ok=0;
        if (m&&*m){
          sqlite3_stmt *s;
          if (sqlite3_prepare_v2(db->h,
            "SELECT 1 FROM memberships WHERE tenant_id=?1 AND user_id=?2",
            -1,&s,NULL)==SQLITE_OK){
            sqlite3_bind_text(s,1,t->tenant_id,-1,SQLITE_TRANSIENT);
            sqlite3_bind_text(s,2,m,-1,SQLITE_TRANSIENT);
            ok=sqlite3_step(s)==SQLITE_ROW;
          }
          sqlite3_finalize(s);
        }
        if (!ok){ if(jb)cJSON_Delete(jb);
          return jerr(st,400,"memberId must be a member of this workspace"); }
        snprintf(mid,sizeof mid,"%s",m);
      }
      sqlite3_stmt *s;
      sqlite3_prepare_v2(db->h,
        "UPDATE tenants SET key_write_policy=?1,key_write_member_id=?2 WHERE id=?3",
        -1,&s,NULL);
      sqlite3_bind_text(s,1,pol,-1,SQLITE_TRANSIENT);
      if (mid[0]) sqlite3_bind_text(s,2,mid,-1,SQLITE_TRANSIENT);
      else sqlite3_bind_null(s,2);
      sqlite3_bind_text(s,3,t->tenant_id,-1,SQLITE_TRANSIENT);
      sqlite3_step(s); sqlite3_finalize(s);
      /* Who may touch this workspace's credentials is itself a security
       * decision, so the change is on the record. */
      { cJSON *ap=cJSON_CreateObject();
        cJSON_AddStringToObject(ap,"policy",pol);
        if (mid[0]) cJSON_AddStringToObject(ap,"memberId",mid);
        char *apj=cJSON_PrintUnformatted(ap); cJSON_Delete(ap);
        audit_write(db,t->tenant_id,t->user_id,"tenant_key.policy",NULL,apj);
        free(apj); }
      cJSON *o=cJSON_CreateObject();
      cJSON_AddStringToObject(o,"policy",pol);
      cJSON_AddItemToObject(o,"memberId",mid[0]?cJSON_CreateString(mid):cJSON_CreateNull());
      if(jb)cJSON_Delete(jb);
      return jstr(o,st,200);
    }
    return jerr(st,404,"not_found");
  }

  /* /:name */
  const char *role=NULL; int known=is_known(seg,&role);
  if (known < 0) { cJSON_Delete(ov); return jerr(st,500,"credential_table_error"); }
  if (strcmp(method,"GET")==0) {
    cJSON_Delete(ov);
    if (!known) return jerr(st,404,"Unknown key");
    /* Plaintext reveal is NOT the same permission as "may manage keys".
     * can_manage() is true for EVERY member under the all_members policy, so
     * this route handed a viewer every third-party credential the workspace
     * stores — the write policy was being reused as a read policy. Reveal now
     * needs owner/admin (the collection listing above still shows every member
     * which keys are set, which is what the settings screen actually needs),
     * and httpd.c additionally puts the platform-operator gate in front of
     * this exact route, mirroring the breach-reveal path. */
    if (!is_admin_role(t->role))
      return jerr(st,403,"Only a workspace owner or admin can reveal a key");
    char *val=NULL;
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(db->h,
      "SELECT encrypted_value FROM tenant_secrets WHERE tenant_id=?1 AND key_name=?2",
      -1,&s,NULL)==SQLITE_OK){
      sqlite3_bind_text(s,1,t->tenant_id,-1,SQLITE_TRANSIENT);
      sqlite3_bind_text(s,2,seg,-1,SQLITE_TRANSIENT);
      if (sqlite3_step(s)==SQLITE_ROW && sqlite3_column_type(s,0)==SQLITE_BLOB){
        const unsigned char *bl=sqlite3_column_blob(s,0);
        int n=sqlite3_column_bytes(s,0);
        val=secret_decrypt(t->tenant_id,bl,n);
      }
    }
    sqlite3_finalize(s);
    /* Audited whether or not a value came back: an attempt to read a secret is
     * the interesting event, and this file previously wrote no audit rows at
     * all. The key NAME is recorded; the value obviously is not. */
    { cJSON *ap=cJSON_CreateObject();
      cJSON_AddBoolToObject(ap,"revealed",val?1:0);
      char *apj=cJSON_PrintUnformatted(ap); cJSON_Delete(ap);
      audit_write(db,t->tenant_id,t->user_id,"tenant_key.reveal",seg,apj);
      free(apj); }
    cJSON *o=cJSON_CreateObject();
    cJSON_AddStringToObject(o,"name",seg);
    cJSON_AddItemToObject(o,"value",val?cJSON_CreateString(val):cJSON_CreateNull());
    free(val);
    return jstr(o,st,200);
  }
  if (strcmp(method,"PUT")==0) {
    if (!known){cJSON_Delete(ov);return jerr(st,400,"Unknown key");}
    if (!can_manage(db,t)){cJSON_Delete(ov);
      return jerr(st,403,"Not permitted to edit this workspace's keys");}
    cJSON *jb=(body&&*body)?cJSON_Parse(body):NULL;
    cJSON *jv=jb?cJSON_GetObjectItem(jb,"value"):NULL;
    const char *val=(jv&&cJSON_IsString(jv))?jv->valuestring:"";
    sqlite3_stmt *s = NULL;
    int wrote = 0;   /* answering "set"/"cleared" and auditing it needs the write to have happened */
    if (val[0]==0) {
      if (sqlite3_prepare_v2(db->h,
        "DELETE FROM tenant_secrets WHERE tenant_id=?1 AND key_name=?2",-1,&s,NULL)==SQLITE_OK) {
        sqlite3_bind_text(s,1,t->tenant_id,-1,SQLITE_TRANSIENT);
        sqlite3_bind_text(s,2,seg,-1,SQLITE_TRANSIENT);
        wrote = sqlite3_step(s)==SQLITE_DONE;
      }
      sqlite3_finalize(s);
    } else {
      int bl=0; unsigned char *blob=secret_encrypt(t->tenant_id,val,&bl);
      if (!blob){ if(jb)cJSON_Delete(jb); cJSON_Delete(ov);
        return jerr(st,500,"Failed to write key"); }
      if (sqlite3_prepare_v2(db->h,
        "INSERT INTO tenant_secrets (tenant_id,key_name,encrypted_value,"
        "fallback_to_platform,created_by) VALUES (?1,?2,?3,1,?4) "
        "ON CONFLICT(tenant_id,key_name) DO UPDATE SET "
        "encrypted_value=excluded.encrypted_value,"
        "fallback_to_platform=excluded.fallback_to_platform,last_used_at=NULL",
        -1,&s,NULL)==SQLITE_OK) {
        sqlite3_bind_text(s,1,t->tenant_id,-1,SQLITE_TRANSIENT);
        sqlite3_bind_text(s,2,seg,-1,SQLITE_TRANSIENT);
        sqlite3_bind_blob(s,3,blob,bl,SQLITE_TRANSIENT);
        sqlite3_bind_text(s,4,t->user_id,-1,SQLITE_TRANSIENT);
        wrote = sqlite3_step(s)==SQLITE_DONE;
      }
      sqlite3_finalize(s);
      free(blob);
    }
    if (!wrote) { if(jb)cJSON_Delete(jb); cJSON_Delete(ov);
      return jerr(st,503,"The key was not saved (the database was busy); try again"); }
    int byok = val[0]!=0;
    int platform = env_set_trim(ov,seg);
    audit_write(db,t->tenant_id,t->user_id,
                byok ? "tenant_key.set" : "tenant_key.clear", seg, NULL);
    cJSON *o=cJSON_CreateObject();
    cJSON_AddStringToObject(o,"name",seg);
    cJSON_AddBoolToObject(o,"byok",byok);
    cJSON_AddBoolToObject(o,"set",byok||platform);
    cJSON_AddItemToObject(o,"source",
      byok?cJSON_CreateString("tenant"):platform?cJSON_CreateString("platform"):cJSON_CreateNull());
    if(jb)cJSON_Delete(jb);
    cJSON_Delete(ov);
    return jstr(o,st,200);
  }
  cJSON_Delete(ov); return jerr(st,404,"not_found");
}

/* ── a workspace's key for its pivots (see keysapi.h) ────────────────────── */
char *keysapi_tenant_secret(db_handle *db, const char *tenant_id,
                            const char *name) {
  if (!db || !db->h || !tenant_id || !*tenant_id || !name || !*name) return NULL;
  /* The shared corpus pseudo-tenant and the operator chain own no workspace
   * keys: a run attributed to them is the platform's, which uses the env. */
  if (!strcmp(tenant_id, "legacy") || !strcmp(tenant_id, "platform")) return NULL;
  /* Only a KNOWN CREDENTIAL name resolves (2026-11-16). A hand-written
   * collector's every jo_getenv() — configuration included — now asks this
   * function first during a workspace's pivot (core/osint_dispatch.c), so a
   * row in tenant_secrets under a configuration name (JO_HTTP_BLOCK_PRIVATE,
   * say) must never be able to answer. The save path already refuses unknown
   * names; this holds even for a row written another way. */
  if (is_known(name, NULL) != 1) return NULL;
  sqlite3_stmt *s;
  char *val = NULL;
  if (sqlite3_prepare_v2(db->h,
        "SELECT encrypted_value FROM tenant_secrets WHERE tenant_id=?1 AND key_name=?2",
        -1, &s, NULL) != SQLITE_OK) return NULL;
  sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, name, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_type(s, 0) == SQLITE_BLOB)
    val = secret_decrypt(tenant_id, sqlite3_column_blob(s, 0),
                         sqlite3_column_bytes(s, 0));
  sqlite3_finalize(s);
  if (!val) return NULL;
  /* The scrub sink matches the key's exact bytes in what a collector stores;
   * a key this short would match ordinary text and redact real data (intel.c
   * draws the same line at 12 for env values it only GUESSES are secrets).
   * Such a value is not used — the run falls back to the environment, and the
   * log says so rather than silently ignoring the workspace's setting. */
  if (strlen(val) < KEYSAPI_PIVOT_KEY_MIN) {
    fprintf(stderr, "[keys] workspace %s: stored %s is shorter than %d "
                    "characters — not used for pivots, environment used\n",
            tenant_id, name, KEYSAPI_PIVOT_KEY_MIN);
    OPENSSL_cleanse(val, strlen(val));
    free(val);
    return NULL;
  }
  if (sqlite3_prepare_v2(db->h,
        "UPDATE tenant_secrets SET last_used_at=datetime('now') "
        "WHERE tenant_id=?1 AND key_name=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_step(s);
    sqlite3_finalize(s);
  }
  return val;
}

/* Every occurrence of w->secret in v replaced, malloc'd; NULL when v holds
 * none (the common case: one memmem-equivalent scan per field). */
static char *scrub_str(const keysapi_scrub_sink *w, const char *v) {
  if (!v || !*v || !strstr(v, w->secret)) return NULL;
  static const char RED[] = "[redacted]";
  size_t n = 0, kl = w->secret_len;
  for (const char *p = strstr(v, w->secret); p; p = strstr(p + kl, w->secret)) n++;
  char *o = malloc(strlen(v) - n * kl + n * (sizeof RED - 1) + 1), *d = o;
  if (!o) return NULL;
  const char *r = v;
  for (const char *p = strstr(r, w->secret); p; p = strstr(r, w->secret)) {
    memcpy(d, r, (size_t)(p - r)); d += p - r;
    memcpy(d, RED, sizeof RED - 1); d += sizeof RED - 1;
    r = p + kl;
  }
  strcpy(d, r);
  return o;
}

static int scrub_emit(intel_sink *self, const intel_item *it) {
  keysapi_scrub_sink *w = (keysapi_scrub_sink *)self->ctx;
  if (!w->secret_len) return w->inner->emit(w->inner, it);
  intel_item c = *it;
  const char **f[] = { &c.uid, &c.remote_key, &c.title, &c.body, &c.summary,
                       &c.link, &c.author, &c.lang, &c.published_at,
                       &c.geometry_geojson, &c.record_type, &c.sub_source_id,
                       &c.properties_json, &c.tags_json };
  enum { NF = (int)(sizeof f / sizeof f[0]) };
  char *own[NF] = {0};
  int any = 0;
  for (int i = 0; i < NF; i++) {
    own[i] = scrub_str(w, *f[i]);
    if (own[i]) { *f[i] = own[i]; any = 1; }
  }
  /* A field that holds the key and could not be scrubbed (allocation
   * failure) must not be written as-is: refuse the item, as a failed write. */
  int leak = 0;
  for (int i = 0; i < NF; i++)
    if (!own[i] && *f[i] && strstr(*f[i], w->secret)) leak = 1;
  int rc = leak ? -1 : w->inner->emit(w->inner, any ? &c : it);
  for (int i = 0; i < NF; i++) free(own[i]);
  return rc;
}

void keysapi_scrub_sink_init(keysapi_scrub_sink *w, intel_sink *inner,
                             const char *secret) {
  w->inner = inner;
  w->secret = secret ? secret : "";
  w->secret_len = secret ? strlen(secret) : 0;
  w->base.ctx = w;
  w->base.emit = scrub_emit;
}

/* ── /admin/break-glass/login (breakGlass.js) ─────────────────────────── */
static int base32_decode(const char *s, unsigned char *out, int cap) {
  int val=0,bits=0,o=0;
  for (const char *p=s; *p; p++) {
    if (*p=='='||isspace((unsigned char)*p)) continue;
    char ch=*p; if (ch>='a'&&ch<='z') ch-=32;
    int idx;
    if (ch>='A'&&ch<='Z') idx=ch-'A';
    else if (ch>='2'&&ch<='7') idx=26+(ch-'2');
    else return -1;
    val=(val<<5)|idx; bits+=5;
    if (bits>=8){ bits-=8; if(o<cap) out[o++]=(unsigned char)((val>>bits)&0xFF); }
  }
  return o;
}
static void totp_at(const unsigned char *key,int klen,long step,char out[7]){
  unsigned char buf[8];
  for (int i=7;i>=0;i--){ buf[i]=(unsigned char)(step&0xFF); step>>=8; }
  unsigned char mac[20]; unsigned int ml=20;
  HMAC(EVP_sha1(),key,klen,buf,8,mac,&ml);
  int off=mac[ml-1]&0x0F;
  unsigned bin=((mac[off]&0x7F)<<24)|((mac[off+1]&0xFF)<<16)|
               ((mac[off+2]&0xFF)<<8)|(mac[off+3]&0xFF);
  snprintf(out,7,"%06u",bin%1000000u);
}

char *keysapi_breakglass(db_handle *db, const char *body,
                         const char *ip, const char *ua, int *st) {
  const char *enabled=getenv("BREAK_GLASS_ENABLED");
  if (!enabled || strcmp(enabled,"1")!=0) return jerr(st,404,"Not found");
  const char *totp=getenv("ADMIN_TOTP_SECRET");
  const char *jwt=getenv("BREAK_GLASS_JWT_SECRET");
  const char *sup=getenv("SUPABASE_JWT_SECRET");
  if (!totp||!*totp||!jwt||!*jwt) return jerr(st,503,"Break-glass not configured");
  if (sup && *sup && strcmp(jwt,sup)==0)            /* secret-reuse guard */
    return jerr(st,503,"Break-glass not configured");

  cJSON *jb=(body&&*body)?cJSON_Parse(body):NULL;
  cJSON *jc=jb?cJSON_GetObjectItem(jb,"code"):NULL;
  char code[32]={0}; int ci=0;
  if (jc&&cJSON_IsString(jc))
    for (const char *p=jc->valuestring; *p && ci<31; p++)
      if (!isspace((unsigned char)*p)) code[ci++]=*p;
  int six = strlen(code)==6;
  for (int i=0;six&&i<6;i++) if (!isdigit((unsigned char)code[i])) six=0;
  if (!six){ if(jb)cJSON_Delete(jb); return jerr(st,400,"Six-digit TOTP code required"); }

  unsigned char key[128];
  int klen=base32_decode(totp,key,sizeof key);
  /* base32_decode returns -1 on the first character outside the alphabet, and
   * HMAC()'s key_len is an int that OpenSSL widens to size_t — so an
   * ADMIN_TOTP_SECRET containing 0/1/8/9/-/_ (a hex or URL-safe secret, or a
   * transcription slip) turned every unauthenticated break-glass POST into a
   * read of SIZE_MAX bytes from a 128-byte stack buffer. A secret we cannot
   * decode is a configuration failure, not a failed code. */
  if (klen<=0){ if(jb)cJSON_Delete(jb);
    return jerr(st,503,"Break-glass not configured"); }
  long now=(long)time(NULL), step=now/30;
  int valid=0;
  /* CRYPTO_memcmp, not strcmp: this compares an unauthenticated caller's code
   * against the real TOTP value for an admin-bypass login, and strcmp's
   * early-exit-on-first-mismatch is exactly the timing side channel
   * CRYPTO_memcmp exists to close (see auth.c's verify_hs256 for the same
   * reasoning against the JWT HMAC). Both sides are fixed 6-digit strings
   * validated above, so comparing 6 bytes is safe. */
  long matched_step=0;
  for (int d=-1; d<=1 && !valid; d++){ char e[7]; totp_at(key,klen,step+d,e);
    if (CRYPTO_memcmp(e,code,6)==0) { valid=1; matched_step=step+d; } }
  /* A TOTP code is single-use (RFC 6238 §5.2): remember the newest step ever
   * accepted and refuse that step or any older one, so a code that was
   * shoulder-surfed or logged is not a reusable 90 s operator login. The
   * ±1-step window still tolerates clock skew; it just cannot be replayed. */
  if (valid) {
    static pthread_mutex_t bg_mu = PTHREAD_MUTEX_INITIALIZER;
    static long bg_last_step = 0;
    pthread_mutex_lock(&bg_mu);
    if (matched_step <= bg_last_step) valid = 0;
    else bg_last_step = matched_step;
    pthread_mutex_unlock(&bg_mu);
  }

  /* Audit every attempt, through the chained writer under the 'platform'
   * tenant. This was a raw INSERT that left the chain columns NULL — the one
   * login that bypasses the IdP was the one event kept out of the chain. Its
   * RAND_bytes return was also unchecked; audit_write_ex() has the fallback. */
  audit_write_ex(db, "platform", NULL,
                 valid ? "break_glass.login.ok" : "break_glass.login.denied",
                 NULL, "{}", ip, ua);

  if (!valid){ if(jb)cJSON_Delete(jb); return jerr(st,401,"Invalid TOTP"); }

  /* HS256 JWT, BREAK_GLASS_TTL_SEC, platform admin scope. auth.c verifies
   * exactly these claims (bg_claims_ok) — change them together. */
  cJSON *hd=cJSON_CreateObject();
  cJSON_AddStringToObject(hd,"alg","HS256"); cJSON_AddStringToObject(hd,"typ","JWT");
  char *hj=cJSON_PrintUnformatted(hd); cJSON_Delete(hd);
  cJSON *pl=cJSON_CreateObject();
  cJSON_AddStringToObject(pl,"sub","break-glass-admin");
  cJSON_AddStringToObject(pl,"email","break-glass@local");
  cJSON_AddStringToObject(pl,"role","service_role");
  cJSON_AddStringToObject(pl,"tenant_id","platform");
  cJSON_AddBoolToObject(pl,"break_glass",1);
  cJSON_AddNumberToObject(pl,"iat",(double)now);
  cJSON_AddNumberToObject(pl,"exp",(double)(now+BREAK_GLASS_TTL_SEC));
  char *pj=cJSON_PrintUnformatted(pl); cJSON_Delete(pl);
  char *h64=jo_b64url_encode((unsigned char*)hj, strlen(hj));
  char *p64=jo_b64url_encode((unsigned char*)pj, strlen(pj));
  char si[4096]; snprintf(si,sizeof si,"%s.%s",h64,p64);
  unsigned char mac[32]; unsigned int ml=32;
  HMAC(EVP_sha256(),jwt,(int)strlen(jwt),(unsigned char*)si,strlen(si),mac,&ml);
  char *s64=jo_b64url_encode(mac, 32);
  char tok[4608]; snprintf(tok,sizeof tok,"%s.%s.%s",h64,p64,s64);
  free(hj);free(pj);free(h64);free(p64);free(s64);
  if(jb)cJSON_Delete(jb);
  cJSON *o=cJSON_CreateObject();
  cJSON_AddStringToObject(o,"token",tok);
  cJSON_AddNumberToObject(o,"expires_in",BREAK_GLASS_TTL_SEC);
  return jstr(o,st,200);
}

/* Push every overlay key into the process environment at boot.
 *
 * THIS IS THE LINE THAT MADE THE FEATURE WORK. `PUT /api/keys/:name` writes
 * data/api-keys.json, and resolved_env() below reads it back — so /api/keys and
 * /api/status happily reported `set: true` for a key the collectors could never
 * see. Collectors resolve through jo_env() -> jo_getenv(), which falls back to
 * the process environment (lib/joenv.c), and main.c only ever loaded .env. A user could type a Shodan
 * key into the app, watch the dashboard confirm it, and watch the collector log
 * "gated (no SHODAN_API_KEY)" on the next tick, with nothing anywhere
 * reconciling the two.
 *
 * PRECEDENCE. overwrite=0, and main.c calls this BEFORE load_dotenv(), so:
 *     real shell export  >  api-keys.json  >  .env
 * The middle term matches resolved_env()'s "overlay wins, else env". The first
 * term is a deliberate divergence: an operator who exports a value explicitly
 * is making a stronger statement than a file, and silently overriding that
 * would be its own trap. lib/threatintel.h recorded this overlay as a known
 * deferral; it is no longer deferred. */
void keysapi_apply_overlay_env(void) {
  cJSON *ov = overlay_read();
  int n = 0;
  for (cJSON *m = ov->child; m; m = m->next)
    if (m->string && cJSON_IsString(m) && m->valuestring[0]) {
      setenv(m->string, m->valuestring, 0);
      n++;
    }
  cJSON_Delete(ov);
  if (n) fprintf(stderr, "[keys] applied %d key(s) from data/api-keys.json\n", n);
}
