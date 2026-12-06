/* test_modelsapi.c — the admin panel's model picker (core/modelsapi.c).
 *
 * Holds:
 *   - without the launcher's three variables the list still answers and says
 *     why nothing can be switched; a switch is refused 503;
 *   - the list is every .gguf in the directory (not hidden files, not other
 *     extensions), with sizes and which role runs which file;
 *   - a role other than main/suggest, a name with a path in it, a file that
 *     is not there, and the embedding model's file are each refused, and
 *     nothing is started;
 *   - a valid choice is written to .choice-<role>, the switch script is run as
 *     `switch-<role>` WITHOUT LLAMA_MODEL in its environment (the choice file
 *     must be what the launcher reads), and the outcome it reports — loaded or
 *     failed, with its reason — is what the list then says;
 *   - choosing the model that is already running starts nothing;
 *   - a second switch while one is running is refused 409. */
#include "../../core/modelsapi.h"
#include "../../third_party/cJSON.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[256], g_state[256], g_script[300];

static void put(const char *dir, const char *name, const char *text) {
  char p[600];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "w");
  assert(f);
  fputs(text, f);
  fclose(f);
}

static char *slurp(const char *dir, const char *name) {
  static char buf[512];
  char p[600];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  buf[0] = 0;
  FILE *f = fopen(p, "r");
  if (!f) return buf;
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  buf[strcspn(buf, "\r\n")] = 0;
  return buf;
}

static cJSON *list(void) {
  char *s = modelsapi_list();
  assert(s);
  cJSON *j = cJSON_Parse(s);
  assert(j);
  free(s);
  return j;
}

static const char *sw_state(cJSON *j) {
  return cJSON_GetObjectItem(cJSON_GetObjectItem(j, "switch"), "state")->valuestring;
}

/* The switch runs detached; wait (up to 10 s) for it to leave "switching". */
static cJSON *settled(void) {
  for (int i = 0; i < 100; i++) {
    cJSON *j = list();
    if (strcmp(sw_state(j), "switching") != 0) return j;
    cJSON_Delete(j);
    usleep(100 * 1000);
  }
  assert(!"the switch never finished");
  return NULL;
}

static int refused(const char *role, const char *model, int want, const char *code) {
  int st = 0, started = 9;
  char *b = modelsapi_switch(role, model, &st, &started);
  assert(b && st == want && started == 0);
  int ok = strstr(b, code) != NULL;
  free(b);
  return ok;
}

