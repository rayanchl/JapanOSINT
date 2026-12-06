#include "modelsapi.h"
#include "../third_party/cJSON.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

enum { SW_IDLE = 0, SW_SWITCHING, SW_FAILED };

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int state;
  char role[16], model[256], detail[400];
  time_t started, finished;
} g_sw;

static const char *env_or(const char *k) {
  const char *v = getenv(k);
  return (v && *v) ? v : NULL;
}

/* First line of dir/name, trimmed, into out. 0 when there is one. */
static int read_line(const char *dir, const char *name, char *out, size_t cap) {
  out[0] = 0;
  if (!dir) return -1;
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "r");
  if (!f) return -1;
  if (!fgets(out, (int)cap, f)) out[0] = 0;
  fclose(f);
  out[strcspn(out, "\r\n")] = 0;
  return out[0] ? 0 : -1;
}

/* A file name we are willing to hand to the launcher: no path, not hidden,
 * ends in .gguf. Everything else about it is checked by stat(). */
static int name_ok(const char *n) {
  size_t l = n ? strlen(n) : 0;
  if (l < 6 || l > 200 || n[0] == '.') return 0;
  if (strchr(n, '/') || strchr(n, '\\')) return 0;
  for (const char *p = n; *p; p++)
    if ((unsigned char)*p < 0x20) return 0;
  return strcmp(n + l - 5, ".gguf") == 0;
}

static long long file_size(const char *dir, const char *name) {
  char p[1024];
  struct stat sb;
  snprintf(p, sizeof p, "%s/%s", dir, name);
  if (stat(p, &sb) != 0 || !S_ISREG(sb.st_mode)) return -1;
  return (long long)sb.st_size;
}

static int switchable(const char **why) {
  if (!env_or("JO_MODELS_DIR") || !env_or("JO_MODEL_SWITCH_CMD") ||
      !env_or("JO_MODEL_STATE_DIR")) {
    if (why) *why = "this server was not started by launch.sh, which is what "
                    "restarts a model pod (JO_MODELS_DIR, JO_MODEL_SWITCH_CMD "
                    "and JO_MODEL_STATE_DIR are not set)";
    return 0;
  }
  return 1;
}

static void add_role(cJSON *roles, const char *role, const char *label,
                     const char *purpose, int can, const char *locked_why) {
  const char *state = env_or("JO_MODEL_STATE_DIR");
  const char *dir = env_or("JO_MODELS_DIR");
  char active[256], choice[256], nm[64];
  snprintf(nm, sizeof nm, "model-%s.active", role);
  read_line(state, nm, active, sizeof active);
  snprintf(nm, sizeof nm, ".choice-%s", role);
  read_line(dir, nm, choice, sizeof choice);
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "role", role);
  cJSON_AddStringToObject(r, "label", label);
  cJSON_AddStringToObject(r, "purpose", purpose);
  if (active[0]) cJSON_AddStringToObject(r, "active", active);
  else           cJSON_AddNullToObject(r, "active");
  /* What the next start of the pod will load. */
  const char *sel = choice[0] ? choice : active;
  if (sel[0]) cJSON_AddStringToObject(r, "selected", sel);
  else        cJSON_AddNullToObject(r, "selected");
  cJSON_AddBoolToObject(r, "switchable", can);
  if (!can && locked_why) cJSON_AddStringToObject(r, "locked_reason", locked_why);
  cJSON_AddItemToArray(roles, r);
}

