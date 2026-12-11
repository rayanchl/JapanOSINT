/* core/answer_template.c — see answer_template.h. */
#include "answer_template.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *id; int records; char shape[17]; } at_row;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static at_row *g_rows = NULL;
static int     g_n = 0, g_loaded = 0;

static void clear_locked(void) {
  for (int i = 0; i < g_n; i++) free(g_rows[i].id);
  free(g_rows);
  g_rows = NULL; g_n = 0;
}

static void load_locked(const char *path) {
  char def[1024];
  if (!path) {
    snprintf(def, sizeof def, "%s/%s", JO_REPO_ROOT, ANSWER_TEMPLATE_FILE);
    path = def;
  }
  g_loaded = 1;
  FILE *f = fopen(path, "r");
  if (!f) return;                                /* no table: nothing demoted */
  char line[2048];
  int cap = 0, lineno = 0;
  while (fgets(line, sizeof line, f)) {
    lineno++;
    if (line[0] == '#' || line[0] == '\n' || !strncmp(line, "source_id\t", 10)) continue;
    char *save = NULL;
    char *id = strtok_r(line, "\t\r\n", &save);
    char *rec = strtok_r(NULL, "\t\r\n", &save);
    char *sh = strtok_r(NULL, "\t\r\n", &save);
    if (!id || !rec || !sh || strlen(sh) != 16 || atoi(rec) <= 0) {
      fprintf(stderr, "[answer_template] %s:%d malformed; skipped\n", path, lineno);
      continue;
    }
    if (g_n == cap) {
      int nc = cap ? cap * 2 : 16;
      at_row *nr = realloc(g_rows, (size_t)nc * sizeof *nr);
      if (!nr) break;
      g_rows = nr; cap = nc;
    }
    g_rows[g_n].id = strdup(id);
    if (!g_rows[g_n].id) break;
    g_rows[g_n].records = atoi(rec);
    snprintf(g_rows[g_n].shape, sizeof g_rows[g_n].shape, "%s", sh);
    g_n++;
  }
  fclose(f);
}

int answer_template_known(const char *source_id, int records, const char *shape_hex) {
  if (!source_id || !shape_hex || strlen(shape_hex) != 16 || records <= 0) return 0;
  pthread_mutex_lock(&g_mu);
  if (!g_loaded) load_locked(NULL);
  int hit = 0;
  for (int i = 0; i < g_n && !hit; i++)
    hit = g_rows[i].records == records && !strcmp(g_rows[i].id, source_id) &&
          !strcmp(g_rows[i].shape, shape_hex);
  pthread_mutex_unlock(&g_mu);
  return hit;
}

int answer_template_count(void) {
  pthread_mutex_lock(&g_mu);
  if (!g_loaded) load_locked(NULL);
  int n = g_n;
  pthread_mutex_unlock(&g_mu);
  return n;
}

void answer_template_reload(const char *path) {
  pthread_mutex_lock(&g_mu);
  clear_locked();
  load_locked(path);
  pthread_mutex_unlock(&g_mu);
}