int main(void) {
  unsetenv("JO_MODELS_DIR");
  unsetenv("JO_MODEL_STATE_DIR");
  unsetenv("JO_MODEL_SWITCH_CMD");
  cJSON *j = list();
  assert(cJSON_IsFalse(cJSON_GetObjectItem(j, "switchable")));
  assert(cJSON_GetObjectItem(j, "reason"));
  cJSON_Delete(j);
  assert(refused("main", "a.gguf", 503, "not_switchable"));
  printf("  not started by the launcher: listed as not switchable, switch 503: ok\n");

  const char *tmp = getenv("TMPDIR");
  snprintf(g_dir, sizeof g_dir, "%s/jo-models-%d", tmp && *tmp ? tmp : "/tmp", (int)getpid());
  snprintf(g_state, sizeof g_state, "%s/state", g_dir);
  snprintf(g_script, sizeof g_script, "%s/switch.sh", g_dir);
  assert(mkdir(g_dir, 0755) == 0 && mkdir(g_state, 0755) == 0);
  put(g_dir, "big.gguf", "0123456789");
  put(g_dir, "small.gguf", "0123");
  put(g_dir, "embed.gguf", "01");
  put(g_dir, "notes.txt", "x");
  put(g_dir, ".hidden.gguf", "x");
  put(g_state, "model-main.active", "big.gguf\n");
  put(g_state, "model-suggest.active", "small.gguf\n");
  put(g_state, "model-embed.active", "embed.gguf\n");
  /* Stands in for `launch.sh switch-<role>`: records how it was called, then
   * reports the way cmd_switch does. */
  put(g_dir, "switch.sh",
      "echo \"$1 LLAMA_MODEL=${LLAMA_MODEL:-unset}\" > \"$JO_MODEL_STATE_DIR/ran\"\n"
      "sleep 0.3\n"
      "if [ -f \"$JO_MODEL_STATE_DIR/fail\" ]; then\n"
      "  echo 'failed: x did not load; big.gguf is running again' > \"$JO_MODEL_STATE_DIR/model-switch.status\"; exit 1; fi\n"
      "r=${1#switch-}\n"
      "cp \"$JO_MODELS_DIR/.choice-$r\" \"$JO_MODEL_STATE_DIR/model-$r.active\"\n"
      "echo ok > \"$JO_MODEL_STATE_DIR/model-switch.status\"\n");
  setenv("JO_MODELS_DIR", g_dir, 1);
  setenv("JO_MODEL_STATE_DIR", g_state, 1);
  setenv("JO_MODEL_SWITCH_CMD", g_script, 1);
  setenv("LLAMA_MODEL", "/somewhere/else.gguf", 1);

  j = list();
  assert(cJSON_IsTrue(cJSON_GetObjectItem(j, "switchable")));
  cJSON *models = cJSON_GetObjectItem(j, "models");
  assert(cJSON_GetArraySize(models) == 3);
  cJSON *m0 = cJSON_GetArrayItem(models, 0);
  assert(!strcmp(cJSON_GetObjectItem(m0, "file")->valuestring, "big.gguf"));
  assert(cJSON_GetObjectItem(m0, "size_bytes")->valuedouble == 10);
  assert(!strcmp(cJSON_GetArrayItem(cJSON_GetObjectItem(m0, "used_by"), 0)->valuestring, "main"));
  cJSON *roles = cJSON_GetObjectItem(j, "roles");
  assert(cJSON_GetArraySize(roles) == 3);
  cJSON *embed = cJSON_GetArrayItem(roles, 2);
  assert(!strcmp(cJSON_GetObjectItem(embed, "role")->valuestring, "embed"));
  assert(cJSON_IsFalse(cJSON_GetObjectItem(embed, "switchable")));
  assert(cJSON_GetObjectItem(embed, "locked_reason"));
  assert(!strcmp(sw_state(j), "idle"));
  cJSON_Delete(j);
  printf("  list: 3 .gguf files, sizes, roles, embedding locked: ok\n");

  assert(refused("embed", "small.gguf", 400, "bad_role"));
  assert(refused("main", "../switch.sh", 400, "bad_model"));
  assert(refused("main", "notes.txt", 400, "bad_model"));
  assert(refused("main", ".hidden.gguf", 400, "bad_model"));
  assert(refused("main", "", 400, "bad_model"));
  assert(refused("main", "gone.gguf", 404, "model_not_found"));
  assert(refused("main", "embed.gguf", 409, "embedding_model"));
  assert(access(g_script, F_OK) == 0 && slurp(g_state, "ran")[0] == 0);
  assert(slurp(g_dir, ".choice-main")[0] == 0);
  printf("  refusals: role, path, extension, missing file, embedding file: ok\n");

  int st = 0, started = 0;
  char *b = modelsapi_switch("main", "small.gguf", &st, &started);
  assert(b && st == 202 && started == 1);
  assert(strstr(b, "\"switching\""));
  free(b);
  assert(!strcmp(slurp(g_dir, ".choice-main"), "small.gguf"));
  assert(refused("suggest", "big.gguf", 409, "switch_in_progress"));
  j = settled();
  assert(!strcmp(sw_state(j), "idle"));
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(j, "roles"), 0),
                                     "active")->valuestring, "small.gguf"));
  cJSON_Delete(j);
  assert(!strcmp(slurp(g_state, "ran"), "switch-main LLAMA_MODEL=unset"));
  printf("  switch: choice saved, script run as switch-main without LLAMA_MODEL, "
         "second switch 409, then loaded: ok\n");

  put(g_state, "ran", "");
  b = modelsapi_switch("main", "small.gguf", &st, &started);
  assert(b && st == 200 && started == 0);
  free(b);
  assert(slurp(g_state, "ran")[0] == 0);
  printf("  the running model chosen again: 200, nothing started: ok\n");

  put(g_state, "fail", "1");
  b = modelsapi_switch("suggest", "big.gguf", &st, &started);
  assert(b && st == 202 && started == 1);
  free(b);
  j = settled();
  assert(!strcmp(sw_state(j), "failed"));
  assert(strstr(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "switch"), "detail")->valuestring,
                "running again"));
  cJSON_Delete(j);
  printf("  a model that does not load: failed, with the launcher's reason: ok\n");

  char cmd[400];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) { /* scratch; nothing depends on it */ }
  printf("test_modelsapi: all ok\n");
  return 0;
}