static int by_name(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

char *modelsapi_list(void) {
  const char *dir = env_or("JO_MODELS_DIR");
  const char *state = env_or("JO_MODEL_STATE_DIR");
  const char *why = NULL;
  int can = switchable(&why);
  cJSON *o = cJSON_CreateObject();
  if (!o) return NULL;
  cJSON_AddBoolToObject(o, "switchable", can);
  if (!can) cJSON_AddStringToObject(o, "reason", why);
  if (dir) cJSON_AddStringToObject(o, "models_dir", dir);

  cJSON *roles = cJSON_AddArrayToObject(o, "roles");
  add_role(roles, "main", "Main model",
           "Search analysis and synthesis, enrichment, collector triage", can, why);
  add_role(roles, "suggest", "Suggest model",
           "Search-box suggestions; small and fast", can, why);
  add_role(roles, "embed", "Embedding model",
           "Semantic search vectors", 0,
           "the stored vectors were made by this model; another model's "
           "vectors cannot be compared with them, so changing it means "
           "re-embedding the whole corpus");

  char act[3][256];
  read_line(state, "model-main.active", act[0], sizeof act[0]);
  read_line(state, "model-suggest.active", act[1], sizeof act[1]);
  read_line(state, "model-embed.active", act[2], sizeof act[2]);
  static const char *const RN[3] = { "main", "suggest", "embed" };

  cJSON *models = cJSON_AddArrayToObject(o, "models");
  char *names[512];
  int n = 0;
  DIR *d = dir ? opendir(dir) : NULL;
  if (d) {
    struct dirent *e;
    while ((e = readdir(d)) && n < 512)
      if (name_ok(e->d_name) && (names[n] = strdup(e->d_name))) n++;
    closedir(d);
  }
  qsort(names, (size_t)n, sizeof names[0], by_name);
  for (int i = 0; i < n; i++) {
    long long sz = file_size(dir, names[i]);
    if (sz >= 0) {
      cJSON *m = cJSON_CreateObject();
      cJSON_AddStringToObject(m, "file", names[i]);
      cJSON_AddNumberToObject(m, "size_bytes", (double)sz);
      cJSON *used = cJSON_AddArrayToObject(m, "used_by");
      for (int k = 0; k < 3; k++)
        if (strcmp(act[k], names[i]) == 0)
          cJSON_AddItemToArray(used, cJSON_CreateString(RN[k]));
      cJSON_AddItemToArray(models, m);
    }
    free(names[i]);
  }

  cJSON *sw = cJSON_AddObjectToObject(o, "switch");
  pthread_mutex_lock(&g_mu);
  cJSON_AddStringToObject(sw, "state",
      g_sw.state == SW_SWITCHING ? "switching"
      : g_sw.state == SW_FAILED ? "failed" : "idle");
  if (g_sw.role[0]) {
    cJSON_AddStringToObject(sw, "role", g_sw.role);
    cJSON_AddStringToObject(sw, "model", g_sw.model);
    cJSON_AddNumberToObject(sw, "elapsed_s", (double)
        ((g_sw.state == SW_SWITCHING ? time(NULL) : g_sw.finished) - g_sw.started));
    if (g_sw.detail[0]) cJSON_AddStringToObject(sw, "detail", g_sw.detail);
  }
  pthread_mutex_unlock(&g_mu);

  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

/* Waits for the switch script and records how it ended. waitpid() can answer
 * ECHILD (a process-wide SIGCHLD disposition that reaps for us); then the
 * script is watched with kill(pid, 0) and judged by its status file alone. */
static void *waiter(void *vp) {
  pid_t pid = (pid_t)(long)vp;
  int wst = 0, have = 0;
  for (;;) {
    pid_t r = waitpid(pid, &wst, 0);
    if (r == pid) { have = 1; break; }
    if (r < 0 && errno == EINTR) continue;
    break;
  }
  if (!have)
    while (kill(pid, 0) == 0 || errno == EPERM) sleep(1);
  char line[400];
  int got = read_line(env_or("JO_MODEL_STATE_DIR"), "model-switch.status",
                      line, sizeof line) == 0;
  pthread_mutex_lock(&g_mu);
  g_sw.finished = time(NULL);
  if (got && strcmp(line, "ok") == 0) {
    g_sw.state = SW_IDLE;
    snprintf(g_sw.detail, sizeof g_sw.detail, "loaded");
  } else {
    g_sw.state = SW_FAILED;
    if (got && strncmp(line, "failed", 6) == 0)
      snprintf(g_sw.detail, sizeof g_sw.detail, "%s", line);
    else if (have && WIFEXITED(wst))
      snprintf(g_sw.detail, sizeof g_sw.detail,
               "the switch script exited with status %d before reporting "
               "(see model-switch.log)", WEXITSTATUS(wst));
    else
      snprintf(g_sw.detail, sizeof g_sw.detail,
               "the switch script ended without reporting (see model-switch.log)");
  }
  fprintf(stderr, "[models] switch %s -> %s: %s\n", g_sw.role, g_sw.model,
          g_sw.state == SW_IDLE ? "loaded" : g_sw.detail);
  pthread_mutex_unlock(&g_mu);
  return NULL;
}

static char *err_json(const char *code, const char *detail) {
  cJSON *o = cJSON_CreateObject();
  if (!o) return NULL;
  cJSON_AddStringToObject(o, "error", code);
  if (detail) cJSON_AddStringToObject(o, "detail", detail);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return s;
}

/* Start `bash <script> switch-<role>` detached, its output in
 * <state>/model-switch.log. Everything the child needs is prepared before
 * fork(): this process is multi-threaded, so between fork and exec only
 * async-signal-safe calls are made. The child closes every inherited
 * descriptor — llama-server must not end up holding this server's listening
 * socket — and drops LLAMA_MODEL / LLAMA_SUGGEST_MODEL so the choice file is
 * what the launcher reads. */
static pid_t spawn_switch(const char *script, const char *role) {
  const char *state = env_or("JO_MODEL_STATE_DIR");
  char logp[1024], cmd[32];
  snprintf(logp, sizeof logp, "%s/model-switch.log", state);
  snprintf(cmd, sizeof cmd, "switch-%s", role);
  int lfd = open(logp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  int nfd = open("/dev/null", O_RDONLY);
  if (lfd < 0 || nfd < 0) { if (lfd >= 0) close(lfd); if (nfd >= 0) close(nfd); return -1; }
  size_t ne = 0;
  while (environ[ne]) ne++;
  char **envp = calloc(ne + 1, sizeof *envp);
  if (!envp) { close(lfd); close(nfd); return -1; }
  size_t k = 0;
  for (size_t i = 0; i < ne; i++) {
    if (strncmp(environ[i], "LLAMA_MODEL=", 12) == 0) continue;
    if (strncmp(environ[i], "LLAMA_SUGGEST_MODEL=", 20) == 0) continue;
    envp[k++] = environ[i];
  }
  char *argv[] = { "bash", (char *)script, cmd, NULL };
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    dup2(nfd, 0); dup2(lfd, 1); dup2(lfd, 2);
    for (int fd = 3; fd < 4096; fd++) close(fd);
    execve("/bin/bash", argv, envp);
    _exit(127);
  }
  close(lfd); close(nfd); free(envp);
  return pid;
}

char *modelsapi_switch(const char *role, const char *model, int *status,
                       int *started) {
  if (started) *started = 0;
  const char *why = NULL;
  if (!switchable(&why)) { *status = 503; return err_json("not_switchable", why); }
  if (!role || (strcmp(role, "main") != 0 && strcmp(role, "suggest") != 0)) {
    *status = 400;
    return err_json("bad_role", "role must be main or suggest; the embedding "
                                "model cannot be switched here");
  }
  if (!model || !name_ok(model)) {
    *status = 400;
    return err_json("bad_model", "model must be the name of a .gguf file in "
                                 "the models directory");
  }
  const char *dir = env_or("JO_MODELS_DIR");
  const char *state = env_or("JO_MODEL_STATE_DIR");
  if (file_size(dir, model) < 0) {
    *status = 404; return err_json("model_not_found", model); }
  char other[256], nm[64];
  if (read_line(state, "model-embed.active", other, sizeof other) == 0 &&
      strcmp(other, model) == 0) {
    *status = 409;
    return err_json("embedding_model", "that file is the embedding model; it "
                                       "cannot generate text");
  }
  snprintf(nm, sizeof nm, "model-%s.active", role);
  char active[256];
  read_line(state, nm, active, sizeof active);

  pthread_mutex_lock(&g_mu);
  if (g_sw.state == SW_SWITCHING) {
    pthread_mutex_unlock(&g_mu);
    *status = 409;
    return err_json("switch_in_progress", "a model is still loading; wait for "
                                          "it to finish");
  }
  /* The choice, written whole: the launcher reads this file on every start. */
  char cp[1024], tp[1040];
  snprintf(cp, sizeof cp, "%s/.choice-%s", dir, role);
  snprintf(tp, sizeof tp, "%s.tmp", cp);
  FILE *f = fopen(tp, "w");
  int wrote = f && fprintf(f, "%s\n", model) > 0;
  if (f && fclose(f) != 0) wrote = 0;
  if (!wrote || rename(tp, cp) != 0) {
    pthread_mutex_unlock(&g_mu);
    unlink(tp);
    *status = 500;
    return err_json("choice_not_saved", strerror(errno));
  }
  if (strcmp(active, model) == 0) {          /* already what is running */
    if (g_sw.state == SW_FAILED) g_sw.state = SW_IDLE;
    pthread_mutex_unlock(&g_mu);
    *status = 200;
    return modelsapi_list();
  }
  pid_t pid = spawn_switch(env_or("JO_MODEL_SWITCH_CMD"), role);
  if (pid <= 0) {
    pthread_mutex_unlock(&g_mu);
    *status = 500;
    return err_json("switch_not_started", strerror(errno));
  }
  g_sw.state = SW_SWITCHING;
  snprintf(g_sw.role, sizeof g_sw.role, "%s", role);
  snprintf(g_sw.model, sizeof g_sw.model, "%s", model);
  g_sw.detail[0] = 0;
  g_sw.started = time(NULL);
  g_sw.finished = 0;
  pthread_mutex_unlock(&g_mu);
  fprintf(stderr, "[models] switch %s: %s -> %s started (pid %d)\n", role,
          active[0] ? active : "(none)", model, (int)pid);
  pthread_t th;
  if (pthread_create(&th, NULL, waiter, (void *)(long)pid) == 0) pthread_detach(th);
  if (started) *started = 1;
  *status = 202;
  return modelsapi_list();
}
